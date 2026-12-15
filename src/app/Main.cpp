// delta-engine: instrument server + audio engine. No main window; driven only by socket commands.
#include "PluginWindows.h"
#include "common/SocketPath.h"
#include "core/Acoustics.h"
#include "core/AppMode.h"
#include "core/Master.h"
#include "core/Controller.h"
#include "core/Dispatcher.h"
#include "core/Performer.h"
#include "core/PluginScanService.h"
#include "core/RenderClock.h"
#include "core/SocketServer.h"
#include <chrono>
#include <csignal>
#include <thread>
#include <unistd.h>
#include <iostream>
#include <juce_audio_devices/juce_audio_devices.h>

namespace
{
std::atomic<int> g_signal { 0 };          // set by the signal handler (lock-free atomic: async-signal-safe)
extern "C" void onSignal(int sig) { g_signal = sig; }
std::atomic<bool> g_shuttingDown { false };
std::atomic<bool> g_shutdownComplete { false };
constexpr int watchdogGraceMs = 5000;

/** Blocks the calling (socket) thread until the message thread has run `fn`. */
void runOnMessageThread(const std::function<void()>& fn)
{
    if (juce::MessageManager::getInstance()->isThisTheMessageThread())
    {
        fn();
        return;
    }

    struct State
    {
        std::function<void()> fn;
        juce::WaitableEvent done;
        std::atomic<bool> finished { false };
    };
    auto state = std::make_shared<State>();
    state->fn = fn;

    juce::MessageManager::callAsync([state] {
        state->fn();
        state->finished = true;
        state->done.signal();
    });

    while (!state->done.wait(100))
        if (g_shuttingDown)
            delta::protocol::fail(delta::protocol::err::internal, "engine is shutting down");
}

const char* usage = R"(delta-engine [options]
  --socket <path>        Unix socket path (default: $DELTA_ENGINE_SOCKET or platform default)
  --state-dir <dir>      instrument state directory (default: <socket dir>/state)
  --sample-rate <hz>     default 48000
  --buffer-size <n>      default 128
  --scanner <path>       plugin scanner executable (default: delta-engine-scan next to this executable)
  --template <name>      load <stateDir>/templates/<name>.template.json in the background at startup
  --acoustics-dir <dir>  delta-acoustics checkout (DELTA Acoustics; engine built with -DDELTA_ACOUSTICS_DIR=...);
                         presets are read from <dir>/presets (default: the directory the engine was built with)
  --acoustics-presets <dir>  presets directory, if not <acoustics-dir>/presets
  --regular-app          run as a regular app (Dock icon, windows can be focused) instead of a background agent;
                         for setup sessions (also DELTA_ENGINE_REGULAR_APP=1). Switch at runtime: engine.app.mode.set
  --no-audio             do not open an audio device; run a timer-driven render clock instead
  --aux-outputs          enable plugins' auxiliary output buses (e.g. Kontakt outputs 2..n) so capture.start
                         "outputPairs" can record them; they are not mixed to the master. For measurement engines.
  --help
)";
} // namespace

