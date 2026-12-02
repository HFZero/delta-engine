// delta-engine-scan: examines plugin files in its own process (never inside the engine).
// It is a JUCEApplication with a RUNNING message loop (no windows, no Dock icon): some plugins (Vienna
// Instruments: Qt inside) need a live main run loop / NSApplication while they instantiate. Every request is
// executed on the message thread via MessageManager::callAsync; stdin is read on a background thread.
// Needs no display: on Linux the JUCE message loop works headless (juce_events does not touch X11).
//   delta-engine-scan --format VST3 --file <path>           one-shot: prints ONE JSON line and exits
//   delta-engine-scan --serve [--idle-timeout-ms N]         long-lived: one JSON request per stdin line
//        request: {"format":"VST3","file":"..."}            one JSON result line per request on stdout
//   both accept --priority background|normal
// result: {"ok":true,"plugins":[{format,fileOrIdentifier,name,manufacturer,uid,isInstrument,xml}]}
//      or {"ok":false,"error":"..."}
// This is the only code in DELTA Engine that calls findAllTypesForFile (it instantiates the plugin
// binary, which can hang or crash). The engine kills this process on timeout and starts a fresh one.
// In --serve mode the process exits by itself after the idle timeout (default 30 s; never while a request is
// running) or at EOF on stdin. A request {"ping":true} is answered on the message thread without touching any
// plugin: {"ok":true,"pong":true,"messageThread":true} (used by the tests).
#include <atomic>
#include <cstdio>
#include <thread>
#include <iostream>
#include <juce_audio_processors/juce_audio_processors.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <sys/resource.h>
#if JUCE_LINUX
 #include <sys/syscall.h>
#endif

namespace
{
constexpr int defaultIdleTimeoutMs = 30000;

juce::var failure(const juce::String& message)
{
    auto* o = new juce::DynamicObject();
    o->setProperty("ok", false);
    o->setProperty("error", message);
    return juce::var(o);
}

juce::var examine(juce::AudioPluginFormatManager& manager, const juce::String& format, const juce::String& file)
{
    juce::AudioPluginFormat* chosen = nullptr;
    const auto wanted = format.equalsIgnoreCase("AU") ? juce::String("AudioUnit") : format;
    for (int i = 0; i < manager.getNumFormats(); ++i)
        if (manager.getFormat(i)->getName().equalsIgnoreCase(wanted))
            chosen = manager.getFormat(i);
    if (chosen == nullptr)
        return failure("plugin format '" + format + "' is not available in this build");

    juce::OwnedArray<juce::PluginDescription> found;
    chosen->findAllTypesForFile(found, file);
    if (found.isEmpty())
        return failure("no plugin found at '" + file + "' (" + chosen->getName() + ")");

    juce::Array<juce::var> plugins;
    for (auto* d : found)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty("format", d->pluginFormatName);
        o->setProperty("fileOrIdentifier", d->fileOrIdentifier);
        o->setProperty("name", d->name);
        o->setProperty("manufacturer", d->manufacturerName);
        o->setProperty("uid", d->createIdentifierString());
        o->setProperty("isInstrument", d->isInstrument);
        if (auto xml = d->createXml())
            o->setProperty("xml", xml->toString(juce::XmlElement::TextFormat().singleLine()));
        plugins.add(juce::var(o));
    }
    auto* r = new juce::DynamicObject();
    r->setProperty("ok", true);
    r->setProperty("plugins", juce::var(plugins));
    return juce::var(r);
}

void writeAll(int fd, const std::string& text)
{
    size_t done = 0;
    while (done < text.size())
    {
        const auto n = ::write(fd, text.data() + done, text.size() - done);
        if (n <= 0)
            ::_exit(0); // the engine is gone
        done += static_cast<size_t>(n);
    }
}

void lowerPriority()
{
#if JUCE_MAC
    ::setpriority(PRIO_DARWIN_PROCESS, 0, PRIO_DARWIN_BG); // lowers CPU, I/O and network priority
#else
    ::setpriority(PRIO_PROCESS, 0, 19);
  #if JUCE_LINUX && defined(SYS_ioprio_set)
    ::syscall(SYS_ioprio_set, 1 /* IOPRIO_WHO_PROCESS */, 0, (3 << 13) /* IOPRIO_CLASS_IDLE */);
  #endif
#endif
}

class ScanApplication final : public juce::JUCEApplicationBase
{
public:
    const juce::String getApplicationName() override { return "delta-engine-scan"; }
    const juce::String getApplicationVersion() override { return "0.1.0"; }
    bool moreThanOneInstanceAllowed() override { return true; }
    void anotherInstanceStarted(const juce::String&) override {}
    void shutdown() override {}
    void systemRequestedQuit() override { ::_exit(0); }
    void suspended() override {}
    void resumed() override {}
    void unhandledException(const std::exception*, const juce::String&, int) override {}

