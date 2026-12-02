// Creating processors from plugin references (internal test instrument, VST3, AU) and scanning.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>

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

private:
    juce::AudioPluginFormatManager formats;
};

} // namespace delta
