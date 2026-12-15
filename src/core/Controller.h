// Non-real-time instrument management: tokens, loading, windows, state, event scheduling.
#pragma once
#include "Capture.h"
#include "Engine.h"
#include "EngineSettings.h"
#include "EventHub.h"
#include "PluginLoader.h"
#include "PluginScanService.h"
#include "Params.h"
#include "Protocol.h"
#include "StateStore.h"
#include "WindowTypes.h"
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <thread>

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
    /** Current frame + display of a shown window; for a hidden one the last known (nullopt if never shown). */
    virtual std::optional<WindowGeometry> geometry(const juce::String& token) const = 0;
    /** Receives every show / hide / user move (debounced) / user close. Called on the message thread. */
    virtual void setListener(std::function<void(const WindowEvent&)> listener) = 0;
};

/** A plugin window was shown, hidden, moved or closed (host -> controller -> "windows" event). */
struct DeviceInfo
{
    juce::String name = "none";
    int outputLatencySamples = 0;
    int blockSize = 0;
    int inputLatencySamples = 0;
    double sampleRate = 0.0;
};

class Controller
{
public:
    Controller(Engine& engine, StateStore& store, PluginLoader& loader, PluginScanService& scanner,
               MainThreadRunner runner,
               IWindowHost* windows = nullptr);

    ~Controller();

    double sampleRate() const { return engine.sampleRate(); }
    void setDeviceInfo(const DeviceInfo& info);
    /** Optional: closes and reopens the audio device (message thread; null = unavailable, e.g. --no-audio). */
    void setDeviceRestarter(std::function<bool()> r) { deviceRestarter = std::move(r); }

    /** Where engine-settings.json lives and how the device is told about a new buffer size (message thread; returns an
        error or empty). `available` lists the buffer sizes the open device offers (empty = unknown). */
    struct SettingsHooks
    {
        juce::File file;
        std::function<juce::String(int bufferSize)> applyBuffer;
        std::function<std::vector<int>()> availableBuffers;
    };
    void setSettingsHooks(SettingsHooks h) { settingsHooks = std::move(h); }
    /** Optional: load/unload notifications and the played-stream token table. Call before serving requests. */
    void setEventHub(EventHub* h);

    // Each returns the reply body; failures throw protocol::ProtocolError.
    juce::var status();
    /** Starts a background scan; with `wait` blocks (up to waitTimeoutMs) and returns the status body. */
    juce::var scan(const ScanOptions& options, bool wait, int waitTimeoutMs);
    juce::var scanStatus(const juce::String& scanId);
    /** Runs the out-of-process scanner on the calling (socket) thread, never on the message thread. */
    juce::var describe(const PluginRef& ref, int timeoutMs, bool rescanBlocked);
    /** The plugin description is resolved on the calling thread (cache or scanner process); only the
        instantiation runs on the message thread. */
    juce::var load(const juce::String& token, PluginRef plugin, int scanTimeoutMs = defaultScanTimeoutMs,
                   bool allowInProcessDescribe = false, bool applyInit = true);
    juce::var unload(const juce::String& token);
    juce::var list();
    juce::var show(const juce::String& token, std::optional<bool> onTop, std::optional<std::pair<int, int>> topLeft);
    juce::var hide(const juce::String& token);
    juce::var saveState(const juce::String& token);
    /** `stateToken` (default: `token`) names the state file to apply. */
    juce::var restoreState(const juce::String& token, bool allowInProcessDescribe = false,
                           const juce::String& stateToken = {}, bool applyInit = true);
    // ---- init events (instrument.init.*) ----------------------------------------------------
    /** Validates and normalises init events (cc / pitchBend / param, no `at`); throws invalid_field. */
    static juce::var normaliseInitEvents(const juce::var& events);
    juce::var initSet(const juce::String& token, const juce::var& events, int delayMs);
    juce::var initGet(const juce::String& token);
    juce::var initClear(const juce::String& token);
    /** Re-sends the stored init events (`delayMs` overrides the stored delay). The token must be loaded. */
    juce::var initApply(const juce::String& token, std::optional<int> delayMs = std::nullopt);
    /** Sends `events` (already normalised) -- or, with a void `events`, the token's stored ones -- to a loaded token
        and publishes "initApplied". Returns {exists, applied, failed, delayMs, errors?}; applied is 0 and nothing is
        published when there is nothing to send. `source`: load | restore | template | apply. */
    juce::var applyInitEvents(const juce::String& token, const juce::String& source, const juce::var& events = {},
                              std::optional<int> delayMs = std::nullopt);
    /** Same, but a broken init file is reported as failed instead of thrown (used after load / restore). */
    juce::var applyInitQuietly(const juce::String& token, const juce::String& source);
    /** Remembers the always-on-top flag of a loaded token (applies when its window is next shown). */
    void setOnTop(const juce::String& token, bool onTop);
    /** The plugin a token was loaded with (nullopt if not loaded). */
    std::optional<PluginRef> loadedPlugin(const juce::String& token) const;
    /** Engine slot of a loaded token (nullopt if not loaded). */
    std::optional<int> slotOf(const juce::String& token) const;
    /** `engine.latency`: the live-play latency probe (see LatencyProbe.h), optionally reset afterwards. */
    juce::var latency(bool reset);
    /** engine.status.sleep / engine.sleep.set reply: plugin sleep settings and counters. */
    juce::var sleepSummary() const;
    /** engine.sleep.set: changes the given fields (enabled, thresholdDb, holdMs), keeps the rest. */
    juce::var sleepSet(const juce::var& params);
    juce::var renderSummary();
    /** `engine.cost`: position + smoothed render cost of every loaded instrument (prerender load curve). */
    juce::var cost();
    juce::var renderThreadsSet(const juce::var& params);
    juce::var audioRestart();
    juce::var settingsGet();
    juce::var settingsSet(const juce::var& params);
    /** instrument.cc.drop.set: controllers of this instrument that only `source:"timbre"` events may write (others are dropped). */
    /** instrument.trim.set {token, db}: output trim of the instrument in dB (-24..12), smoothed on the audio thread. */
    juce::var trimSet(const juce::String& token, const juce::var& params);
    /** instrument.output.set {token, pair?, width?}: which stereo output of the plugin feeds the mix (1 = main, 2.. = auxiliary
        pairs, needs --aux-outputs) and the stereo width (side x width, 0..2) of that output. */
    juce::var outputSet(const juce::String& token, const juce::var& params);
    juce::var ccDropSet(const juce::String& token, const juce::var& controllers);
    juce::var scheduleEvents(const juce::String& token, const juce::var& events);

