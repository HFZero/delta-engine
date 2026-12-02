// delta-engine: instrument server + audio engine. No main window; driven only by socket commands.
#include "PluginWindows.h"
#include "common/SocketPath.h"
#include "core/Controller.h"
#include "core/Dispatcher.h"
#include "core/RenderClock.h"
#include "core/SocketServer.h"
#include <csignal>
#include <iostream>
#include <juce_audio_devices/juce_audio_devices.h>

namespace
{
std::atomic<bool> g_signalled { false };
extern "C" void onSignal(int) { g_signalled = true; }
std::atomic<bool> g_shuttingDown { false };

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
  --no-audio             do not open an audio device; run a timer-driven render clock instead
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
        const int bufferSize = value("--buffer-size").isNotEmpty() ? value("--buffer-size").getIntValue() : 128;
        const bool noAudio = args.contains("--no-audio");

        juce::String socketPath = value("--socket");
        if (socketPath.isEmpty())
            socketPath = delta::defaultSocketPath();
        juce::File stateDir = value("--state-dir").isNotEmpty()
                                  ? juce::File::getCurrentWorkingDirectory().getChildFile(value("--state-dir"))
                                  : juce::File(socketPath).getParentDirectory().getChildFile("state");

        engine = std::make_unique<delta::Engine>();
        engine->prepare(sampleRate, bufferSize);
        store = std::make_unique<delta::StateStore>(stateDir);
        loader = std::make_unique<delta::PluginLoader>();
        windows = std::make_unique<delta::PluginWindowHost>();
        controller = std::make_unique<delta::Controller>(*engine, *store, *loader, runOnMessageThread, windows.get());
        dispatcher = std::make_unique<delta::Dispatcher>(*controller);

        if (noAudio)
        {
            controller->setDeviceInfo({ "none (--no-audio)", 0, bufferSize });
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
            [this](const juce::String& line) { return dispatcher->handleLine(line); },
            [] { juce::MessageManager::callAsync([] { juce::JUCEApplicationBase::quit(); }); });

        if (auto err = server->start(); err.isNotEmpty())
        {
            std::cerr << "delta-engine: " << err << "\n";
            setApplicationReturnValue(3);
            quit();
            return;
        }

        std::signal(SIGINT, onSignal);
        std::signal(SIGTERM, onSignal);
        startTimer(100);

        std::cout << "delta-engine: listening on " << socketPath << ", state dir " << stateDir.getFullPathName()
                  << ", " << engine->sampleRate() << " Hz" << std::endl;
    }

    void shutdown() override
    {
        stopTimer();
        g_shuttingDown = true;
        if (server != nullptr)
            server->stop();
        if (controller != nullptr)
            controller->unloadAll();
        if (windows != nullptr)
            windows->closeAll();
        deviceManager.removeAudioCallback(this);
        deviceManager.closeAudioDevice();
        clock.reset(); // stops the render thread before the engine goes away
        dispatcher.reset();
        controller.reset();
        windows.reset();
        loader.reset();
        store.reset();
        engine.reset();
    }

    void anotherInstanceStarted(const juce::String&) override {}

private:
    void timerCallback() override
    {
        if (g_signalled.exchange(false))
            quit();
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
                                    device->getCurrentBufferSizeSamples() });
        engine->setRunning(true);

        if (oldRate != engine->sampleRate() || oldBlock != engine->maxBlockSize())
            juce::MessageManager::callAsync([this] { if (controller) controller->reprepareAll(); });
    }

    void audioDeviceStopped() override { engine->setRunning(false); }

    std::unique_ptr<delta::Engine> engine;
    std::unique_ptr<delta::StateStore> store;
    std::unique_ptr<delta::PluginLoader> loader;
    std::unique_ptr<delta::PluginWindowHost> windows;
    std::unique_ptr<delta::Controller> controller;
    std::unique_ptr<delta::Dispatcher> dispatcher;
    std::unique_ptr<delta::SocketServer> server;
    std::unique_ptr<delta::RenderClock> clock;
    juce::AudioDeviceManager deviceManager;
};

START_JUCE_APPLICATION(DeltaEngineApplication)
