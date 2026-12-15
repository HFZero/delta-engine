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
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace delta
{

/** A source that is a section of players, not a point (dacoust_live_add_source_ext): extent in metres, width axis in degrees (azimuth from +x towards +y),
    emitter count (0 = automatic, at most 8), stereoIn = the left half of the source is fed from the left input, the right half from the right input. */
struct AcousticsExtent
{
    float width = 0.0f, depth = 0.0f, height = 0.0f, widthAxis = 90.0f;
    int emitters = 0;
    bool stereoIn = false;
    bool any() const { return width > 0.0f || depth > 0.0f || height > 0.0f || emitters > 0 || stereoIn; }
    bool operator==(const AcousticsExtent& o) const { return width == o.width && depth == o.depth && height == o.height && widthAxis == o.widthAxis && emitters == o.emitters && stereoIn == o.stereoIn; }
};

/** Where a source stands in the hall: a stage position name of the hall ("cellos") or free coordinates (metres). */
struct AcousticsPlacement
{
    juce::String position; // non-empty = named stage position (x..az ignored)
    float x = 0.0f, y = 0.0f, z = 0.0f, az = 0.0f;
    float el = 0.0f; // elevation in degrees (-90..90), coordinate placements only; rendered via dacoust_live >= 1.2.0
    juce::String directivity; // coordinate placements only: a directivity of the library (directivity.json), e.g. kept from the stage position the source left; empty = omni
    AcousticsExtent extent; // optional, for named and coordinate placements: a section (width / depth / height) instead of a point
    bool named() const { return position.isNotEmpty(); }
    juce::var toVar() const;
    static std::optional<AcousticsPlacement> fromVar(const juce::var& v, juce::String& error);
};

/** A mic override of the current mix (metres / degrees, hall coordinates). The pattern of the mic never changes. */
struct AcousticsMic
{
    float x = 0.0f, y = 0.0f, z = 0.0f, az = 0.0f, el = 0.0f;
    bool operator==(const AcousticsMic& o) const { return x == o.x && y == o.y && z == o.z && az == o.az && el == o.el; }
    juce::var toVar() const;
    static std::optional<AcousticsMic> fromVar(const juce::var& v, juce::String& error);
};

struct AcousticsHallInfo; // what the engine reads from a hall file (source region, stage positions); defined in the .cpp

/** What the hall switch did to a source whose placement did not fit the new hall. */
struct AcousticsRemap
{
    juce::String token;
    AcousticsPlacement from, to;
    juce::String reason;
    juce::var toVar() const;
};

class AcousticsService
{
public:
    static constexpr const char* defaultHall = "abbey_road_studio1";
    static constexpr const char* defaultMode = "compose";
    /** True when the library places sources with an elevation. Requires dacoust_live >= 1.2.0 (dacoust_live_add_source_ex /
        move_source_ex), which the engine now needs; `el` is passed to the library for coordinate placements. */
    static constexpr bool kSourceElevationApplied = true;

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
    /** Monotonic change counter (status.version). Starts at 0 on every engine start. */
    std::uint64_t version() const { return revision.load(); }
    /** Counts one change; returns the new version. */
    std::uint64_t bumpVersion() { return ++revision; }
    juce::var enable(const std::optional<juce::String>& hall, const std::optional<juce::String>& mix,
                     const std::optional<juce::String>& mode);
    juce::var disable();
    /** Engine shutdown: withdraws the sink and frees the library object WITHOUT touching the saved state. */
    void stop();
    /** `micsFile`: absolute path of a mic file replacing the hall's own (empty string = the hall's own; nullopt = keep it
        while the hall stays the same, drop it on a hall change). Reply: the status body plus `remapped` (see the contract). */
    juce::var hallSet(const juce::String& hall, const std::optional<juce::String>& mix,
                      const std::optional<juce::String>& mode, const std::optional<juce::String>& micsFile = std::nullopt);
    juce::var micList();
    /** az / el not given = the mic's current values. */
    juce::var micSet(const juce::String& name, float x, float y, float z, std::optional<float> az, std::optional<float> el);
    juce::var micReset();
    juce::var positionsList();
    juce::var sceneSave(const juce::String& name);
    juce::var sceneLoad(const juce::String& name);
    juce::var sceneList();
    static bool validSceneName(const juce::String& name);

    /** How long a library hand-over that reports "pending" is retried (default 5000 ms, step 20 ms). Tests lower it. */
    void setHandoffBudgetMs(int ms) { handoffBudgetMs = ms; }
    /** Runs `call` (returns 0 = ok, else fills `message`) again while the message says the previous hand-off is pending,
        for at most `budgetMs`. Returns the last result. Public so the retry itself can be tested without a library. */
    static int retryWhilePending(int budgetMs, int stepMs, const std::function<int(juce::String& message)>& call,
                                 juce::String& message);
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
        juce::String micsFile;                   // empty = the hall's own mic file
        std::map<juce::String, AcousticsMic> mics; // overrides of the current mix, by mic name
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
    /** A19: the layout of a source relative to the mic array of the hall it was last placed in ({d, theta, face, z}, see dacoust_stage_to_rel).
        Kept across hall switches so that a smaller hall that squeezed a source does not lose its original distance. Valid only while the
        stored placement is still `expected` (not moved since the switch that made it) and no mic override is set. */
    struct RelEntry
    {
        float rel[4] = { 0, 0, 0, 0 };
        AcousticsPlacement expected;
    };
    std::map<juce::String, RelEntry> relCache; // opMutex
    struct Live; // library object + sink (defined in the .cpp)

    juce::var statusLocked() const;
    AcousticsHallInfo readHall(const juce::String& hall) const; // presetsDir must not change meanwhile (set once at start-up)
    /** Switches the live hall (or only stores when disabled) with the remapping of the sources. opMutex held. */
    void switchHallLocked(const juce::String& hall, const std::optional<juce::String>& mix, const std::optional<juce::String>& mode,
                          const std::optional<juce::String>& micsFile, std::vector<AcousticsRemap>& remaps);
    juce::var micListLocked();
    void micSetLocked(const juce::String& name, float x, float y, float z, std::optional<float> az, std::optional<float> el);
    void micResetLocked();
    /** Makes the mic overrides equal to `target` (reset + set, only when they differ). Returns "" or the problems. */
    juce::String applyMics(const std::map<juce::String, AcousticsMic>& target);
    juce::var statusBodyWithRemaps(const std::vector<AcousticsRemap>& remaps);
    juce::File sceneDir() const { return store.directory().getChildFile("acoustics-scenes"); }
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
    std::atomic<std::uint64_t> revision { 0 };
    juce::StringArray positions;
    struct ViewEntry { int id; int slot; bool pending; AcousticsPlacement placed; };
    std::map<juce::String, ViewEntry> view;
    bool isEnabled = false;            // a live object is published to the audio thread

    std::thread tick;
    std::mutex wakeMutex;
    std::condition_variable wake;
    bool stopping = false;
    int handoffBudgetMs = 5000;        // opMutex
};

} // namespace delta