    void initialise(const juce::String&) override
    {
        const auto args = getCommandLineParameterArray();
        bool background = true;
        for (int i = 0; i + 1 < args.size(); ++i)
            if (args[i] == "--priority")
                background = args[i + 1] != "normal";
        // First thing: keep the scanner from competing with the engine's audio thread.
        if (background)
            lowerPriority();

        juce::String format, file;
        for (int i = 0; i < args.size(); ++i)
        {
            const auto& a = args[i];
            if (a == "--format" && i + 1 < args.size()) format = args[++i];
            else if (a == "--file" && i + 1 < args.size()) file = args[++i];
            else if (a == "--serve") serveMode = true;
            else if (a == "--idle-timeout-ms" && i + 1 < args.size()) idleTimeoutMs = args[++i].getIntValue();
        }
        if (idleTimeoutMs <= 0)
            idleTimeoutMs = defaultIdleTimeoutMs;

#if JUCE_MAC
        // Plain executable (launched by posix_spawn, not a bundle): no Dock icon, no menu bar.
        juce::Process::setDockIconVisible(false);
#endif
        juce::addDefaultFormatsToManager(manager);

        if (serveMode)
        {
            // Results go to a private copy of stdout; fd 1 itself is pointed at /dev/null so that plugin
            // noise can never be mistaken for a result line.
            resultFd = ::dup(1);
            const int devNull = ::open("/dev/null", O_WRONLY);
            if (devNull >= 0)
                ::dup2(devNull, 1);
            std::thread([this] { readRequests(); }).detach();
            return;
        }

        if (format.isEmpty() || file.isEmpty())
        {
            writeResult(1, failure("usage: delta-engine-scan --format VST3|AudioUnit --file <path> | --serve  [--priority background|normal]"));
            ::_exit(64);
        }
        resultFd = 1;
        // The work runs once the message loop is running.
        juce::MessageManager::callAsync([this, format, file] {
            const auto result = examine(manager, format, file);
            writeResult(resultFd, result);
            // do not run plugin / static destructors: some plugins hang in teardown
            ::_exit(static_cast<bool>(result["ok"]) || result["error"].toString().startsWith("no plugin found") ? 0 : 2);
        });
    }

private:
    static void writeResult(int fd, const juce::var& result)
    {
        writeAll(fd, juce::JSON::toString(result, true).toStdString() + "\n");
    }

    // Background thread: only reads stdin and hands complete lines to the message thread.
    void readRequests()
    {
        std::string pending;
        for (;;)
        {
            const auto nl = pending.find('\n');
            if (nl == std::string::npos)
            {
                pollfd pfd { 0, POLLIN, 0 };
                const int pr = ::poll(&pfd, 1, idleTimeoutMs);
                if (pr == 0)
                {
                    if (inFlight.load() > 0)
                        continue; // a request is still running: not idle
                    ::_exit(0);   // idle: the engine starts a new scanner when it needs one
                }
                if (pr < 0)
                    continue;
                char buf[4096];
                const auto n = ::read(0, buf, sizeof(buf));
                if (n == 0)
                    ::_exit(0); // EOF: the engine closed the pipe
                if (n > 0)
                    pending.append(buf, static_cast<size_t>(n));
                continue;
            }
            const auto line = juce::String::fromUTF8(pending.data(), static_cast<int>(nl)).trim();
            pending.erase(0, nl + 1);
            if (line.isEmpty())
                continue;
            ++inFlight;
            juce::MessageManager::callAsync([this, line] {
                handleRequest(line);
                --inFlight;
            });
        }
    }

    // Message thread.
    void handleRequest(const juce::String& line)
    {
        juce::var result;
        const auto req = juce::JSON::parse(line);
        if (req.isObject() && static_cast<bool>(req["ping"]))
        {
            auto* o = new juce::DynamicObject();
            o->setProperty("ok", true);
            o->setProperty("pong", true);
            o->setProperty("messageThread", juce::MessageManager::getInstance()->isThisTheMessageThread());
            result = juce::var(o);
        }
        else if (!req.isObject() || req["format"].toString().isEmpty() || req["file"].toString().isEmpty())
            result = failure("bad request: expected {\"format\":...,\"file\":...}");
        else
            result = examine(manager, req["format"].toString(), req["file"].toString());
        writeResult(resultFd, result);
    }

    juce::AudioPluginFormatManager manager;
    bool serveMode = false;
    int idleTimeoutMs = defaultIdleTimeoutMs;
    int resultFd = 1;
    std::atomic<int> inFlight { 0 };
};
} // namespace

START_JUCE_APPLICATION(ScanApplication)
