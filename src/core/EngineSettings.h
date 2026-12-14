// User-level engine settings that survive a restart: audio buffer size and render threads. Stored as one small JSON file
// (<state dir>/engine-settings.json); every field is optional. Precedence at start: command-line flag > this file > default.
// Set from a Settings screen through `engine.settings.set` (nothing here is compiled into the engine as a fixed value).
#pragma once
#include <juce_core/juce_core.h>
#include <optional>

namespace delta
{

struct EngineSettings
{
    std::optional<int> bufferSize;    // audio device buffer, samples
    std::optional<int> renderThreads; // threads that render instruments, audio thread included

    /** Missing or unreadable file = empty settings (the reason, if any, goes to `error`). */
    static EngineSettings load(const juce::File& file, juce::String* error = nullptr);
    /** Atomic write (temp file + move). Returns an error message or an empty string. */
    juce::String save(const juce::File& file) const;
};

} // namespace delta