class DeltaEngineApplication final : public juce::JUCEApplication,
                                     private juce::AudioIODeviceCallback,
                                     private juce::Timer
{
public:
    const juce::String getApplicationName() override { return "delta-engine"; }
    const juce::String getApplicationVersion() override { return "0.1.0"; }
    bool moreThanOneInstanceAllowed() override { return true; } // separate sockets may coexist

    void initialise(const juce::String& commandLine) override
    {
        auto args = juce::StringArray::fromTokens(commandLine, true);
        args.trim();
        args.removeEmptyStrings();
        for (auto& a : args) a = a.unquoted();

        auto value = [&](const char* flag) -> juce::String {
            const int i = args.indexOf(flag);
            return (i >= 0 && i + 1 < args.size()) ? args[i + 1] : juce::String();
        };

        if (args.contains("--help") || args.contains("-h"))
        {
            std::cout << usage;
            setApplicationReturnValue(0);
            quit();
            return;
        }

        const double sampleRate = value("--sample-rate").isNotEmpty() ? value("--sample-rate").getDoubleValue() : 48000.0;
        const bool noAudio = args.contains("--no-audio");
        noAudioMode = noAudio;

        juce::String socketPath = value("--socket");
        if (socketPath.isEmpty())
            socketPath = delta::defaultSocketPath();
        juce::File stateDir = value("--state-dir").isNotEmpty()
                                  ? juce::File::getCurrentWorkingDirectory().getChildFile(value("--state-dir"))
                                  : juce::File(socketPath).getParentDirectory().getChildFile("state");

        // Settings: command-line flag > <state dir>/engine-settings.json > default (128 samples, 1 render thread).
        const auto settingsFile = stateDir.getChildFile("engine-settings.json");
        juce::String settingsError;
        const auto saved = delta::EngineSettings::load(settingsFile, &settingsError);
        if (settingsError.isNotEmpty())
            std::cerr << "delta-engine: warning: " << settingsError << "\n";
        const int bufferSize = value("--buffer-size").isNotEmpty() ? value("--buffer-size").getIntValue() : saved.bufferSize.value_or(128);

        engine = std::make_unique<delta::Engine>();
        if (saved.renderThreads)
            engine->setRenderThreads(*saved.renderThreads);
        engine->prepare(sampleRate, bufferSize);
        engine->setAuxOutputs(args.contains("--aux-outputs"));
        store = std::make_unique<delta::StateStore>(stateDir);
        loader = std::make_unique<delta::PluginLoader>();
        const auto scannerFile = delta::PluginScanService::locateScanner(value("--scanner"));
        scanService = std::make_unique<delta::PluginScanService>(stateDir.getChildFile("plugin-cache.json"), scannerFile);
        if (!scannerFile.existsAsFile())
            std::cerr << "delta-engine: warning: plugin scanner not found at " << scannerFile.getFullPathName()
                      << " (plugins.scan / plugins.describe / instrument.load of real plugins will fail; use --scanner)\n";
        windows = std::make_unique<delta::PluginWindowHost>();
        hub = std::make_unique<delta::EventHub>(*engine);
        controller = std::make_unique<delta::Controller>(*engine, *store, *loader, *scanService, runOnMessageThread, windows.get());
        controller->setEventHub(hub.get());
        controller->setSettingsHooks({ settingsFile,
            [this](int size) -> juce::String {
                if (noAudioMode)
                    return "no audio device (--no-audio)";
                auto setup = deviceManager.getAudioDeviceSetup();
                setup.bufferSize = size;
                return deviceManager.setAudioDeviceSetup(setup, true);
            },
            [this] {
                std::vector<int> out;
                if (auto* d = deviceManager.getCurrentAudioDevice())
                    for (const int b : d->getAvailableBufferSizes())
                        out.push_back(b);
                return out;
            } });
        controller->setDeviceRestarter([this] { deviceManager.restartLastAudioDevice(); return deviceManager.getCurrentAudioDevice() != nullptr; });
        templates = std::make_unique<delta::TemplateService>(*controller, *store, hub.get());
        acoustics = std::make_unique<delta::AcousticsService>(*engine, *controller, *store);
        {
            const auto cwd = juce::File::getCurrentWorkingDirectory();
            acoustics->configure(value("--acoustics-dir").isNotEmpty() ? cwd.getChildFile(value("--acoustics-dir")) : juce::File(),
                                 value("--acoustics-presets").isNotEmpty() ? cwd.getChildFile(value("--acoustics-presets")) : juce::File());
        }
        templates->setAcoustics(acoustics.get());
        master = std::make_unique<delta::MasterService>(engine->master(), *store);
        if (const auto msg = master->restore(); msg.isNotEmpty())
            std::cerr << "delta-engine: warning: " << msg << std::endl;
        templates->setMaster(master.get());
        appMode = std::make_unique<delta::AppModeService>(runOnMessageThread, [](bool regular) {
            delta::AppModeService::applyPlatform(regular);
            if (regular)
                juce::Process::makeForegroundProcess(); // bring the (now visible) app to the front
        });
        {
            const bool envRegular = juce::SystemStats::getEnvironmentVariable("DELTA_ENGINE_REGULAR_APP", {}).trim() == "1";
            if (args.contains("--regular-app") || envRegular)
                appMode->setFromString("regular"); // initialise() runs on the message thread
        }
        performers = std::make_unique<delta::PerformerService>(*engine, *controller, *store);
        dispatcher = std::make_unique<delta::Dispatcher>(*controller, hub.get(), templates.get(), acoustics.get(), master.get(),
                                                         appMode.get(), performers.get());

        if (noAudio)
        {
            controller->setDeviceInfo({ "none (--no-audio)", 0, bufferSize, 0, engine->sampleRate() });
            clock = std::make_unique<delta::RenderClock>(*engine, bufferSize);
            clock->start();
        }
        else
        {
            juce::AudioDeviceManager::AudioDeviceSetup setup;
            setup.sampleRate = sampleRate;
            setup.bufferSize = bufferSize;
            const auto err = deviceManager.initialise(0, 2, nullptr, true, {}, &setup);
            if (err.isNotEmpty())
            {
                std::cerr << "delta-engine: cannot open audio device: " << err << "\n";
                setApplicationReturnValue(2);
                quit();
                return;
            }
            deviceManager.addAudioCallback(this);
        }

        server = std::make_unique<delta::SocketServer>(
            socketPath.toStdString(),
            [this](const juce::String& line, const std::shared_ptr<delta::EventSink>& conn) { return dispatcher->handleLine(line, conn); },
            [] { juce::MessageManager::callAsync([] { juce::JUCEApplicationBase::quit(); }); });

        if (auto err = server->start(); err.isNotEmpty())
        {
            std::cerr << "delta-engine: " << err << "\n";
            setApplicationReturnValue(3);
            quit();
            return;
        }

        if (const auto templateName = value("--template"); templateName.isNotEmpty())
        {
            // Background-server behaviour: the socket is already up; everything loads while clients may connect.
            juce::String jobId;
            if (auto err = templates->startAtLaunch(templateName, &jobId); err.isNotEmpty())
                std::cerr << "delta-engine: warning: --template " << templateName << ": " << err << "\n";
            else
                std::cout << "delta-engine: loading template '" << templateName << "' (job " << jobId << ")" << std::endl;
        }

        if (acoustics->available())
            if (const auto msg = acoustics->restore(); msg.isNotEmpty())
                std::cerr << "delta-engine: warning: " << msg << std::endl;

        std::signal(SIGINT, onSignal);
        std::signal(SIGTERM, onSignal);
        startTimer(100);
        startWatchdog(socketPath.toStdString());

        std::cout << "delta-engine: listening on " << socketPath << ", state dir " << stateDir.getFullPathName()
                  << ", " << engine->sampleRate() << " Hz" << std::endl;
    }

    void shutdown() override
    {
        stopTimer();
        g_shuttingDown = true;
        if (scanService != nullptr)
            scanService->cancelAll();
        if (server != nullptr)
            server->stop();
        if (templates != nullptr)
            templates->cancelAll();
        if (acoustics != nullptr)
            acoustics->stop(); // withdraws the sink before the instruments go; the saved "enabled" flag is kept
        if (controller != nullptr)
            controller->unloadAll();
        if (windows != nullptr)
            windows->closeAll();
        deviceManager.removeAudioCallback(this);
        deviceManager.closeAudioDevice();
        clock.reset(); // stops the render thread before the engine goes away
        dispatcher.reset();
        appMode.reset();
        acoustics.reset();
        master.reset();
        templates.reset();
        controller.reset();
        hub.reset();
        windows.reset();
        loader.reset();
        scanService.reset();
        store.reset();
        engine.reset();
        g_shutdownComplete = true;
        if (watchdog.joinable())
            watchdog.join();
    }

    void anotherInstanceStarted(const juce::String&) override {}

private:
    void timerCallback() override
    {
        if (g_signal.load() != 0 && !quitIssued.exchange(true))
            quit();
    }

    /**
     * SIGTERM / SIGINT must always end the process, even if the message thread is stuck inside a plugin
     * (known limitation until M7 isolation). The watchdog asks for a clean shutdown; if it has not completed
     * within 5 s it removes the socket file and calls _exit.
     */
    void startWatchdog(std::string socketPath)
    {
        watchdog = std::thread([socketPath = std::move(socketPath)] {
            while (g_signal.load() == 0 && !g_shutdownComplete.load())
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if (g_shutdownComplete.load())
                return;
            const int sig = g_signal.load();
            juce::MessageManager::callAsync([] { juce::JUCEApplicationBase::quit(); });

            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(watchdogGraceMs);
            while (!g_shutdownComplete.load())
            {
                if (std::chrono::steady_clock::now() >= deadline)
                {
                    ::unlink(socketPath.c_str());
                    ::_exit(128 + sig);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
        });
    }

    // ---- audio device callbacks (audio thread) ----
    void audioDeviceIOCallbackWithContext(const float* const*, int, float* const* outputChannelData,
                                          int numOutputChannels, int numSamples,
                                          const juce::AudioIODeviceCallbackContext&) override
    {
        engine->process(outputChannelData, numOutputChannels, numSamples);
    }

    void audioDeviceAboutToStart(juce::AudioIODevice* device) override
    {
        const double oldRate = engine->sampleRate();
        const int oldBlock = engine->maxBlockSize();
        engine->prepare(device->getCurrentSampleRate(), device->getCurrentBufferSizeSamples());
        controller->setDeviceInfo({ device->getName(), device->getOutputLatencyInSamples(),
                                    device->getCurrentBufferSizeSamples(), device->getInputLatencyInSamples(),
                                    device->getCurrentSampleRate() });
        engine->renderThreadPool().setRealtimeBudget(
            static_cast<double>(device->getCurrentBufferSizeSamples()) / device->getCurrentSampleRate());
        engine->renderThreadPool().setWorkgroup(device->getWorkgroup());
        const bool changed = oldRate != engine->sampleRate() || oldBlock != engine->maxBlockSize();
        // Loaded plugins must be prepared for the new block size BEFORE the first callback of the new device setup
        // (a live buffer change used to let Kontakt render a larger block than it was prepared for and crash). The
        // device is not running yet and the engine is not marked running, so re-preparing here is safe.
        if (changed && juce::MessageManager::getInstance()->isThisTheMessageThread())
            controller->reprepareAll();
        engine->setRunning(true);
        if (changed && !juce::MessageManager::getInstance()->isThisTheMessageThread())
            juce::MessageManager::callAsync([this] { if (controller) controller->reprepareAll(); });
    }

    void audioDeviceStopped() override { engine->setRunning(false); }

    bool noAudioMode = false;
    std::unique_ptr<delta::Engine> engine;
    std::unique_ptr<delta::StateStore> store;
    std::unique_ptr<delta::PluginLoader> loader;
    std::unique_ptr<delta::PluginScanService> scanService;
    std::thread watchdog;
    std::atomic<bool> quitIssued { false };
    std::unique_ptr<delta::PluginWindowHost> windows;
    std::unique_ptr<delta::EventHub> hub;
    std::unique_ptr<delta::Controller> controller;
    std::unique_ptr<delta::TemplateService> templates;
    std::unique_ptr<delta::AcousticsService> acoustics;
    std::unique_ptr<delta::PerformerService> performers;
    std::unique_ptr<delta::MasterService> master;
    std::unique_ptr<delta::AppModeService> appMode;
    std::unique_ptr<delta::Dispatcher> dispatcher;
    std::unique_ptr<delta::SocketServer> server;
    std::unique_ptr<delta::RenderClock> clock;
    juce::AudioDeviceManager deviceManager;
};

START_JUCE_APPLICATION(DeltaEngineApplication)