    // ---- deep parameters (instrument.params.*) ----------------------------------------------
    juce::var paramsList(const juce::String& token, bool refresh);
    juce::var paramsGet(const juce::String& token, const juce::var& ids);
    /** Values go through the event FIFO to the audio thread and apply at the start of the next block. */
    juce::var paramsSet(const juce::String& token, const juce::var& values);
    /** `items`: [{id, text}] -> [{id, value, text}] via getValueForText. */
    juce::var paramsFromText(const juce::String& token, const juce::var& items);
    /** Publishes "param" / "paramsChanged" events collected from the plugins since the last call (coalesced per id).
        Called by the controller's own poll thread every 20 ms; tests call it directly. */
    void flushParamEvents();

    // ---- capture (capture.*): engine output to WAV --------------------------------------------
    /** `master` default: true when `tokens` is absent, false when present. Failures throw protocol::ProtocolError. */
    juce::var captureStart(const juce::String& path, std::optional<bool> master,
                           const std::optional<juce::StringArray>& tokens, std::optional<juce::int64> at,
                           bool background = false, const juce::var& sums = {}, std::optional<juce::int64> outputPairs = std::nullopt);
    juce::var captureStop(bool background = false);
    juce::var captureStatus(bool background = false);
    /** Tests: ring capacity (frames) for the next capture; 0 = default. */
    void setCaptureRingFrames(int frames) { captureRingFrames = frames; }
    /** Tests: pause / resume the writer thread of the running capture. */
    void setCaptureWriterPaused(bool paused);

    /** Also stops a running capture (files are finalised). */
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

    juce::var instrumentTokens() const; // [{token,name,format}] for the "instruments" event
    void runOnMain(const std::function<void()>& fn);
    std::function<bool()> deviceRestarter;
    SettingsHooks settingsHooks;
    template <class F> auto onMain(F&& f);

    /** Calling thread. nullopt for "internal"; throws load_failed (with the reason) otherwise on failure. */
    std::optional<juce::PluginDescription> resolveDescription(const PluginRef& ref, int timeoutMs,
                                                              bool rescanBlocked, bool allowInProcessDescribe = false,
                                                              bool* describedInProcess = nullptr);
    juce::var doLoad(const juce::String& token, PluginRef plugin, const juce::PluginDescription* desc,
                     bool describedInProcess = false); // message thread
    void rememberWindowPosition(const juce::String& token); // message thread
    Entry requireEntry(const juce::String& token) const;
    Entry* findLocked(const juce::String& token);

    juce::var captureBody(CaptureSession& s, bool stopped);
    /** Unpublish, finalise, drop the session. Returns the final body; null var when nothing was running. */
    juce::var stopCaptureLocked(bool& wasRunning, bool removeIfNothingCaptured = false, bool background = false);

    std::mutex captureMutex;                    // serialises capture.start/stop/status
    std::unique_ptr<CaptureSession> captureSession;   // the user's capture
    std::unique_ptr<CaptureSession> bgCaptureSession; // the background capture (prerender recording), independent of it
    std::atomic<bool> capturing { false };
    std::atomic<bool> bgCapturing { false };
    int captureRingFrames = 0;

    Engine& engine;
    StateStore& store;
    PluginLoader& loader;
    PluginScanService& scanner;
    MainThreadRunner runner;
    IWindowHost* windows;
    EventHub* hub = nullptr;

    std::shared_ptr<ParamWatcher> requireWatcher(const juce::String& token) const;

    mutable std::mutex watchMutex;
    std::map<juce::String, std::shared_ptr<ParamWatcher>> watchers; // created at load, dropped at unload (message thread)
    std::thread paramThread;
    std::mutex paramWakeMutex;
    std::condition_variable paramWake;
    bool paramStop = false;

    mutable std::mutex mutex; // guards entries + device (never held while loading plugins)
    std::map<juce::String, Entry> entries;
    DeviceInfo device;
};

} // namespace delta
