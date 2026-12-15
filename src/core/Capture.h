// Output capture to WAV: the audio thread pushes planar float frames into preallocated SPSC rings, a writer
// thread drains them to disk. File frame k of every file is engine position firstFrame() + k.
//
// Threading
//   audio thread  : begin() / push() / end(). No allocation, locks, waits or I/O.
//   caller thread : construction, open(), startWriter(), stop() and the accessors.
//   writer thread : the only code that touches the files (after open()).
#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

namespace delta
{

class CaptureSession
{
public:
    struct Source
    {
        juce::String name;       // "master" or the token
        bool master = false;
        int slot = -1;           // instrument slot + generation when !master and !sum
        std::uint32_t gen = 0;
        bool sum = false;        // the sum of the dry outputs of several instruments (`sumSlots` + `sumGens`), one file
        std::vector<int> sumSlots;
        std::vector<std::uint32_t> sumGens;
        int pair = 0;            // instrument output pair: 0 = main (channels 0/1), k = channels 2k/2k+1 (aux outputs)
        juce::File file;
    };

    struct FileInfo
    {
        juce::String source;
        juce::File file;
        std::int64_t frames = 0; // frames written to the file so far
    };

    /** `requestedAt` < 0: start at the first chunk rendered. `ringFrames` 0: 4 s of audio (min 1 s). */
    CaptureSession(std::vector<Source> sources, double sampleRate, std::int64_t requestedAt, int ringFrames = 0,
                   int maxBlock = 0);
    ~CaptureSession();

    // ---- caller thread ----------------------------------------------------------------
    /** Creates the files (32-bit float stereo WAV). Returns an error message, or empty on success; on failure the
        files created by this call are removed again (they are empty and ours). */
    juce::String open();
    void startWriter();
    /** Call only after the session was unpublished from the engine and a block boundary has passed. Drains
        everything left, writes any unpaid gap as silence, finalises and closes the files. Idempotent. */
    void stop();
    /** Removes the files if (and only if) nothing was written to them. Call after stop(). */
    void removeIfEmpty();

    std::int64_t requestedAt() const { return requested; }
    std::int64_t firstFrame() const { return first.load(std::memory_order_acquire); }
    /** Exclusive end of what was captured so far; -1 before the first chunk. */
    std::int64_t endFrame() const { return last.load(std::memory_order_acquire); }
    std::int64_t droppedFrames() const;
    std::vector<FileInfo> files() const;
    juce::String error() const;
    double sampleRate() const { return sr; }

    /** Test hook: while paused the writer thread does not drain (stop() still does). */
    void setWriterPaused(bool p) { paused.store(p); }

    // ---- audio thread -----------------------------------------------------------------
    /** Returns the offset inside the chunk where capturing starts (== n: nothing to capture in this chunk). */
    int begin(std::int64_t blockStart, int n) noexcept;
    /** `l`/`r` null = silence. Never blocks: on overflow the frames become a (later paid) gap of silence. */
    void push(size_t source, const float* l, const float* r, int count) noexcept;
    void end(std::int64_t blockEnd) noexcept { last.store(blockEnd, std::memory_order_release); }
    size_t numSources() const { return sources.size(); }
    /** Scratch for summing instruments (`maxBlock` frames per channel, allocated at construction when a source is a sum). */
    float* scratch(int channel) noexcept { return sumScratch[channel].get(); }
    int scratchFrames() const noexcept { return sumFrames; }
    const Source& source(size_t i) const { return sources[i]->spec; }

private:
    struct Ring
    {
        Ring(Source s, int capacity);
        Source spec;
        juce::AbstractFifo fifo;
        std::unique_ptr<float[]> data[2];
        std::unique_ptr<juce::AudioFormatWriter> writer; // writer thread only (after startWriter)
        std::atomic<std::int64_t> written { 0 };         // frames in the file
        std::atomic<std::int64_t> dropped { 0 };
        std::atomic<std::int64_t> pendingGap { 0 };      // frames of silence owed to the stream
    };

    static void write(Ring& r, const float* l, const float* r2, int count) noexcept;
    void drain(Ring& r);
    void writeFrames(Ring& r, const float* const* ch, int n);
    void threadMain();
    void setError(const juce::String& e);

    std::vector<std::unique_ptr<Ring>> sources;
    std::unique_ptr<float[]> sumScratch[2];
    int sumFrames = 0;
    double sr;
    std::int64_t requested;
    std::atomic<std::int64_t> first { -1 }, last { -1 };

    std::thread thread;
    std::atomic<bool> stopFlag { false };
    std::atomic<bool> paused { false };
    bool stopped = false;
    mutable juce::CriticalSection errorLock;
    juce::String errorText;
};

} // namespace delta
