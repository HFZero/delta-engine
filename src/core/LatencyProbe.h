// Live-play latency probe: follows each live noteOn from socket receipt to audible onset.
//
// Stages (all host steady-clock ns, see Engine::hostNowNs):
//   receive  : the socket thread read the request line (set via markReceive(), per recv)
//   enqueue  : the event was written into the lock-free socket -> audio FIFO
//   render   : block start host time + sample offset, as seen by the audio callback that rendered it
//   onset    : first sample after the noteOn where the instrument's output exceeds -50 dBFS
//
// Threading: begin()/markEnqueue() run on socket threads; arm()/onInstrumentBlock() on the audio thread only
// (no allocation, no locks: fixed ring of atomic records + a fixed audio-thread-only armed list); snapshot()
// and reset() on any other thread. A record is valid for readers when its ticket is unchanged before and after
// the fields were read and its state is final.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace delta
{

class LatencyProbe
{
public:
    static constexpr std::uint32_t ringSize = 2048; // power of two
    static constexpr int maxArmed = 128;
    static constexpr float onsetThreshold = 0.0031622777f; // -50 dBFS
    static constexpr std::int64_t onsetTimeoutNs = 1'000'000'000;

    enum State : std::uint32_t { open = 0, done = 1, masked = 2, timedOut = 3 };

    /** The thread-local receive time of the line being handled (0 when none was marked). */
    static void markReceive(std::int64_t ns) { receiveSlot() = ns; }
    static std::int64_t lastReceive() { return receiveSlot(); }

    /** Any thread. Opens a record and returns its ticket (never 0). */
    std::uint32_t begin(std::int64_t receiveNs) noexcept;
    /** Any thread. */
    void markEnqueue(std::uint32_t ticket, std::int64_t ns) noexcept;

    // ---- audio thread --------------------------------------------------------------------------
    /** A noteOn with this ticket was routed to `slot`; it sounds at `offsetInBlock` of the block that starts at
        `blockStartPos` / `blockStartNs`. */
    void arm(std::uint32_t ticket, int slot, std::int64_t blockStartPos, std::int64_t blockStartNs, int offsetInBlock,
             double sampleRate) noexcept;
    /** After the instrument in `slot` rendered `n` samples for the block that starts at `blockStartPos`. */
    void onInstrumentBlock(int slot, const float* l, const float* r, int n, std::int64_t blockStartPos,
                           std::int64_t blockStartNs, double sampleRate) noexcept;
    /** The slot was detached: forget its armed probes and its "audible" memory. */
    void forgetSlot(int slot) noexcept;

    // ---- readers ---------------------------------------------------------------------------------
    struct Sample
    {
        double receiveToEnqueueMs = 0, enqueueToRenderMs = 0, renderToOnsetMs = 0, totalMs = 0;
    };
    struct Snapshot
    {
        std::vector<Sample> samples;     // final records with a measured onset
        std::uint64_t notes = 0;         // notes recorded since the last reset (ring-limited)
        std::uint64_t masked = 0;        // not measurable: the instrument was already sounding
        std::uint64_t noOnset = 0;       // never exceeded -50 dBFS within 1 s
        std::uint64_t pending = 0;       // still waiting for an onset (or never rendered)
    };
    Snapshot snapshot() const;
    /** Forget everything recorded so far. */
    void reset() noexcept { resetTicket.store(head.load()); }

private:
    struct Record
    {
        std::atomic<std::uint32_t> ticket { 0 };
        std::atomic<std::uint32_t> state { open };
        std::atomic<std::int64_t> receiveNs { 0 }, enqueueNs { 0 }, renderNs { 0 }, onsetNs { 0 };
    };
    struct Armed
    {
        std::uint32_t ticket = 0;
        int slot = 0;
        std::int64_t firstBlockPos = 0;
        int firstOffset = 0;
        std::int64_t deadlineNs = 0;
    };

    static std::int64_t& receiveSlot()
    {
        static thread_local std::int64_t v = 0;
        return v;
    }
    Record* find(std::uint32_t ticket) noexcept
    {
        auto& r = ring[ticket & (ringSize - 1)];
        return r.ticket.load(std::memory_order_acquire) == ticket ? &r : nullptr;
    }
    void finish(std::uint32_t ticket, State s, std::int64_t onsetNs) noexcept;

    std::array<Record, ringSize> ring;
    std::atomic<std::uint32_t> head { 0 };
    std::atomic<std::uint32_t> resetTicket { 0 };

    // audio thread only
    std::array<Armed, maxArmed> armed {};
    int armedCount = 0;
    std::array<bool, 1024> audible {}; // = EngineConfig::maxInstruments // per slot: the previous block exceeded the threshold
};

} // namespace delta
