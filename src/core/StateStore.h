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

/** Per-token init events (<token>.init.json): controller values sent after the instrument is loaded / restored. */
struct InitFile
{
    juce::var events;   // array of normalised {type, channel?, controller?, id?, value}
    int delayMs = 0;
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

    juce::File initFileFor(const juce::String& token) const { return dir.getChildFile(token + ".init.json"); }
    /** Atomic write; a previous init file is kept as <token>.init.<timestamp>.json. Returns an error or empty. */
    juce::String saveInit(const juce::String& token, const juce::var& events, int delayMs, InitFile& out,
                          juce::File* previousBackup = nullptr) const;
    /** `exists` is false (and the result empty) when the token has no init file. Returns an error or empty. */
    juce::String loadInit(const juce::String& token, InitFile& out, bool& exists) const;
    /** Moves the init file to <token>.init.<timestamp>.json (never deleted). Returns an error or empty. */
    juce::String clearInit(const juce::String& token, bool& hadFile, juce::File* backup = nullptr) const;

    static juce::String sha256Hex(const juce::MemoryBlock& data);
    static juce::String nowIso(bool forFileName);

private:
    juce::File dir;
};

} // namespace delta
