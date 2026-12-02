// Non-real-time instrument management: tokens, loading, windows, state, event scheduling.
#pragma once
#include "Engine.h"
#include "PluginLoader.h"
#include "Protocol.h"
#include "StateStore.h"
#include <functional>
#include <map>
#include <mutex>
#include <optional>

namespace delta
{

/** Runs the callable on the message thread and blocks until it has finished. Tests use an inline runner. */
using MainThreadRunner = std::function<void(const std::function<void()>&)>;

/** GUI side (implemented by the app). All calls happen on the message thread. */
class IWindowHost
{
public:
    virtual ~IWindowHost() = default;
    virtual juce::Result show(const juce::String& token, juce::AudioProcessor& processor, bool onTop,
                              std::optional<std::pair<int, int>> topLeft) = 0;
    virtual void hide(const juce::String& token) = 0;
    virtual bool isShown(const juce::String& token) const = 0;
    /** Top-left of the window if shown, else where it was when last hidden/closed (nullopt if never shown). */
    virtual std::optional<std::pair<int, int>> lastTopLeft(const juce::String& token) const = 0;
};

struct DeviceInfo
{
    juce::String name = "none";
    int outputLatencySamples = 0;
    int blockSize = 0;
};

class Controller
{
public:
    Controller(Engine& engine, StateStore& store, PluginLoader& loader, MainThreadRunner runner,
               IWindowHost* windows = nullptr);

    void setDeviceInfo(const DeviceInfo& info);

    // Each returns the reply body; failures throw protocol::ProtocolError.
    juce::var status();
    juce::var scan(const juce::StringArray& formats, const juce::StringArray& paths, bool pathsGiven);
    juce::var describe(const PluginRef& ref);
    juce::var load(const juce::String& token, PluginRef plugin);
    juce::var unload(const juce::String& token);
    juce::var list();
    juce::var show(const juce::String& token, std::optional<bool> onTop, std::optional<std::pair<int, int>> topLeft);
    juce::var hide(const juce::String& token);
    juce::var saveState(const juce::String& token);
    juce::var restoreState(const juce::String& token);
    juce::var scheduleEvents(const juce::String& token, const juce::var& events);

    void unloadAll();
    /** Re-prepares every instrument (after the device changed rate/block size). */
    void reprepareAll();

    /** Runs fn(processor) on the message thread; false if the token is not loaded. (Tests / tools.) */
    bool withProcessor(const juce::String& token, const std::function<void(juce::AudioProcessor&)>& fn);

private:
    struct Entry
    {
        int slot = -1;
        std::uint32_t gen = 0;
        Instrument* instrument = nullptr;
        PluginRef plugin;
        bool onTop = false;
        std::optional<std::pair<int, int>> topLeft; // last window position, remembered in memory + state file
        juce::String loadedAt;
    };

    void runOnMain(const std::function<void()>& fn);
    template <class F> auto onMain(F&& f);

    juce::var doLoad(const juce::String& token, PluginRef plugin); // message thread
    void rememberWindowPosition(const juce::String& token); // message thread
    Entry requireEntry(const juce::String& token) const;
    Entry* findLocked(const juce::String& token);

    Engine& engine;
    StateStore& store;
    PluginLoader& loader;
    MainThreadRunner runner;
    IWindowHost* windows;

    mutable std::mutex mutex; // guards entries + device (never held while loading plugins)
    std::map<juce::String, Entry> entries;
    DeviceInfo device;
};

} // namespace delta
