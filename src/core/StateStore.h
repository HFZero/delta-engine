// On-disk instrument state: <stateDir>/<token>.state.json, written atomically; the previous
// file is always kept as <token>.state.<timestamp>.json. Nothing is ever deleted.
#pragma once
#include "PluginLoader.h"
#include <juce_cryptography/juce_cryptography.h>
#include <optional>

namespace delta
{

/** Last editor window placement of a token; x/y absent if the window was never positioned. */
struct WindowState
{
    std::optional<int> x, y;
    bool onTop = false;
};

struct StateFile
{
    juce::String token;
    PluginRef plugin;
    juce::MemoryBlock state;
    std::optional<WindowState> window; // absent in files written before window placement was stored
    juce::String sha256;
    juce::String savedAt;
};

struct SaveResult
{
    juce::File file;
    juce::File previousBackup; // juce::File() if there was no previous file
    juce::String sha256;
    juce::String savedAt;
};

class StateStore
{
public:
    explicit StateStore(juce::File stateDirectory) : dir(std::move(stateDirectory)) {}

    juce::File fileFor(const juce::String& token) const { return dir.getChildFile(token + ".state.json"); }
    const juce::File& directory() const { return dir; }

    /** Returns an error message, or an empty string on success. */
    juce::String save(const juce::String& token, const PluginRef& plugin, const juce::MemoryBlock& state,
                      const WindowState& window, SaveResult& result) const;
    /** Returns an error message, or an empty string on success. Verifies the stored sha256. */
    juce::String load(const juce::String& token, StateFile& out) const;

    static juce::String sha256Hex(const juce::MemoryBlock& data);
    static juce::String nowIso(bool forFileName);

private:
    juce::File dir;
};

} // namespace delta
