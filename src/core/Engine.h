// Real-time core: lock-free event hand-off, sample-accurate scheduling, plugin graph.
//
// Threading model
//   audio thread     : Engine::process() only. No allocation, locks, waits or I/O.
//   producer threads : Engine::pushEvents() (socket threads). Serialised among themselves by a
//                      mutex that the audio thread never touches => effectively SPSC.
//   message thread   : attach()/detach()/prepare(). Instruments are published to the audio
//                      thread with an atomic pointer store and retired (waited for, then
//                      destroyed) on the message thread, never in the callback.
#pragma once
#include "RenderPool.h"
#include "LatencyProbe.h"
#include "Master.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <memory>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace delta
{

struct ParamTable;
class CaptureSession;

struct EngineConfig
{
    /** Instrument slots (hosted plugin instances). Every per-slot table is preallocated at this size, so raising it costs
        memory only (about 100 bytes per slot plus the follower-mix scratch, which is committed lazily), and the audio thread
        walks only the slots up to `slotHighWater()`, not the whole table. 1024 holds the whole Cubase template (hundreds of
        tracks) with room for growth. The real ceiling is CPU: render is single-threaded (see docs/LIMITS.md). */
    static constexpr int maxInstruments = 1024;
    static constexpr int fifoCapacity = 8192;          // events in flight socket -> audio
    static constexpr int playedFifoCapacity = 16384;   // "played" records audio thread -> event hub
    static constexpr int pendingCapacity = 8192;       // scheduled, not yet due (audio thread heap)
    static constexpr int maxEventsPerBlockPerInstrument = 1024;
    /** Per-instrument MIDI buffer reserve: room for maxEventsPerBlockPerInstrument routed events plus a full replay of
        the controllers deferred while the instrument slept (16 channels * 120 controllers + 16 pitch bends), 9 bytes each. */
    static constexpr int maxDeferredReplay = 16 * 120 + 16;
    static constexpr int midiReserveBytes = 32 * 1024;
    static_assert(midiReserveBytes >= (maxEventsPerBlockPerInstrument + maxDeferredReplay) * 9, "MIDI reserve too small");
    /** A processing chunk is split at parameter-event sample offsets into at most this many sub-blocks;
        parameter events beyond that are applied together at the last split point (see docs, "param" events). */
    static constexpr int maxSubBlocks = 32;
};

enum class EventType : std::uint8_t { noteOn, noteOff, cc, pitchBend, param, gain };

/** One scheduled MIDI-ish event. `at` is an absolute engine sample position. */
struct ScheduledEvent
{
    std::int64_t at = 0;
    std::uint32_t gen = 0;      // generation of the target slot (guards against stale events)
    std::uint16_t slot = 0;
    EventType type = EventType::noteOn;
    std::uint8_t channel = 0;   // 0..15
    std::uint8_t data1 = 0;     // note or controller
    std::uint16_t data2 = 0;    // velocity / cc value (0..127) or pitch bend (0..16383)
    std::uint32_t param = 0;    // EventType::param: index into the parameter-table snapshot it was resolved against;
                                // noteOn: sampler start offset in output frames; gain: ramp length in samples
    std::uint32_t paramGen = 0; // EventType::param: generation of that snapshot (dropped if no longer current)
    float value = 0.0f;         // EventType::param: normalised value 0..1; gain: target linear gain
    std::uint32_t probeTicket = 0; // latency probe record of a live noteOn (0 = not probed)
    bool timbre = false;        // cc from the composer's timbre writer (the only source allowed through a cc drop list)
    std::uint16_t tech = 0;     // technique tag (Engine::internTechnique); 0 = none. Only reported in the played stream.
    std::uint8_t flags = 0;     // eventFlag::*; only reported in the played stream
};

/** Bits of ScheduledEvent::flags / PlayedRecord::flags. */
namespace eventFlag
{
inline constexpr std::uint8_t keyswitch = 1; // a keyswitch note added by the performer, not a note of the music
inline constexpr std::uint8_t fallback = 2;  // the technique was substituted (performer default)
}

/** What the audio thread actually delivered to an instrument. Compact POD, travels in a lock-free FIFO. */
struct PlayedRecord
{
    std::int64_t at = 0;        // engine sample where it was rendered
    std::uint32_t gen = 0;
    std::uint16_t slot = 0;
    EventType type = EventType::noteOn;
    std::uint8_t channel = 0;
    std::uint8_t data1 = 0;
    std::uint16_t data2 = 0;
    std::uint16_t tech = 0;     // technique tag, see ScheduledEvent::tech
    std::uint8_t flags = 0;
};

/** Audio-thread consumer of the instrument outputs (DELTA Acoustics). Called once per render chunk, after every
    instrument has rendered; must not allocate, lock or wait. `inL[id]` / `inR[id]` are the outputs of the instruments
    routed to source `id` (nullptr = silent; `inR` nullptr = mono); `numIn` is one past the highest routed id. It OVERWRITES
    outL / outR with the mix of all sources; the engine adds that to the master and mutes the routed instruments' dry signal. */
class AcousticsSink
{
public:
    virtual ~AcousticsSink() = default;
    virtual void process(const float* const* inL, const float* const* inR, int numIn, float* outL, float* outR,
                         int frames) noexcept = 0;
    /** Optional parallel pass (stage B of docs/MULTICORE_RENDER.md), same inputs as process(). begin returns the number of
        jobs T (>= 1) the engine must run as parallelRender(k, T), k = 0..T-1, each once, on any threads, and wait for;
        then finish() writes the output like process(). A negative return = not possible (use process(); no finish).
        begin and finish run on the audio thread, parallelRender on the audio thread or a render pool worker; none may allocate, lock or wait. */
    virtual int parallelBegin(const float* const*, const float* const*, int, int, int) noexcept { return -1; }
    virtual void parallelRender(int, int) noexcept {}
    virtual void parallelFinish(float*, float*) noexcept {}
    static constexpr int maxSources = 1024; // = DACOUST_LIVE_MAX_SOURCES
};

/** A hosted processor plus its preallocated render scratch. Created on the message thread. */
class Instrument
{
public:
    /** `auxOutputs`: also enable the plugin's auxiliary output buses (e.g. Kontakt outputs 2..n), so they render into
        scratch channels 2.. and can be captured (capture.start `outputPairs`). They are never mixed to the master. */
    Instrument(std::unique_ptr<juce::AudioProcessor> processor, double sampleRate, int maxBlock, bool auxOutputs = false);
    ~Instrument();

    juce::AudioProcessor& processor() { return *proc; }
    /** Message thread: releases resources and hands the processor back (the Instrument becomes empty). */
    std::unique_ptr<juce::AudioProcessor> takeProcessor();

    /** Message thread. The snapshot currently published to the audio thread (never null). */
    std::shared_ptr<const ParamTable> paramTableOwner() const { return paramOwner; }

    // Audio thread. `staleParams` counts param events dropped because their snapshot generation is gone.
    void renderBlock(int numSamples, std::atomic<std::uint64_t>& staleParams) noexcept;
    const juce::AudioBuffer<float>& output() const { return scratch; }
    int mainOutputChannels() const { return mainOuts; }
    /** Any thread: output trim of this instrument in dB (-24..12; 0 = unity). The audio thread ramps to it linearly over each block (no clicks). */
    void setTrimDb(float db) noexcept { trimDbValue.store(db, std::memory_order_relaxed); trimTarget.store(std::pow(10.0f, db / 20.0f), std::memory_order_relaxed); }
    float trimDb() const noexcept { return trimDbValue.load(std::memory_order_relaxed); }
    /** Any thread: which stereo output of the plugin feeds the mix. 1 = the main output (default); 2.. = the plugin's auxiliary
        output pairs (Kontakt "st.2", ...), which exist only when the engine runs with --aux-outputs: without them (or when the
        plugin has no such pair) the main output is used. The same pair is what the acoustics engine receives. */
    void setOutputPair(int pair) noexcept { outPair.store(pair < 1 ? 1 : pair, std::memory_order_relaxed); }
    int outputPair() const noexcept { return outPair.load(std::memory_order_relaxed); }
    /** Any thread: stereo width of the selected output (mid/side: side x width; 1 = unchanged, 0 = mono, <= 2). */
    void setWidth(float w) noexcept { widthValue.store(w < 0.0f ? 0.0f : (w > 2.0f ? 2.0f : w), std::memory_order_relaxed); }
    float width() const noexcept { return widthValue.load(std::memory_order_relaxed); }
    /** First scratch channel of the selected output (L; R is the next one, or the same for a mono plugin). */
    int selectedChannel() const noexcept
    {
        const int pair = outPair.load(std::memory_order_relaxed);
        const int c = 2 * (pair - 1);
        return (pair > 1 && c + 1 < scratch.getNumChannels()) ? c : 0;
    }
    /** Blocks in which the plugin produced NaN / inf / absurd values (the block was replaced by silence). Cumulative. */
    std::uint64_t nonFiniteBlockCount() const { return nonFiniteBlocks.load(std::memory_order_relaxed); }

    /** A parameter change due inside the current chunk (offset in samples from the chunk start). */
    struct ParamEvent
    {
        int offset = 0;
        std::uint32_t index = 0;
        std::uint32_t gen = 0;
        float value = 0.0f;
    };

    juce::MidiBuffer midi;
    int midiCount = 0;                       // events routed this chunk (deferred controllers not included)                       // midi + param events routed this chunk (bounded)
    std::unique_ptr<ParamEvent[]> paramEvents; // preallocated, maxEventsPerBlockPerInstrument entries
    int paramCount = 0;

    /** An output gain change due inside the current chunk (EventType::gain): ramps linearly from the gain at `offset`
        to `target` over `ramp` samples (0 = a step). Applied after the trim, so the instrument's dry capture sees it. */
    struct GainEvent
    {
        int offset = 0;
        float target = 1.0f;
        int ramp = 0;
    };
    static constexpr int maxGainEvents = 8;
    std::array<GainEvent, maxGainEvents> gainEvents {};
    int gainCount = 0;
    /** Audio thread, instrument asleep: its output is silent, so the gain jumps to the target at once. */
    void jumpGain(float target) noexcept { gainNow = gainTo = target; gainLeft = 0; gainCount = 0; }

    // ---- sleep (audio thread only; see docs/PLUGIN_SLEEP.md) --------------------------------------------------
    /** True while processBlock() is skipped: no held notes, no MIDI and output below the threshold for the hold time. */
    bool isAsleep() const noexcept { return asleep; }
    /** Notes currently held (note on seen, note off not yet), over all channels. */
    int heldNoteCount() const noexcept { return heldCount; }

public:
    float renderCost() const noexcept { return renderCostNs.load(std::memory_order_relaxed); }

private:
    friend class Engine;
    /** Tracks held notes for a MIDI event that is delivered to the plugin. */
    void trackNote(EventType type, std::uint8_t channel, std::uint8_t note, std::uint16_t velocity) noexcept;
    void trackControllerDelivered(std::uint8_t channel, std::uint8_t controller) noexcept;
    /** Stores a controller / pitch bend that arrived while asleep (latest value per channel and controller). */
    void defer(const ScheduledEvent& ev) noexcept;
    /** Leaves sleep: the deferred controllers go into `midi` at offset 0, ahead of anything routed later. */
    void wake() noexcept;
    /** After a rendered chunk: counts quiet samples and falls asleep after `holdSamples` of them. True if it fell asleep. */
    bool updateSleep(int numSamples, float threshold, std::int64_t holdSamples) noexcept;

    /** Smoothed time of renderBlock + updateSleep per chunk, ns (always kept; written by the render thread, read by `engine.cost`). */
    std::atomic<float> renderCostNs { 0.0f };
    bool asleep = false;
    std::int64_t quietSamples = 0;
    std::array<std::uint64_t, 32> held {};      // 16 channels * 128 notes
    int heldCount = 0;
    std::array<std::uint8_t, 16 * 120> ccValue {};
    std::array<std::uint64_t, 32> ccDirty {};   // bit (channel * 128 + controller), controllers 0..119
    std::array<std::uint16_t, 16> bendValue {};
    std::uint16_t bendDirty = 0;
    bool anyDeferred = false;

    void renderBlockRaw(int numSamples, std::atomic<std::uint64_t>& staleParams) noexcept;
    std::unique_ptr<juce::AudioProcessor> proc;
    // Parameter-table snapshot: owner is touched on the message thread only; the audio thread reads `paramPtr`
    // (once per block) and never takes ownership. Swapped by Engine::publishParamTable().
    std::shared_ptr<const ParamTable> paramOwner;
    std::atomic<const ParamTable*> paramPtr { nullptr };
    juce::MidiBuffer segmentMidi;            // per-sub-block MIDI (preallocated)
    juce::AudioBuffer<float> scratch;
    int mainOuts = 2;
    std::atomic<std::uint64_t> nonFiniteBlocks { 0 };
    std::atomic<float> trimDbValue { 0.0f };
    std::atomic<float> trimTarget { 1.0f };
    std::atomic<int> outPair { 1 };
    std::atomic<float> widthValue { 1.0f };
    float trimNow = 1.0f; // audio thread only
    float gainNow = 1.0f, gainTo = 1.0f, gainStep = 0.0f; // gain events: current, target, per-sample step (audio thread only)
    int gainLeft = 0;                                    // samples of the running ramp still to go
    void applyGain(int numSamples) noexcept;
};

class Engine
{
public:
    struct Anchor
    {
        std::int64_t hostNs = 0;
        std::int64_t position = 0;
        double sampleRate = 48000.0;
        double speed = 0.0;
    };

    Engine();

    /** Message thread, before instruments are attached (or while detached). */
    void prepare(double sampleRate, int maxBlockSize);
    double sampleRate() const { return sr.load(); }
    int maxBlockSize() const { return maxBlock.load(); }

    void setRunning(bool r) { running.store(r); }
    bool isRunning() const { return running.load(); }
    /** Message thread, before instruments are loaded: instruments loaded afterwards enable their aux output buses
        (engine option --aux-outputs). Off by default: aux buses cost CPU and are not part of the mix. */
    void setAuxOutputs(bool on) { auxOuts = on; }
    bool auxOutputs() const { return auxOuts; }

    // ---- audio thread -------------------------------------------------------
    void process(float* const* out, int numChannels, int numSamples) noexcept;

    // ---- any thread ---------------------------------------------------------
    std::int64_t position() const { return pos.load(std::memory_order_acquire); }
    Anchor anchor() const;
    float cpuLoad() const { return cpu.load(std::memory_order_relaxed); }
    static std::int64_t hostNowNs();

    /** Pushes events (in order). Returns how many were accepted; the rest hit a full FIFO. */
    int pushEvents(const ScheduledEvent* events, int count);

    /** Master output stage (gain, safety limiter, meters), applied after instruments and acoustics. */
    MasterBus& master() { return masterBus; }
    const MasterBus& master() const { return masterBus; }

    /** Live-play latency probe (see LatencyProbe.h). */
    LatencyProbe& probe() { return latencyProbe; }
    const LatencyProbe& probe() const { return latencyProbe; }

    std::uint64_t fifoOverflowCount() const { return fifoOverflow.load(); }
    std::uint64_t pendingOverflowCount() const { return pendingOverflow.load(); }
    std::uint64_t staleEventCount() const { return staleEvents.load(); }
    /** Param events dropped because the parameter table they were resolved against was replaced. */
    std::uint64_t paramEventsStaleCount() const { return staleParamEvents.load(); }
    std::uint64_t lateEventCount() const { return lateEvents.load(); }
    /** Instrument blocks silenced because the plugin output was NaN / inf / absurd (all instruments, cumulative). */
    std::uint64_t nonFiniteInstrumentBlockCount() const { return nonFiniteInstrBlocks.load(std::memory_order_relaxed); }
    /** Acoustics blocks silenced because the sink output was NaN / inf / absurd (cumulative). */
    /** Chunks whose reverb pass ran on the render pool (stage B; cumulative). */
    std::uint64_t parallelAcousticsBlockCount() const { return parallelAcousticsBlocks.load(std::memory_order_relaxed); }
    std::uint64_t nonFiniteAcousticsBlockCount() const { return nonFiniteAcousticsBlocks.load(std::memory_order_relaxed); }
    /** Audio callbacks whose processing took longer than the buffer duration (cumulative). */
    std::uint64_t callbackOverrunCount() const { return callbackOverruns.load(std::memory_order_relaxed); }

    // ---- plugin sleep (any thread) ---------------------------------------------------------------------------
    struct SleepConfig
    {
        bool enabled = true;
        float thresholdDb = -90.0f; // output peak (all main channels) at or below this counts as quiet
        int holdMs = 1000;          // quiet time (no held notes, no MIDI) before the instrument sleeps
    };
    /** Takes effect from the next audio block. Disabling wakes every sleeping instrument. */
    void setSleepConfig(const SleepConfig& c);
    SleepConfig sleepConfig() const;
    /** Instruments whose processBlock() was skipped in the most recent audio block. */
    int sleepingCount() const { return sleepingNow.load(std::memory_order_relaxed); }
    /** Cumulative: times an instrument fell asleep / was woken. */
    std::uint64_t sleepCount() const { return sleeps.load(std::memory_order_relaxed); }
    std::uint64_t wakeCount() const { return wakes.load(std::memory_order_relaxed); }
    /** Instruments currently published to the audio thread (any thread). */
    int liveCount() const;
    /** One past the highest slot index that holds an instrument (audio loops stop here). */
    int slotHighWater() const { return slotHigh.load(std::memory_order_relaxed); }

    // ---- played stream (single consumer: the event hub thread) ----------------------
    /** While off the audio thread records nothing. */
    /** Technique tags for the played stream. Message/socket threads only (takes a mutex, may allocate); never the audio thread.
        Tags are stable for the engine run (the table only grows); 0 is "none". Returns 0 for an empty id or when full. */
    std::uint16_t internTechnique(const juce::String& id, const juce::String& path);
    bool techniqueInfo(std::uint16_t tag, std::string& id, std::string& path) const;
    void setPlayedCapture(bool on) { playedCapture.store(on, std::memory_order_relaxed); }
    /** Pops up to `max` records in render order; returns how many. */
    int popPlayed(PlayedRecord* out, int max) noexcept;
    /** Records lost because the played FIFO was full, since the previous call. */
    std::uint64_t takePlayedDropped() { return playedDropped.exchange(0); }

    // ---- message thread -----------------------------------------------------
    /** Publishes a capture session to the audio thread (the caller keeps ownership). */
    void publishCapture(CaptureSession* session, bool background = false) { (background ? bgCapture : capture).store(session); }
    /** Unpublishes and waits until the audio thread cannot be using it. False on timeout (audio thread stuck:
        the caller must then leak the session rather than free it). */
    bool unpublishCapture(bool background = false);

    struct Attached
    {
        int slot = -1;
        std::uint32_t gen = 0;
        Instrument* instrument = nullptr; // owned by the engine until detach()
    };
    /** Returns slot == -1 when all slots are used. */
    Attached attach(std::unique_ptr<Instrument> instrument);
    /** Unpublishes, waits until the audio thread cannot be using it, returns ownership. */
    std::unique_ptr<Instrument> detach(int slot);
    int attachedCount() const;
    // ---- acoustics routing (control thread) ---------------------------------------------------
    /** Publishes (or, with nullptr, withdraws) the sink. Withdrawing waits until the audio thread has left any block
        that may still use it; only then may the caller destroy the sink. False if the audio thread appears stuck. */
    bool setAcousticsSink(AcousticsSink* sink);
    /** Routes the instrument in `slot` to acoustics source `sourceId` (0..63); -1 = dry. Ignored while no sink is set. */
    void setAcousticsRoute(int slot, int sourceId);
    int acousticsRoute(int slot) const;
    /** Mix group (a "performer": several instruments that are one sound source). Output of `slot` is summed into the
        output of `leaderSlot` before routing (acoustics source or dry); `slot` is then not routed on its own. -1 = off.
        The leader's own output buffer is never modified, so per-token capture still sees each instrument dry. */
    void setMixInto(int slot, int leaderSlot);
    /** Per-part controller drop list: a cc event for `slot` whose controller is set in (lo = 0..63, hi = 64..127) is dropped
     *  at push time unless it carries `timbre` (docs/TIMBRAL_SHAPING.md: one writer of CC90-93). Any thread. */
    void setCcDrop(int slot, std::uint64_t lo, std::uint64_t hi);
    bool ccDropOf(int slot, std::uint64_t& lo, std::uint64_t& hi) const;
    std::uint64_t ccDroppedCount() const { return ccDropped.load(std::memory_order_relaxed); }
    int mixInto(int slot) const;

    // ---- multi-core render (docs/MULTICORE_RENDER.md) ----------------------------------------------------------
    /** Total threads that render instruments, the audio thread included; 1 = the serial path. Clamped to 1..16.
        Not for the audio thread. May be changed while audio runs. */
    void setRenderThreads(int total) { renderPool.setThreads(total); }
    int renderThreads() const { return renderPool.threads(); }
    RenderPool& renderThreadPool() { return renderPool; }
    /** Share of the buffer time spent inside the sink, smoothed (0 when none). */
    float acousticsLoad() const { return acousticsCpu.load(std::memory_order_relaxed); }

    /** Publishes a parameter-table snapshot for `instrument` (atomic swap), then waits until the audio thread has
        left any block that may still have used the previous snapshot, and only then releases it. */
    void publishParamTable(Instrument& instrument, std::shared_ptr<const ParamTable> table);

private:
    struct Pending
    {
        std::int64_t at;
        std::uint64_t seq;
        ScheduledEvent ev;
    };

    /** Message thread: waits until an in-flight callback (if any) has finished. False on timeout (audio thread stuck). */
    bool waitForBlockBoundary();
    void renderChunk(float* const* out, int numChannels, int offset, int n) noexcept;
    void drainFifo() noexcept;
    void recordPlayed(const ScheduledEvent& ev, std::int64_t at) noexcept;
    void pushPending(const ScheduledEvent& ev) noexcept;
    void publishAnchor(std::int64_t blockStart, std::int64_t hostNs) noexcept;

    std::atomic<double> sr { 48000.0 };
    std::atomic<int> maxBlock { 512 };
    std::atomic<bool> running { false };

    std::atomic<std::int64_t> pos { 0 };
    std::atomic<float> cpu { 0.0f };

    // anchor seqlock (single writer: audio thread)
    std::atomic<std::uint32_t> anchorVer { 0 };
    std::atomic<std::int64_t> anchorHostNs { 0 };
    std::atomic<std::int64_t> anchorPos { 0 };

    // audio <-> message thread quiescence: odd while inside process()
    std::atomic<std::uint64_t> callbackSeq { 0 };

    std::array<std::atomic<Instrument*>, EngineConfig::maxInstruments> live {};
    std::array<std::atomic<std::uint32_t>, EngineConfig::maxInstruments> gens {};
    std::array<std::unique_ptr<Instrument>, EngineConfig::maxInstruments> owners; // message thread

    bool auxOuts = false;
    std::atomic<CaptureSession*> capture { nullptr };
    std::atomic<CaptureSession*> bgCapture { nullptr }; // background capture, independent of the user's (docs: capture.start "background")
    void feedCapture(CaptureSession& cap, Instrument* const* inst, float* const* out, int numChannels, int offset,
                     std::int64_t blockStart, std::int64_t blockEnd, int n) noexcept;

    // socket -> audio FIFO
    juce::AbstractFifo fifo { EngineConfig::fifoCapacity };
    std::unique_ptr<ScheduledEvent[]> fifoBuffer;
    std::mutex producerMutex;

    static constexpr int acousticsPiece = 8192; // frames handed to the sink at once (larger chunks are split)
    std::atomic<AcousticsSink*> acousticsSink { nullptr };
    std::array<std::atomic<int>, EngineConfig::maxInstruments> acousticsId {};
    std::unique_ptr<float[]> acousticsOut; // 2 * acousticsPiece, audio thread only
    std::array<std::atomic<int>, EngineConfig::maxInstruments> mixLeader {};
    std::array<std::atomic<std::uint64_t>, 2 * EngineConfig::maxInstruments> ccDropMask {};
    std::atomic<std::uint64_t> ccDropped { 0 };
    std::atomic<int> slotHigh { 0 };
    std::unique_ptr<float[]> groupBuf; // maxInstruments * 2 * maxBlock, audio thread only (reallocated in prepare)
    size_t groupBufBlock = 0;
    std::atomic<float> acousticsCpu { 0.0f };

    RenderPool renderPool;
    std::array<int, EngineConfig::maxInstruments> renderJobs {};                 // audio thread only
    std::array<std::uint8_t, EngineConfig::maxInstruments> renderState {};       // 0 idle/asleep, 1 rendered, 2 fell asleep

    MasterBus masterBus;
    LatencyProbe latencyProbe;
    std::array<std::uint32_t, EngineConfig::maxInstruments> probeGen {}; // audio thread only

    // audio -> hub played FIFO (SPSC)
    juce::AbstractFifo playedFifo { EngineConfig::playedFifoCapacity };
    std::unique_ptr<PlayedRecord[]> playedBuffer;
    std::atomic<bool> playedCapture { false };
    mutable std::mutex techMutex;
    std::vector<std::pair<std::string, std::string>> techTable; // index = tag - 1
    std::map<std::pair<std::string, std::string>, std::uint16_t> techIndex;
    std::atomic<std::uint64_t> playedDropped { 0 };

    // audio-thread-only pending min-heap (preallocated)
    std::unique_ptr<Pending[]> heap;
    int heapCount = 0;
    std::uint64_t nextSeq = 0;

    std::atomic<bool> sleepEnabled { true };
    std::atomic<float> sleepThresholdDb { -90.0f };
    std::atomic<int> sleepHoldMs { 1000 };
    std::atomic<int> sleepingNow { 0 };
    std::atomic<std::uint64_t> sleeps { 0 }, wakes { 0 };

    std::atomic<std::uint64_t> fifoOverflow { 0 }, pendingOverflow { 0 }, staleEvents { 0 }, staleParamEvents { 0 }, lateEvents { 0 }, callbackOverruns { 0 }, nonFiniteInstrBlocks { 0 }, nonFiniteAcousticsBlocks { 0 }, parallelAcousticsBlocks { 0 };
};

} // namespace delta
