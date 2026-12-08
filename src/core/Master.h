// Master output stage: gain -> safety limiter -> meters. Applied to the engine output after the instruments and
// DELTA Acoustics have been summed.
//
// MasterBus   : real-time part, owned by the Engine. process() never allocates, locks or waits; everything it shares
//               with other threads is a lock-free atomic.
// MasterService: control part (commands master.gain.set / master.limiter.set / master.meter, persistence in
//               <stateDir>/master.json, the "master" block of templates).
//
// Limiter: ZERO LATENCY (0 samples added). It cannot look ahead, so it is a peak limiter with instant attack: the
// gain drops at once to ceiling / peak of the current sample (linked across channels) and recovers with a fast
// exponential release (50 ms). The output never exceeds the ceiling. It is a safety net, not a mastering tool: a very
// hot signal is audibly distorted. The latency-sensitive live path never pays a lookahead.
#pragma once
#include "Protocol.h"
#include <juce_core/juce_core.h>
#include <atomic>
#include <cstdint>
#include <mutex>

namespace delta
{

class StateStore;

struct MeterReading
{
    static constexpr int maxChannels = 8;
    int channels = 2;
    float peakDb[maxChannels] {};   // dBFS of the output (after limiter), floor -150
    float rmsDb[maxChannels] {};
    std::uint64_t clips = 0;        // samples above 0 dBFS (after gain, before the limiter), per channel, cumulative since reset
    std::uint64_t nonFinite = 0;    // samples that were NaN / inf / beyond +-1e6 on arrival at the master and were replaced by 0, cumulative
    float limiterGrMaxDb = 0.0f;    // largest limiter gain reduction since the last read / reset, dB (>= 0)
};

class MasterBus
{
public:
    static constexpr int maxChannels = MeterReading::maxChannels;
    static constexpr float defaultCeilingDb = -0.3f;
    static constexpr float minGainDb = -100.0f, maxGainDb = 24.0f;
    static constexpr float minCeilingDb = -24.0f, maxCeilingDb = 0.0f;
    static constexpr float releaseMs = 50.0f;
    static constexpr int limiterLatencySamples = 0;

    MasterBus();

    /** Message thread. */
    void prepare(double sampleRate);

    // ---- any thread (control) ----
    /** `db` = -infinity mutes. */
    void setGainDb(float db);
    void setLimiter(bool enabled, float ceilingDb);
    /** Hold accumulators (since the last reset); `reset` starts a new interval and zeroes the clip counter. */
    MeterReading read(bool reset);
    /** Window accumulators used by the "meter" topic (consumed by one reader: the event hub). */
    MeterReading takeWindow();
    /** Samples replaced by silence by the always-on sanitizer (NaN / inf / beyond +-1e6), cumulative. */
    std::uint64_t nonFiniteSampleCount() const { return nonFiniteCount.load(std::memory_order_relaxed); }

    // ---- audio thread ----
    void process(float* const* out, int numChannels, int offset, int n) noexcept;

private:
    struct Acc
    {
        std::atomic<float> peak[maxChannels];
        std::atomic<double> sumSq[maxChannels];
        std::atomic<std::uint64_t> count { 0 };
        std::atomic<float> minGain { 1.0f };
        std::atomic<int> channels { 2 };
        Acc() { reset(); }
        void reset() noexcept;
    };
    static MeterReading collect(Acc& a, bool reset) noexcept;

    std::atomic<float> targetGain { 1.0f };
    std::atomic<bool> limiterOn { true };
    std::atomic<float> ceilingLin { 0.96605088f }; // -0.3 dBFS
    std::atomic<float> releaseCoef { 0.9996f };

    float smoothedGain = 1.0f; // audio thread only
    float limReduction = 0.0f; // audio thread only: 1 - limiter gain

    Acc hold, window;
    std::atomic<std::uint64_t> clipCount { 0 };
    std::atomic<std::uint64_t> nonFiniteCount { 0 };
};

class MasterService
{
public:
    MasterService(MasterBus& bus, StateStore& store) : bus(bus), store(store) {}

    // Each returns the reply body; failures throw protocol::ProtocolError.
    juce::var gainSet(const juce::var& request);       // {db: number | null | "-inf"}
    juce::var limiterSet(const juce::var& request);    // {enabled, ceilingDb?}
    juce::var meter(bool reset);
    /** engine.status.master: gain, limiter and the (non-resetting) meter reading. */
    juce::var summary();

    /** Template block: {gainDb, limiter:{enabled, ceilingDb}}. */
    juce::var exportConfig() const;
    static juce::String validateConfig(const juce::var& block);
    /** Applies a validated block (fields not present are kept) and persists. Returns "" or a problem. */
    juce::String applyConfig(const juce::var& block);

    /** Start-up: reads master.json (if any) and applies it. Returns a warning or empty. */
    juce::String restore();

    static juce::var meterToVar(const MeterReading& m);

private:
    void persist() const;
    juce::File stateFile() const;
    juce::var configVar() const; // mutex held by caller or not needed: copies under lock

    MasterBus& bus;
    StateStore& store;
    mutable std::mutex mutex;
    float gainDb = 0.0f;        // -infinity = muted
    bool limiterEnabled = true;
    float ceilingDb = MasterBus::defaultCeilingDb;
};

} // namespace delta
