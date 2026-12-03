// Application activation mode (macOS): "accessory" = background agent (no Dock icon, no menu bar, invisible to
// computer-use tools), "regular" = ordinary app (Dock icon, windows can be focused and clicked). Regular is meant for
// setup sessions (operating plugin editor windows by hand or by a computer-use tool).
//
// The state is a reported value on every platform. The native switch (NSApplicationActivationPolicy via
// Process::setDockIconVisible) exists on macOS only; elsewhere it is a no-op and `native` is false in the reply.
#pragma once
#include "Controller.h"
#include <juce_core/juce_core.h>
#include <functional>
#include <mutex>

namespace delta
{

class AppModeService
{
public:
    using Applier = std::function<void(bool regular)>; // runs on the message thread

    /** `runner` executes on the message thread (blocking). `applier` null = the default platform switch. */
    AppModeService(MainThreadRunner runner, Applier applier = nullptr);

    /** The default platform switch: Process::setDockIconVisible on macOS, nothing elsewhere. */
    static void applyPlatform(bool regular);
    static constexpr bool nativeSupported =
#if JUCE_MAC
        true;
#else
        false;
#endif

    /** Switches now (blocking, message thread). Returns the reply body of engine.app.mode.set. */
    juce::var set(const juce::var& params);
    /** Same, from a launch flag / env value ("regular" | "accessory"); false if the value is not a known mode. */
    bool setFromString(const juce::String& mode);

    juce::String mode() const;
    juce::var body() const; // { appMode, native }

private:
    MainThreadRunner runner;
    Applier applier;
    mutable std::mutex mutex;
    bool regularMode = false; // the engine starts as a background agent (LSUIElement)
};

} // namespace delta
