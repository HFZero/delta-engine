// delta-engine-scan: examines plugin files in its own process (never inside the engine).
//   delta-engine-scan --format VST3 --file <path>           one-shot: prints ONE JSON line and exits
//   delta-engine-scan --serve [--idle-timeout-ms N]         long-lived: one JSON request per stdin line
//        request: {"format":"VST3","file":"..."}            one JSON result line per request on stdout
//   both accept --priority background|normal
// result: {"ok":true,"plugins":[{format,fileOrIdentifier,name,manufacturer,uid,isInstrument,xml}]}
//      or {"ok":false,"error":"..."}
// This is the only code in DELTA Engine that calls findAllTypesForFile (it instantiates the plugin
// binary, which can hang or crash). The engine kills this process on timeout and starts a fresh one.
// In --serve mode the process exits by itself after the idle timeout (default 30 s) or at EOF on stdin.
#include <cstdio>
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

[[noreturn]] void finish(const juce::var& result, int code)
{
    std::cout << juce::JSON::toString(result, true).toStdString() << std::endl;
    std::fflush(stdout);
    ::_exit(code); // do not run plugin / static destructors: some plugins hang in teardown
}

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

[[noreturn]] void serve(int idleTimeoutMs)
{
    // Results go to a private copy of stdout; fd 1 itself is pointed at /dev/null so that plugin noise
    // can never be mistaken for a result line.
    const int resultFd = ::dup(1);
    const int devNull = ::open("/dev/null", O_WRONLY);
    if (devNull >= 0)
        ::dup2(devNull, 1);

    juce::AudioPluginFormatManager manager;
    juce::addDefaultFormatsToManager(manager);

    std::string pending;
    for (;;)
    {
        auto nl = pending.find('\n');
        if (nl == std::string::npos)
        {
            pollfd pfd { 0, POLLIN, 0 };
            const int pr = ::poll(&pfd, 1, idleTimeoutMs);
            if (pr == 0)
                ::_exit(0); // idle: the engine starts a new scanner when it needs one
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

        juce::var result;
        const auto req = juce::JSON::parse(line);
        if (!req.isObject() || req["format"].toString().isEmpty() || req["file"].toString().isEmpty())
            result = failure("bad request: expected {\"format\":...,\"file\":...}");
        else
            result = examine(manager, req["format"].toString(), req["file"].toString());
        writeAll(resultFd, juce::JSON::toString(result, true).toStdString() + "\n");
    }
}
} // namespace

int main(int argc, char** argv)
{
    // First thing: keep the scanner from competing with the engine's audio thread.
    bool background = true;
    for (int i = 1; i + 1 < argc; ++i)
        if (juce::String(argv[i]) == "--priority")
            background = juce::String(argv[i + 1]) != "normal";
    if (background)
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

    juce::String format, file;
    bool serveMode = false;
    int idleTimeoutMs = defaultIdleTimeoutMs;
    for (int i = 1; i < argc; ++i)
    {
        const juce::String a(argv[i]);
        if (a == "--format" && i + 1 < argc) format = argv[++i];
        else if (a == "--file" && i + 1 < argc) file = juce::String::fromUTF8(argv[++i]);
        else if (a == "--serve") serveMode = true;
        else if (a == "--idle-timeout-ms" && i + 1 < argc) idleTimeoutMs = juce::String(argv[++i]).getIntValue();
    }

    juce::ScopedJuceInitialiser_GUI juceInit; // message manager: some plugin formats need one
    if (serveMode)
        serve(idleTimeoutMs > 0 ? idleTimeoutMs : defaultIdleTimeoutMs);

    if (format.isEmpty() || file.isEmpty())
        finish(failure("usage: delta-engine-scan --format VST3|AudioUnit --file <path> | --serve  [--priority background|normal]"), 64);

    juce::AudioPluginFormatManager manager;
    juce::addDefaultFormatsToManager(manager);
    const auto result = examine(manager, format, file);
    finish(result, static_cast<bool>(result["ok"]) || result["error"].toString().startsWith("no plugin found") ? 0 : 2);
}
