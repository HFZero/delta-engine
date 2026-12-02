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

class PluginLoader
{
public:
    PluginLoader();

    /** Message thread. Returns nullptr and sets `error` on failure; `ref` is completed on success. */
    std::unique_ptr<juce::AudioProcessor> create(PluginRef& ref, double sampleRate, int blockSize,
                                                 juce::String& error);

    /**
     * Message thread. Scans only the requested `formats` (canonical names). Never scans a format that
     * is not listed. With a non-empty `paths` (plugin files/bundles or folders) only those are scanned;
     * with `pathsGiven == false` the format's default system locations are scanned. The internal test
     * instrument is always included. Scanning happens in this process (out-of-process: M7).
     */
    juce::Array<juce::var> scan(const juce::StringArray& formatNames, const juce::StringArray& paths,
                                bool pathsGiven);

    /** Message thread. Describes exactly the plugin(s) in one file/bundle/identifier; scans nothing else.
        Returns an empty array and sets `error` if nothing is found. */
    juce::Array<juce::var> describe(const PluginRef& ref, juce::String& error);

private:
    juce::AudioPluginFormatManager formats;
};

} // namespace delta
