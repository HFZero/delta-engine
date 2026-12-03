// DELTA Acoustics in the engine output (M3 start): the control side.
//
// The engine renders every instrument into its own scratch buffer; instruments routed to an Acoustics source are
// not mixed dry but handed to the library (dacoust_live), which returns the stereo mic mix (direct + early + late).
// This class owns the library object and everything that is "control thread only" in the library contract:
// create / destroy, set_hall (with its cross-fade), add / move / remove source, balance, collect.
//
// Threads
//   audio thread  : Engine::process() -> AcousticsSink::process() -> dacoust_live_process(). Nothing else.
//   socket threads: the acoustics.* commands (a hall switch builds scenes: up to about a second, never on the audio thread).
//   tick thread   : every 20 ms reconciles sources with the loaded instruments, retries hand-offs the library
//                   reported as pending, calls dacoust_live_collect().
//
// Without the library (DELTA_WITH_ACOUSTICS=0) the class still exists: every command except acoustics.status fails with
// acoustics_unavailable and nothing is read or written.
#pragma once
#include "Controller.h"
#include "Engine.h"
#include "StateStore.h"
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace delta
{

/** Where a source stands in the hall: a stage position name of the hall ("cellos") or free coordinates (metres). */
struct AcousticsPlacement
{
    juce::String position; // non-empty = named stage position (x..az ignored)
    float x = 0.0f, y = 0.0f, z = 0.0f, az = 0.0f;
    bool named() const { return position.isNotEmpty(); }
    juce::var toVar() const;
    static std::optional<AcousticsPlacement> fromVar(const juce::var& v, juce::String& error);
};

class AcousticsService
{
public:
    static constexpr const char* defaultHall = "abbey_road_studio1";
    static constexpr const char* defaultMode = "compose";

    AcousticsService(Engine& engine, Controller& controller, StateStore& store);
    ~AcousticsService();

    /** True when the library is linked in (DELTA_WITH_ACOUSTICS). */
    static constexpr bool compiledIn =
#if DELTA_WITH_ACOUSTICS
        true;
#else
        false;
#endif

    /** `acousticsDir`: the delta-acoustics checkout (informational); `presetsDir` empty = <acousticsDir>/presets.
        Empty acousticsDir = the directory the engine was built with (when built with acoustics). Call before use. */
    void configure(const juce::File& acousticsDir, const juce::File& presetsDir = {});
    bool available() const { return compiledIn; }

    /** Reads <stateDir>/acoustics.json and, when it says "enabled", enables (blocks while the hall is built). Never throws. */
    juce::String restore();

    // Each returns the reply body; failures throw protocol::ProtocolError.
    juce::var status() const;
    /** Short form for engine.status. */
    juce::var summary() const;
    juce::var enable(const std::optional<juce::String>& hall, const std::optional<juce::String>& mix,
                     const std::optional<juce::String>& mode);
    juce::var disable();
    /** Engine shutdown: withdraws the sink and frees the library object WITHOUT touching the saved state. */
    void stop();
    juce::var hallSet(const juce::String& hall, const std::optional<juce::String>& mix,
                      const std::optional<juce::String>& mode);
    juce::var sourceSet(const juce::String& token, const AcousticsPlacement& placement);
    juce::var sourceRemove(const juce::String& token);
    juce::var balanceSet(float directDb, float earlyDb, float lateDb, std::optional<float> wetDb);

    /** One pass of the tick thread (tests call it too): attaches / detaches sources to match the loaded instruments and
        the placements, re-routes slots that changed, retries pending moves, collects retired library objects. */
    void reconcile();

    /** Template integration. exportConfig: void when there is nothing worth saving (or no library). */
    juce::var exportConfig(const std::optional<juce::StringArray>& tokens) const;
    /** Applies the "acoustics" block of a template. Returns "" or a message (the template load itself never fails for it). */
    juce::String applyConfig(const juce::var& block);
    /** Validates the block without applying it. Returns "" or a message. */
    static juce::String validateConfig(const juce::var& block);

private:
    struct Config
    {
        bool enabled = false;
        juce::String hall = defaultHall;
        juce::String mix; // empty = the library default (decca)
        juce::String mode = defaultMode;
        float directDb = 0.0f, earlyDb = 0.0f, lateDb = 0.0f, wetDb = 0.0f;
        std::map<juce::String, AcousticsPlacement> sources;
    };
    struct Attached
    {
        int id = -1;
        int slot = -1;
        AcousticsPlacement placed;           // what the library currently has
        std::optional<AcousticsPlacement> pending; // a move the library has not taken yet
        int tries = 0;
    };
    struct Live; // library object + sink (defined in the .cpp)

    juce::var statusLocked() const;
    void persist() const; // stateMutex NOT held
    juce::File stateFile() const { return store.directory().getChildFile("acoustics.json"); }
    // all *Locked functions: opMutex held
    void enableLocked();
    void disableLocked();
    void rebuildLocked();
    void reconcileLocked();
    bool attachLocked(const juce::String& token, const AcousticsPlacement& p, int slot, juce::String& error);
    void detachLocked(const juce::String& token);
    void tickLoop();
    Config configCopy() const;
    bool isEnabledNow() const { std::lock_guard<std::mutex> l(stateMutex); return isEnabled; }

    Engine& engine;
    Controller& controller;
    StateStore& store;

    juce::File acousticsDir, presetsDir;

    std::mutex opMutex;                // serialises every library call (create, set_hall, add / move / remove, collect)
    std::unique_ptr<Live> live;        // opMutex
    std::map<juce::String, Attached> attached; // opMutex (copied to `view` for status)
    double liveRate = 0.0;             // opMutex
    std::map<juce::String, juce::String> failed; // opMutex: token -> why its source could not be attached (not retried)

    mutable std::mutex stateMutex;     // plain data below + `view`; never held during a library call
    Config cfg;
    juce::String lastError;
    juce::String libVersion;
    juce::StringArray positions;
    struct ViewEntry { int id; int slot; bool pending; AcousticsPlacement placed; };
    std::map<juce::String, ViewEntry> view;
    bool isEnabled = false;            // a live object is published to the audio thread

    std::thread tick;
    std::mutex wakeMutex;
    std::condition_variable wake;
    bool stopping = false;
};

} // namespace delta
