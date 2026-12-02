// delta-engine-scan: examines ONE plugin file in its own process and prints ONE JSON line.
//   delta-engine-scan --format VST3 --file <path>
// stdout: {"ok":true,"plugins":[{format,fileOrIdentifier,name,manufacturer,uid,isInstrument,xml}]}
//      or {"ok":false,"error":"..."}
// This is the only code in DELTA Engine that calls findAllTypesForFile (it instantiates the plugin
// binary, which can hang or crash). The engine kills this process on timeout.
#include <cstdio>
#include <iostream>
#include <juce_audio_processors/juce_audio_processors.h>
#include <unistd.h>
#include <sys/resource.h>
#if JUCE_LINUX
 #include <sys/syscall.h>
#endif

namespace
{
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
    for (int i = 1; i < argc; ++i)
    {
        const juce::String a(argv[i]);
        if (a == "--format" && i + 1 < argc) format = argv[++i];
        else if (a == "--file" && i + 1 < argc) file = juce::String::fromUTF8(argv[++i]);
    }
    if (format.isEmpty() || file.isEmpty())
        finish(failure("usage: delta-engine-scan --format VST3|AudioUnit --file <path> [--priority background|normal]"), 64);

    juce::ScopedJuceInitialiser_GUI juceInit; // message manager: some plugin formats need one

    juce::AudioPluginFormatManager manager;
    juce::addDefaultFormatsToManager(manager);

    juce::AudioPluginFormat* chosen = nullptr;
    const auto wanted = format.equalsIgnoreCase("AU") ? juce::String("AudioUnit") : format;
    for (int i = 0; i < manager.getNumFormats(); ++i)
        if (manager.getFormat(i)->getName().equalsIgnoreCase(wanted))
            chosen = manager.getFormat(i);
    if (chosen == nullptr)
        finish(failure("plugin format '" + format + "' is not available in this build"), 2);

    juce::OwnedArray<juce::PluginDescription> found;
    chosen->findAllTypesForFile(found, file);
    if (found.isEmpty())
        finish(failure("no plugin found at '" + file + "' (" + chosen->getName() + ")"), 0);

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
    finish(juce::var(r), 0);
}
