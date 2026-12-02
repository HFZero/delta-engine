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

class PluginLoader
{
public:
    PluginLoader();

    /** Message thread. Returns nullptr and sets `error` on failure; `ref` is completed on success. */
    std::unique_ptr<juce::AudioProcessor> create(PluginRef& ref, double sampleRate, int blockSize,
                                                 juce::String& error);

    /** Message thread. Scans default locations, or the given files/folders. */
    juce::Array<juce::var> scan(const juce::StringArray& paths);

private:
    juce::AudioPluginFormatManager formats;
};

} // namespace delta
