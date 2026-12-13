#include "Capture.h"
#include <algorithm>
#include <chrono>

namespace delta
{

CaptureSession::Ring::Ring(Source s, int capacity)
    : spec(std::move(s)), fifo(capacity)
{
    data[0].reset(new float[static_cast<size_t>(capacity)]());
    data[1].reset(new float[static_cast<size_t>(capacity)]());
}

CaptureSession::CaptureSession(std::vector<Source> srcs, double sampleRate, std::int64_t requestedAt, int ringFrames,
                               int maxBlock)
    : sr(sampleRate), requested(requestedAt)
{
    for (auto& s : srcs)
        if (s.sum && maxBlock > 0)
        {
            sumFrames = maxBlock;
            sumScratch[0].reset(new float[static_cast<size_t>(maxBlock)]());
            sumScratch[1].reset(new float[static_cast<size_t>(maxBlock)]());
            break;
        }
    const int capacity = ringFrames > 0 ? ringFrames : std::max(1, static_cast<int>(4.0 * sampleRate));
    for (auto& s : srcs)
        sources.push_back(std::make_unique<Ring>(std::move(s), capacity));
}

CaptureSession::~CaptureSession()
{
    stop();
}

void CaptureSession::setError(const juce::String& e)
{
    const juce::ScopedLock lock(errorLock);
    if (errorText.isEmpty())
        errorText = e;
}

juce::String CaptureSession::error() const
{
    const juce::ScopedLock lock(errorLock);
    return errorText;
}

juce::String CaptureSession::open()
{
    juce::WavAudioFormat wav;
    juce::String failure;
    std::vector<juce::File> created;

    for (auto& r : sources)
    {
        auto stream = std::make_unique<juce::FileOutputStream>(r->spec.file);
        if (stream->failedToOpen())
        {
            failure = "cannot create '" + r->spec.file.getFullPathName() + "': " + stream->getStatus().getErrorMessage();
            break;
        }
        created.push_back(r->spec.file);
        std::unique_ptr<juce::OutputStream> out(stream.release());
        r->writer = wav.createWriterFor(out, juce::AudioFormatWriterOptions {}
                                                 .withSampleRate(sr)
                                                 .withNumChannels(2)
                                                 .withBitsPerSample(32)
                                                 .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        if (r->writer == nullptr)
        {
            failure = "cannot write WAV to '" + r->spec.file.getFullPathName() + "'";
            break;
        }
    }

    if (failure.isNotEmpty())
    {
        for (auto& r : sources)
            r->writer.reset();
        for (auto& f : created)
            f.deleteFile(); // just created by us, empty
    }
    return failure;
}

void CaptureSession::startWriter()
{
    thread = std::thread([this] { threadMain(); });
}

void CaptureSession::writeFrames(Ring& r, const float* const* ch, int n)
{
    if (n <= 0)
        return;
    if (r.writer == nullptr || !r.writer->writeFromFloatArrays(ch, 2, n))
        setError("write failed for '" + r.spec.file.getFullPathName() + "'");
    r.written.fetch_add(n);
}

void CaptureSession::drain(Ring& r)
{
    const int ready = r.fifo.getNumReady();
    if (ready <= 0)
        return;
    int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
    r.fifo.prepareToRead(ready, s1, n1, s2, n2);
    const float* a[2] = { r.data[0].get() + s1, r.data[1].get() + s1 };
    writeFrames(r, a, n1);
    if (n2 > 0)
    {
        const float* b[2] = { r.data[0].get() + s2, r.data[1].get() + s2 };
        writeFrames(r, b, n2);
    }
    r.fifo.finishedRead(n1 + n2);
}

void CaptureSession::threadMain()
{
    using clock = std::chrono::steady_clock;
    auto lastFlush = clock::now();
    while (!stopFlag.load())
    {
        if (!paused.load())
        {
            for (auto& r : sources)
                drain(*r);
            if (clock::now() - lastFlush >= std::chrono::seconds(1))
            {
                for (auto& r : sources)
                    if (r->writer != nullptr)
                        r->writer->flush();
                lastFlush = clock::now();
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

void CaptureSession::stop()
{
    if (stopped)
        return;
    stopped = true;
    stopFlag.store(true);
    if (thread.joinable())
        thread.join();

    static const float zeros[4096] = {};
    for (auto& r : sources)
    {
        drain(*r);
        // Gap still owed (writer fell behind at the very end): pay it so the file length matches the capture.
        auto gap = r->pendingGap.exchange(0);
        while (gap > 0)
        {
            const int n = static_cast<int>(std::min<std::int64_t>(gap, 4096));
            const float* z[2] = { zeros, zeros };
            writeFrames(*r, z, n);
            gap -= n;
        }
        if (r->writer != nullptr)
            r->writer->flush();
        r->writer.reset(); // final header
    }
}

void CaptureSession::removeIfEmpty()
{
    for (auto& r : sources)
        if (r->written.load() == 0)
            r->spec.file.deleteFile();
}

std::int64_t CaptureSession::droppedFrames() const
{
    std::int64_t d = 0;
    for (auto& r : sources)
        d += r->dropped.load();
    return d;
}

std::vector<CaptureSession::FileInfo> CaptureSession::files() const
{
    std::vector<FileInfo> out;
    for (auto& r : sources)
        out.push_back({ r->spec.name, r->spec.file, r->written.load() });
    return out;
}

// ---------------------------------------------------------------------------------
// Audio thread
// ---------------------------------------------------------------------------------
int CaptureSession::begin(std::int64_t blockStart, int n) noexcept
{
    std::int64_t f = first.load(std::memory_order_relaxed); // the audio thread is the only writer
    if (f < 0)
    {
        const std::int64_t start = requested < 0 ? blockStart : std::max(requested, blockStart);
        if (start >= blockStart + n)
            return n; // not due yet
        first.store(start, std::memory_order_release);
        f = start;
    }
    return static_cast<int>(std::max<std::int64_t>(0, f - blockStart));
}

void CaptureSession::write(Ring& r, const float* l, const float* rr, int count) noexcept
{
    int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
    r.fifo.prepareToWrite(count, s1, n1, s2, n2);
    const int starts[2] = { s1, s2 };
    const int sizes[2] = { n1, n2 };
    int done = 0;
    for (int k = 0; k < 2; ++k)
    {
        const auto len = static_cast<size_t>(sizes[k]);
        if (len == 0)
            continue;
        float* d0 = r.data[0].get() + starts[k];
        float* d1 = r.data[1].get() + starts[k];
        if (l != nullptr)
        {
            std::copy(l + done, l + done + len, d0);
            std::copy(rr + done, rr + done + len, d1);
        }
        else
        {
            std::fill(d0, d0 + len, 0.0f);
            std::fill(d1, d1 + len, 0.0f);
        }
        done += sizes[k];
    }
    r.fifo.finishedWrite(n1 + n2);
}

void CaptureSession::push(size_t source, const float* l, const float* r, int count) noexcept
{
    auto& s = *sources[source];

    // First pay what is owed (silence), as much as fits; then the new data only if it all fits.
    auto gap = s.pendingGap.load(std::memory_order_relaxed);
    if (gap > 0)
    {
        const int pay = static_cast<int>(std::min<std::int64_t>(gap, s.fifo.getFreeSpace()));
        if (pay > 0)
        {
            write(s, nullptr, nullptr, pay);
            gap -= pay;
            s.pendingGap.store(gap, std::memory_order_relaxed);
        }
    }
    if (gap == 0 && count <= s.fifo.getFreeSpace())
    {
        write(s, l, r, count);
        return;
    }
    s.pendingGap.store(gap + count, std::memory_order_relaxed);
    s.dropped.fetch_add(count, std::memory_order_relaxed);
}

} // namespace delta
