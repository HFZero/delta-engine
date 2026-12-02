// Creating processors from plugin references (internal test instrument, VST3, AU) and scanning.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <functional>
#include <memory>
#include <vector>

namespace delta
{

/** Identifies a plugin on disk / in the system, as exchanged over the protocol. */
struct PluginRef
{
    juce::String format;           // "internal", "VST3", "AudioUnit"
    juce::String fileOrIdentifier;
    juce::String name;             // optional on input; filled in after load
    juce::String manufacturer;
    juce::String uid;

    juce::var toVar() const;
    static PluginRef fromVar(const juce::var& v); // throws protocol::ProtocolError
};

/** Canonical format name: "internal", "VST3", "AudioUnit"; unknown names are returned unchanged. */
juce::String normaliseFormat(const juce::String& format);

/** The protocol description of the built-in test instrument. */
juce::var internalPluginVar();

class PluginLoader
{
public:
    PluginLoader();

    /**
     * Message thread. Creates the processor. For "internal" `desc` is ignored; for every other format the
     * description must come from the out-of-process scanner (PluginScanService): this class never calls
     * findAllTypesForFile. Returns nullptr and sets `error` on failure; `ref` is completed on success.
     */
    std::unique_ptr<juce::AudioProcessor> create(PluginRef& ref, const juce::PluginDescription* desc,
                                                 double sampleRate, int blockSize, juce::String& error);

    /**
     * Message thread ONLY. Describes a plugin file IN THIS PROCESS (findAllTypesForFile). This is the opt-in
     * fallback (`allowInProcessDescribe`) for plugins the out-of-process scanner cannot examine: a plugin that
     * hangs here hangs the engine's message thread (known until M7 isolation). Returns false and sets `error`
     * if nothing is found.
     */
    bool describeInProcess(const juce::String& format, const juce::String& file,
                           std::vector<juce::PluginDescription>& out, juce::String& error);

    /** Test seams (default: empty = real JUCE calls). */
    struct TestHooks
    {
        std::function<bool(const juce::String& format, const juce::String& file,
                           std::vector<juce::PluginDescription>& out, juce::String& error)> describe;
        std::function<std::unique_ptr<juce::AudioProcessor>(const juce::PluginDescription&)> createInstance;
    };
    void setTestHooks(TestHooks hooks) { testHooks = std::move(hooks); }

private:
    juce::AudioPluginFormatManager formats;
    TestHooks testHooks;
};

} // namespace delta
