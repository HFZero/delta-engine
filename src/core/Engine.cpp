#include "Engine.h"
#include "Capture.h"
#include "Params.h"
#include <cmath>
#include <algorithm>
#include <bit>
#include <chrono>
#include <thread>

namespace delta
{

// ---------------------------------------------------------------------------------
// Instrument
// ---------------------------------------------------------------------------------
Instrument::Instrument(std::unique_ptr<juce::AudioProcessor> p, double sampleRate, int maxBlock, bool auxOutputs)
    : proc(std::move(p))
{
    // Prefer: no inputs, stereo main output. Failure just keeps the plugin's default layout.
    auto layout = proc->getBusesLayout();
    for (auto& in : layout.inputBuses)
        in = juce::AudioChannelSet::disabled();
    if (!layout.outputBuses.isEmpty())
        layout.outputBuses.getReference(0) = juce::AudioChannelSet::stereo();
    bool applied = false;
    if (auxOutputs && layout.outputBuses.size() > 1)
    {
        // Aux outputs on: every further output bus enabled as stereo (rendered into scratch channels 2..; not mixed).
        auto withAux = layout;
        for (int b = 1; b < withAux.outputBuses.size(); ++b)
            withAux.outputBuses.getReference(b) = juce::AudioChannelSet::stereo();
        applied = proc->setBusesLayout(withAux);
    }
    if (!applied)
        proc->setBusesLayout(layout);

    proc->setRateAndBufferSizeDetails(sampleRate, maxBlock);
    proc->setNonRealtime(false);
    proc->prepareToPlay(sampleRate, maxBlock);

    mainOuts = std::max(1, proc->getMainBusNumOutputChannels());
    const int channels = std::max({ 2, proc->getTotalNumInputChannels(), proc->getTotalNumOutputChannels() });
    scratch.setSize(channels, maxBlock, false, true, false);
    midi.ensureSize(EngineConfig::midiReserveBytes);
    segmentMidi.ensureSize(EngineConfig::midiReserveBytes);
    paramEvents.reset(new ParamEvent[EngineConfig::maxEventsPerBlockPerInstrument]);
    paramOwner = ParamTable::build(*proc, 1);
    paramPtr.store(paramOwner.get());
}

Instrument::~Instrument()
{
    if (proc != nullptr)
        proc->releaseResources();
}

std::unique_ptr<juce::AudioProcessor> Instrument::takeProcessor()
{
    proc->releaseResources();
    return std::move(proc);
}

namespace
{
/** True when every sample is finite and within +-1e6. Branch-free accumulation (vectorises); no allocation. */
bool blockIsSane(const float* x, int n) noexcept
{
    int bad = 0;
    for (int i = 0; i < n; ++i)
        bad += !(std::fabs(x[i]) <= 1.0e6f);
    return bad == 0;
}
} // namespace

void Instrument::renderBlock(int numSamples, std::atomic<std::uint64_t>& staleParams) noexcept
{
    renderBlockRaw(numSamples, staleParams);
    // A plugin that returns NaN / inf must not reach the mix (or the reverb's feedback): silence its block and count it.
    bool sane = true;
    for (int c = 0; c < scratch.getNumChannels() && sane; ++c)
        sane = blockIsSane(scratch.getReadPointer(c), numSamples);
    if (!sane)
    {
        scratch.clear(0, numSamples);
        nonFiniteBlocks.fetch_add(1, std::memory_order_relaxed);
    }
    // Output trim: ramp from the last block's gain to the target across this block; nothing at unity.
    const float target = trimTarget.load(std::memory_order_relaxed);
    if (trimNow != 1.0f || target != 1.0f)
    {
        const float step = (target - trimNow) / static_cast<float>(numSamples);
        for (int c = 0; c < scratch.getNumChannels(); ++c)
        {
            float* x = scratch.getWritePointer(c);
            float g = trimNow;
            for (int i = 0; i < numSamples; ++i) { g += step; x[i] *= g; }
        }
        trimNow = target;
    }
    applyGain(numSamples);
    // Stereo width of the selected output: side x width (mid/side); a mono output has no side.
    const float w = widthValue.load(std::memory_order_relaxed);
    if (w != 1.0f)
    {
        const int c0 = selectedChannel();
        if (c0 + 1 < scratch.getNumChannels() && (c0 > 0 || mainOuts > 1))
        {
            float* a = scratch.getWritePointer(c0);
            float* b = scratch.getWritePointer(c0 + 1);
            for (int i = 0; i < numSamples; ++i)
            {
                const float m = 0.5f * (a[i] + b[i]);
                const float s = 0.5f * (a[i] - b[i]) * w;
                a[i] = m + s;
                b[i] = m - s;
            }
        }
    }
}

void Instrument::applyGain(int numSamples) noexcept
{
    if (gainCount == 0 && gainLeft == 0 && gainNow == 1.0f)
        return;
    const int channels = scratch.getNumChannels();
    int cursor = 0, next = 0;
    while (cursor < numSamples)
    {
        while (next < gainCount && gainEvents[static_cast<size_t>(next)].offset <= cursor)
        {
            const auto& e = gainEvents[static_cast<size_t>(next++)];
            gainTo = e.target;
            if (e.ramp > 0)
            {
                gainLeft = e.ramp;
                gainStep = (e.target - gainNow) / static_cast<float>(e.ramp);
            }
            else
            {
                gainNow = e.target;
                gainLeft = 0;
            }
        }
        const int stop = next < gainCount ? std::min(gainEvents[static_cast<size_t>(next)].offset, numSamples) : numSamples;
        const int len = stop - cursor;
        const int ramped = std::min(len, gainLeft);
        const float held = ramped > 0 && gainLeft == ramped ? gainTo : gainNow + gainStep * static_cast<float>(ramped);
        const float after = ramped > 0 ? held : gainNow;
        if (ramped > 0 || after != 1.0f)
            for (int c = 0; c < channels; ++c)
            {
                float* x = scratch.getWritePointer(c) + cursor;
                float g = gainNow;
                for (int i = 0; i < ramped; ++i) { g += gainStep; x[i] *= g; }
                if (after != 1.0f)
                    for (int i = ramped; i < len; ++i) x[i] *= after;
            }
        if (ramped > 0)
        {
            gainNow = held;
            gainLeft -= ramped;
        }
        cursor = stop;
    }
    gainCount = 0;
}

void Instrument::renderBlockRaw(int numSamples, std::atomic<std::uint64_t>& staleParams) noexcept
{
    // Non-owning view over the preallocated scratch; no allocation for <= 32 channels.
    if (paramCount == 0)
    {
        juce::AudioBuffer<float> view(scratch.getArrayOfWritePointers(), scratch.getNumChannels(), numSamples);
        view.clear();
        proc->processBlock(view, midi);
        return;
    }

    // Parameter events: split the chunk at their exact sample offsets (at most maxSubBlocks sub-blocks).
    // Parameters due at a boundary are set before the sub-block starts, i.e. before MIDI at the same sample.
    // Setting is done here, on the audio thread, so it is ordered with the notes.
    // One load per block: the snapshot cannot be freed while this callback runs (see Engine::publishParamTable).
    const ParamTable* const table = paramPtr.load();
    const auto numParams = table != nullptr ? table->params.size() : size_t(0);
    int cursor = 0, next = 0, blocks = 0;
    while (cursor < numSamples)
    {
        while (next < paramCount
               && (paramEvents[next].offset <= cursor || blocks >= EngineConfig::maxSubBlocks - 1))
        {
            const auto& pe = paramEvents[next++];
            if (table != nullptr && pe.gen == table->generation && pe.index < numParams)
                table->params[pe.index]->setValue(std::clamp(pe.value, 0.0f, 1.0f));
            else
                staleParams.fetch_add(1, std::memory_order_relaxed);
        }
        const int end = next < paramCount ? std::min(paramEvents[next].offset, numSamples) : numSamples;

        segmentMidi.clear();
        for (const auto meta : midi)
            if (meta.samplePosition >= cursor && meta.samplePosition < end)
                segmentMidi.addEvent(meta.data, meta.numBytes, meta.samplePosition - cursor);

        juce::AudioBuffer<float> view(scratch.getArrayOfWritePointers(), scratch.getNumChannels(), cursor, end - cursor);
        view.clear();
        proc->processBlock(view, segmentMidi);
        cursor = end;
        ++blocks;
    }
}

// ---------------------------------------------------------------------------------
// Instrument: sleep bookkeeping (audio thread only, no allocation)
// ---------------------------------------------------------------------------------
void Instrument::trackNote(EventType type, std::uint8_t channel, std::uint8_t note, std::uint16_t velocity) noexcept
{
    const unsigned bit = (static_cast<unsigned>(channel & 15u) << 7) | (note & 127u);
    auto& word = held[bit >> 6];
    const std::uint64_t mask = std::uint64_t(1) << (bit & 63u);
    const bool on = type == EventType::noteOn && velocity > 0;
    if (on && (word & mask) == 0)
    {
        word |= mask;
        ++heldCount;
    }
    else if (!on && (word & mask) != 0)
    {
        word &= ~mask;
        --heldCount;
    }
}

void Instrument::trackControllerDelivered(std::uint8_t channel, std::uint8_t controller) noexcept
{
    if (controller != 120 && controller != 123)
        return; // only "all sound off" / "all notes off" end held notes
    const auto ch = static_cast<size_t>(channel & 15u);
    for (size_t w = ch * 2; w < ch * 2 + 2; ++w)
    {
        heldCount -= std::popcount(held[w]);
        held[w] = 0;
    }
}

void Instrument::defer(const ScheduledEvent& ev) noexcept
{
    const unsigned ch = ev.channel & 15u;
    if (ev.type == EventType::pitchBend)
    {
        bendValue[ch] = ev.data2;
        bendDirty = static_cast<std::uint16_t>(bendDirty | (1u << ch));
    }
    else
    {
        const unsigned bit = (ch << 7) | (ev.data1 & 127u);
        ccValue[ch * 120 + ev.data1] = static_cast<std::uint8_t>(ev.data2 & 127u);
        ccDirty[bit >> 6] |= std::uint64_t(1) << (bit & 63u);
    }
    anyDeferred = true;
}

void Instrument::wake() noexcept
{
    asleep = false;
    quietSamples = 0;
    if (!anyDeferred)
        return;
    // Controllers first (channel, then controller number), then pitch bends; all at offset 0. Nothing else was routed to
    // this instrument in the current chunk while it slept, so they precede every event that follows.
    for (unsigned ch = 0; ch < 16; ++ch)
        for (unsigned w = ch * 2; w < ch * 2 + 2; ++w)
        {
            auto bits = ccDirty[w];
            while (bits != 0)
            {
                const unsigned b = static_cast<unsigned>(std::countr_zero(bits));
                bits &= bits - 1;
                const unsigned controller = ((w & 1u) << 6) | b;
                const juce::uint8 bytes[3] = { static_cast<juce::uint8>(0xB0 | ch), static_cast<juce::uint8>(controller),
                                               ccValue[ch * 120 + controller] };
                midi.addEvent(bytes, 3, 0);
            }
            ccDirty[w] = 0;
        }
    for (unsigned ch = 0; ch < 16; ++ch)
        if ((bendDirty & (1u << ch)) != 0)
        {
            const juce::uint8 bytes[3] = { static_cast<juce::uint8>(0xE0 | ch), static_cast<juce::uint8>(bendValue[ch] & 0x7f),
                                           static_cast<juce::uint8>((bendValue[ch] >> 7) & 0x7f) };
            midi.addEvent(bytes, 3, 0);
        }
    bendDirty = 0;
    anyDeferred = false;
}

bool Instrument::updateSleep(int numSamples, float threshold, std::int64_t holdSamples) noexcept
{
    if (midiCount > 0 || heldCount > 0)
    {
        quietSamples = 0;
        return false;
    }
    float peak = 0.0f;
    // The main output and the selected one (an auxiliary pair, e.g. Liikkuva Tree) both count: a tail that is audible on the
    // selected output must not let the instrument fall asleep.
    const int sel = selectedChannel();
    auto scan = [&](int c) {
        const auto r = juce::FloatVectorOperations::findMinAndMax(scratch.getReadPointer(c), numSamples);
        peak = std::max({ peak, -r.getStart(), r.getEnd() });
    };
    for (int c = 0; c < std::min(mainOuts, scratch.getNumChannels()); ++c)
        scan(c);
    if (sel > 0)
        for (int c = sel; c < std::min(sel + 2, scratch.getNumChannels()); ++c)
            scan(c);
    if (peak > threshold)
    {
        quietSamples = 0;
        return false;
    }
    quietSamples += numSamples;
    if (quietSamples < holdSamples)
        return false;
    asleep = true;
    scratch.clear(); // from now on the instrument's output is exact silence
    return true;
}

// ---------------------------------------------------------------------------------
// Engine
// ---------------------------------------------------------------------------------
namespace
{
// Min-heap ordering: earliest `at` first, arrival order (seq) breaks ties.
struct PendingGreater
{
    template <class T>
    bool operator()(const T& a, const T& b) const noexcept
    {
        return a.at > b.at || (a.at == b.at && a.seq > b.seq);
    }
};
} // namespace

Engine::Engine()
    : fifoBuffer(new ScheduledEvent[EngineConfig::fifoCapacity]),
      acousticsOut(new float[2 * acousticsPiece]()),
      playedBuffer(new PlayedRecord[EngineConfig::playedFifoCapacity]),
      heap(new Pending[EngineConfig::pendingCapacity])
{
    for (auto& a : acousticsId)
        a.store(-1);
    for (auto& a : mixLeader)
        a.store(-1);
    for (auto& l : live)
        l.store(nullptr);
    for (auto& g : gens)
        g.store(0);
}

std::int64_t Engine::hostNowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Engine::prepare(double sampleRate, int maxBlockSize)
{
    sr.store(sampleRate);
    maxBlock.store(std::max(16, maxBlockSize));
    masterBus.prepare(sampleRate);
    groupBufBlock = static_cast<size_t>(maxBlock.load());
    groupBuf.reset(new float[static_cast<size_t>(EngineConfig::maxInstruments) * 2 * groupBufBlock]); // not zeroed: pages are committed only for slots that lead a mix group (written before read)
}

void Engine::publishAnchor(std::int64_t blockStart, std::int64_t hostNs) noexcept
{
    const auto v = anchorVer.load(std::memory_order_relaxed);
    anchorVer.store(v + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    anchorHostNs.store(hostNs, std::memory_order_relaxed);
    anchorPos.store(blockStart, std::memory_order_relaxed);
    anchorVer.store(v + 2, std::memory_order_release);
}

Engine::Anchor Engine::anchor() const
{
    Anchor a;
    a.sampleRate = sr.load();
    if (!running.load())
    {
        a.hostNs = hostNowNs();
        a.position = position();
        a.speed = 0.0;
        return a;
    }

    std::uint32_t v1 = 0, v2 = 0;
    std::int64_t h = 0, p = 0;
    do
    {
        v1 = anchorVer.load(std::memory_order_acquire);
        h = anchorHostNs.load(std::memory_order_relaxed);
        p = anchorPos.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        v2 = anchorVer.load(std::memory_order_relaxed);
    } while ((v1 & 1u) != 0 || v1 != v2);

    a.hostNs = h;
    a.position = p;
    a.speed = 1.0;
    return a;
}

int Engine::pushEvents(const ScheduledEvent* events, int count)
{
    std::lock_guard<std::mutex> lock(producerMutex); // producers only; audio thread never takes it
    int accepted = 0;
    for (; accepted < count; ++accepted)
    {
        int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
        fifo.prepareToWrite(1, s1, n1, s2, n2);
        if (n1 + n2 < 1)
        {
            fifoOverflow.fetch_add(static_cast<std::uint64_t>(count - accepted));
            break;
        }
        {
            const auto& e = events[accepted];
            if (e.type == EventType::cc && !e.timbre && e.slot < EngineConfig::maxInstruments && e.data1 < 128)
            {
                const auto word = ccDropMask[static_cast<size_t>(e.slot) * 2 + (e.data1 >> 6)].load(std::memory_order_relaxed);
                if ((word >> (e.data1 & 63)) & 1u)
                {
                    ccDropped.fetch_add(1, std::memory_order_relaxed);
                    continue; // accepted and silently dropped: not the owner of this controller
                }
            }
        }
        fifoBuffer[static_cast<size_t>(s1)] = events[accepted];
        if (events[accepted].probeTicket != 0)
            latencyProbe.markEnqueue(events[accepted].probeTicket, hostNowNs());
        fifo.finishedWrite(1);
    }
    return accepted;
}

void Engine::pushPending(const ScheduledEvent& ev) noexcept
{
    if (heapCount >= EngineConfig::pendingCapacity)
    {
        pendingOverflow.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    heap[static_cast<size_t>(heapCount)] = Pending { ev.at, nextSeq++, ev };
    ++heapCount;
    std::push_heap(heap.get(), heap.get() + heapCount, PendingGreater());
}

void Engine::drainFifo() noexcept
{
    const int ready = fifo.getNumReady();
    if (ready == 0)
        return;
    int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
    fifo.prepareToRead(ready, s1, n1, s2, n2);
    for (int i = 0; i < n1; ++i)
        pushPending(fifoBuffer[static_cast<size_t>(s1 + i)]);
    for (int i = 0; i < n2; ++i)
        pushPending(fifoBuffer[static_cast<size_t>(s2 + i)]);
    fifo.finishedRead(n1 + n2);
}

int Engine::popPlayed(PlayedRecord* out, int max) noexcept
{
    const int n = std::min(max, playedFifo.getNumReady());
    if (n <= 0)
        return 0;
    int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
    playedFifo.prepareToRead(n, s1, n1, s2, n2);
    for (int i = 0; i < n1; ++i)
        out[i] = playedBuffer[static_cast<size_t>(s1 + i)];
    for (int i = 0; i < n2; ++i)
        out[n1 + i] = playedBuffer[static_cast<size_t>(s2 + i)];
    playedFifo.finishedRead(n1 + n2);
    return n1 + n2;
}

std::uint16_t Engine::internTechnique(const juce::String& id, const juce::String& path)
{
    if (id.isEmpty())
        return 0;
    auto key = std::make_pair(id.toStdString(), path.toStdString());
    std::lock_guard<std::mutex> lock(techMutex);
    if (const auto it = techIndex.find(key); it != techIndex.end())
        return it->second;
    if (techTable.size() >= 65535)
        return 0;
    techTable.push_back(key);
    const auto tag = static_cast<std::uint16_t>(techTable.size());
    techIndex.emplace(std::move(key), tag);
    return tag;
}

bool Engine::techniqueInfo(std::uint16_t tag, std::string& id, std::string& path) const
{
    std::lock_guard<std::mutex> lock(techMutex);
    if (tag == 0 || tag > techTable.size())
        return false;
    id = techTable[tag - 1].first;
    path = techTable[tag - 1].second;
    return true;
}

void Engine::recordPlayed(const ScheduledEvent& ev, std::int64_t at) noexcept
{
    if (!playedCapture.load(std::memory_order_relaxed))
        return;
    int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
    playedFifo.prepareToWrite(1, s1, n1, s2, n2);
    if (n1 + n2 < 1)
        playedDropped.fetch_add(1, std::memory_order_relaxed);
    else
    {
        playedBuffer[static_cast<size_t>(s1)] = { at, ev.gen, ev.slot, ev.type, ev.channel, ev.data1, ev.data2, ev.tech, ev.flags };
        playedFifo.finishedWrite(1);
    }
}

void Engine::process(float* const* out, int numChannels, int numSamples) noexcept
{
    juce::ScopedNoDenormals noDenormals;
    const auto t0 = std::chrono::steady_clock::now();

    callbackSeq.fetch_add(1); // odd: inside callback

    for (int ch = 0; ch < numChannels; ++ch)
        std::fill(out[ch], out[ch] + numSamples, 0.0f);

    const int maxChunk = maxBlock.load(std::memory_order_relaxed);
    for (int done = 0; done < numSamples;)
    {
        const int n = std::min(maxChunk, numSamples - done);
        renderChunk(out, numChannels, done, n);
        done += n;
    }

    callbackSeq.fetch_add(1); // even: outside

    if (numSamples > 0)
    {
        const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const double budget = numSamples / sr.load(std::memory_order_relaxed);
        const float ratio = static_cast<float>(elapsed / budget);
        if (elapsed > budget)
            callbackOverruns.fetch_add(1, std::memory_order_relaxed);
        cpu.store(0.9f * cpu.load(std::memory_order_relaxed) + 0.1f * ratio, std::memory_order_relaxed);
    }
}

void Engine::renderChunk(float* const* out, int numChannels, int offset, int n) noexcept
{
    const std::int64_t blockStart = pos.load(std::memory_order_relaxed);
    const std::int64_t blockEnd = blockStart + n;
    const std::int64_t blockStartNs = hostNowNs();
    publishAnchor(blockStart, blockStartNs);

    drainFifo();

    const bool sleepOn = sleepEnabled.load(std::memory_order_relaxed);
    const int hw = slotHigh.load(); // slots at or above this hold nothing
    std::array<Instrument*, EngineConfig::maxInstruments> inst {};
    for (int i = 0; i < hw; ++i)
    {
        inst[static_cast<size_t>(i)] = live[static_cast<size_t>(i)].load(); // seq_cst, see detach()
        const auto gen = gens[static_cast<size_t>(i)].load(std::memory_order_relaxed);
        if (inst[static_cast<size_t>(i)] == nullptr || gen != probeGen[static_cast<size_t>(i)])
        {
            latencyProbe.forgetSlot(i); // detached or replaced: drop its onset tracking
            probeGen[static_cast<size_t>(i)] = gen;
        }
        if (auto* p = inst[static_cast<size_t>(i)])
        {
            p->midi.clear();
            p->midiCount = 0;
            p->paramCount = 0;
            p->gainCount = 0;
            if (p->asleep && !sleepOn)
            {
                p->wake(); // sleep switched off: replay what was deferred and render from this chunk on
                wakes.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }

    // Route every event due before the end of this block to its instrument's MidiBuffer.
    while (heapCount > 0 && heap[0].at < blockEnd)
    {
        const ScheduledEvent ev = heap[0].ev;
        Instrument* target = inst[ev.slot];

        if (target == nullptr || gens[ev.slot].load(std::memory_order_relaxed) != ev.gen)
        {
            std::pop_heap(heap.get(), heap.get() + heapCount, PendingGreater());
            --heapCount;
            staleEvents.fetch_add(1, std::memory_order_relaxed);
            continue;
        }

        if (target->midiCount >= EngineConfig::maxEventsPerBlockPerInstrument)
            break; // bounded MidiBuffer: leave the rest for the next block (they will be late)

        std::pop_heap(heap.get(), heap.get() + heapCount, PendingGreater());
        --heapCount;

        int sampleOffset = static_cast<int>(ev.at - blockStart);
        if (sampleOffset < 0)
        {
            sampleOffset = 0; // late: play at the start of this block
            lateEvents.fetch_add(1, std::memory_order_relaxed);
        }

        const int offsetInBlock = std::min(sampleOffset, n - 1);
        if (ev.type == EventType::gain)
        {
            // Not MIDI, never wakes: an asleep instrument is silent, its gain just jumps to the target.
            if (target->asleep)
                target->jumpGain(ev.value);
            else if (target->gainCount < Instrument::maxGainEvents)
                target->gainEvents[static_cast<size_t>(target->gainCount++)] = { offsetInBlock, ev.value, static_cast<int>(ev.param) };
            else
                target->gainEvents[Instrument::maxGainEvents - 1] = { offsetInBlock, ev.value, static_cast<int>(ev.param) };
            continue;
        }
        if (target->asleep)
        {
            // In a mix group (a performer's part), controllers (not the channel-mode ones, 120..127) and pitch bend do
            // not wake a sleeping instrument: the latest value per channel and controller is kept and replayed ahead of
            // the event that wakes it. Any other instrument (standalone, or a group leader) is woken by every event,
            // because some plugins smooth controllers (Sample Modeling ramps CC11) and must see them in real time.
            // Everything else (notes, channel-mode messages, parameter changes) wakes it in this very chunk.
            if (((ev.type == EventType::cc && ev.data1 < 120) || ev.type == EventType::pitchBend)
                && mixLeader[ev.slot].load(std::memory_order_relaxed) >= 0)
            {
                target->defer(ev);
                recordPlayed(ev, blockStart + offsetInBlock);
                continue;
            }
            target->wake();
            wakes.fetch_add(1, std::memory_order_relaxed);
        }
        if (ev.type == EventType::param)
        {
            target->paramEvents[target->paramCount++] = { offsetInBlock, ev.param, ev.paramGen, ev.value };
            ++target->midiCount;
            continue; // not part of the "played" (MIDI) stream
        }

        juce::uint8 bytes[3];
        switch (ev.type)
        {
            case EventType::noteOn:  bytes[0] = static_cast<juce::uint8>(0x90 | ev.channel); bytes[1] = ev.data1; bytes[2] = static_cast<juce::uint8>(ev.data2); break;
            case EventType::noteOff: bytes[0] = static_cast<juce::uint8>(0x80 | ev.channel); bytes[1] = ev.data1; bytes[2] = static_cast<juce::uint8>(ev.data2); break;
            case EventType::cc:      bytes[0] = static_cast<juce::uint8>(0xB0 | ev.channel); bytes[1] = ev.data1; bytes[2] = static_cast<juce::uint8>(ev.data2); break;
            case EventType::pitchBend:
            default:                 bytes[0] = static_cast<juce::uint8>(0xE0 | ev.channel);
                                     bytes[1] = static_cast<juce::uint8>(ev.data2 & 0x7f);
                                     bytes[2] = static_cast<juce::uint8>((ev.data2 >> 7) & 0x7f); break;
        }
        if ((ev.type == EventType::noteOn && ev.data2 > 0 && ev.param > 0) || (ev.type == EventType::noteOff && ev.data2 > 0 && ev.param > 0))
        {
            // Built-in sampler markers: a 9-byte sysex (F0 7D 44|45 <28 bits, 4 x 7 bits> 00 F7) ahead of the note: 44 = start offset in frames (noteOn), 45 = stopping fade in microseconds (noteOff)
            // at the same sample (the sampler reads it from the raw bytes; the 4 bytes of the MidiBuffer record are inline-copied, no allocation).
            const juce::uint8 marker[9] = { 0xF0, 0x7D, static_cast<juce::uint8>(ev.type == EventType::noteOn ? 0x44 : 0x45), static_cast<juce::uint8>(ev.param & 0x7f), static_cast<juce::uint8>((ev.param >> 7) & 0x7f),
                                            static_cast<juce::uint8>((ev.param >> 14) & 0x7f), static_cast<juce::uint8>((ev.param >> 21) & 0x7f), 0x00, 0xF7 };
            target->midi.addEvent(marker, 9, offsetInBlock);
            ++target->midiCount;
        }
        target->midi.addEvent(bytes, 3, offsetInBlock);
        ++target->midiCount;
        if (ev.type == EventType::noteOn || ev.type == EventType::noteOff)
            target->trackNote(ev.type, ev.channel, ev.data1, ev.data2);
        else if (ev.type == EventType::cc)
            target->trackControllerDelivered(ev.channel, ev.data1);
        if (ev.probeTicket != 0 && ev.type == EventType::noteOn && ev.data2 > 0)
            latencyProbe.arm(ev.probeTicket, ev.slot, blockStart, blockStartNs, offsetInBlock, sr.load(std::memory_order_relaxed));

        recordPlayed(ev, blockStart + offsetInBlock);
    }

    // Render and sum to the stereo bus. Instruments routed to an acoustics source are not mixed dry: the sink
    // returns the whole mic mix (direct + early + late) for them.
    AcousticsSink* const sink = acousticsSink.load();
    const float* srcL[AcousticsSink::maxSources];
    const float* srcR[AcousticsSink::maxSources];
    int numSrc = 0;
    if (sink != nullptr)
        for (int i = 0; i < AcousticsSink::maxSources; ++i)
            srcL[i] = srcR[i] = nullptr;

    // Pass 1: render every instrument. Pass 2: sum mix-group followers into their leader. Pass 3: route.
    const float* slotL[EngineConfig::maxInstruments];
    const float* slotR[EngineConfig::maxInstruments]; // nullptr = mono
    bool consumed[EngineConfig::maxInstruments];
    bool grouped[EngineConfig::maxInstruments];
    int sleeping = 0;
    const float sleepThreshold = juce::Decibels::decibelsToGain(sleepThresholdDb.load(std::memory_order_relaxed), -1000.0f);
    const auto sleepHold = static_cast<std::int64_t>(sleepHoldMs.load(std::memory_order_relaxed) * 0.001
                                                     * sr.load(std::memory_order_relaxed));
    // Pass 1a (serial): list the instruments that render this chunk.
    int jobCount = 0;
    for (int slotIndex = 0; slotIndex < hw; ++slotIndex)
    {
        slotL[slotIndex] = slotR[slotIndex] = nullptr;
        consumed[slotIndex] = grouped[slotIndex] = false;
        renderState[static_cast<size_t>(slotIndex)] = 0;
        auto* p = inst[static_cast<size_t>(slotIndex)];
        if (p == nullptr)
            continue;
        if (p->asleep)
        {
            ++sleeping; // processBlock skipped; the scratch buffer holds silence
            p->renderCostNs.store(0.0f, std::memory_order_relaxed);
        }
        else
        {
            renderState[static_cast<size_t>(slotIndex)] = 1;
            renderJobs[static_cast<size_t>(jobCount++)] = slotIndex;
        }
    }

    // Pass 1b: render them (plugin + NaN guard + trim + sleep bookkeeping). A job touches only its own instrument and
    // atomic counters, so jobs may run on the render pool's threads; nothing downstream depends on which thread ran
    // what, so the output is bit-identical to the serial render.
    const bool timed = true; // the cost per instrument is also what `engine.cost` reports (prerender load curve)
    if (renderPool.threads() > 1 && jobCount > 1)
    {
        // Longest first (smoothed cost of earlier chunks): the stragglers at the end are the cheap ones.
        std::sort(renderJobs.begin(), renderJobs.begin() + jobCount, [&](int x, int y) {
            return inst[static_cast<size_t>(x)]->renderCost() > inst[static_cast<size_t>(y)]->renderCost();
        });
    }
    struct RenderContext
    {
        Engine* engine;
        Instrument* const* inst;
        const int* jobs;
        int n;
        bool sleepOn, timed;
        float sleepThreshold;
        std::int64_t sleepHold;
    } rc { this, inst.data(), renderJobs.data(), n, sleepOn, timed, sleepThreshold, sleepHold };
    renderPool.run(
        [](void* ctx, int job) noexcept {
            auto& c = *static_cast<RenderContext*>(ctx);
            const int slotIndex = c.jobs[job];
            Instrument* p = c.inst[slotIndex];
            const auto t0 = c.timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
            const auto badBefore = p->nonFiniteBlockCount();
            p->renderBlock(c.n, c.engine->staleParamEvents);
            if (p->nonFiniteBlockCount() != badBefore)
                c.engine->nonFiniteInstrBlocks.fetch_add(1, std::memory_order_relaxed);
            if (c.sleepOn && p->updateSleep(c.n, c.sleepThreshold, c.sleepHold))
            {
                c.engine->sleeps.fetch_add(1, std::memory_order_relaxed);
                c.engine->renderState[static_cast<size_t>(slotIndex)] = 2; // fell asleep in this block
            }
            if (c.timed)
            {
                const auto ns = static_cast<float>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                       std::chrono::steady_clock::now() - t0).count());
                p->renderCostNs.store(0.8f * p->renderCost() + 0.2f * ns, std::memory_order_relaxed);
            }
        },
        &rc, jobCount);

    // Pass 1c (serial, slot order): sleep count, latency probe, output pointers.
    for (int slotIndex = 0; slotIndex < hw; ++slotIndex)
    {
        auto* p = inst[static_cast<size_t>(slotIndex)];
        if (p == nullptr)
            continue;
        if (renderState[static_cast<size_t>(slotIndex)] == 2)
            ++sleeping; // counted from the block in which it fell asleep
        const auto& buf = p->output();
        const int sel = p->selectedChannel(); // 0 = main output; > 0 = an auxiliary pair (output.set)
        const bool stereoOut = sel > 0 || p->mainOutputChannels() > 1;
        const float* l = buf.getReadPointer(sel);
        const float* r = buf.getReadPointer(stereoOut ? sel + 1 : 0);
        latencyProbe.onInstrumentBlock(slotIndex, l, r, n, blockStart, blockStartNs, sr.load(std::memory_order_relaxed));
        slotL[slotIndex] = l;
        slotR[slotIndex] = stereoOut ? r : nullptr;
    }
    sleepingNow.store(sleeping, std::memory_order_relaxed);
    if (groupBuf != nullptr && static_cast<size_t>(n) <= groupBufBlock)
        for (int slotIndex = 0; slotIndex < hw; ++slotIndex)
        {
            if (slotL[slotIndex] == nullptr)
                continue;
            const int g = mixLeader[static_cast<size_t>(slotIndex)].load(std::memory_order_relaxed);
            if (g < 0 || g >= hw || g == slotIndex || slotL[g] == nullptr
                || mixLeader[static_cast<size_t>(g)].load(std::memory_order_relaxed) >= 0)
                continue; // no leader (or a chain): the instrument plays on its own
            float* gl = groupBuf.get() + static_cast<size_t>(g) * 2 * groupBufBlock;
            float* gr = gl + groupBufBlock;
            if (!grouped[g])
            {
                const float* lr = slotR[g] != nullptr ? slotR[g] : slotL[g];
                std::copy(slotL[g], slotL[g] + n, gl);
                std::copy(lr, lr + n, gr);
                slotL[g] = gl;
                slotR[g] = gr;
                grouped[g] = true;
            }
            const float* fl = slotL[slotIndex];
            const float* fr = slotR[slotIndex] != nullptr ? slotR[slotIndex] : fl;
            for (int i = 0; i < n; ++i) { gl[i] += fl[i]; gr[i] += fr[i]; }
            consumed[slotIndex] = true;
        }

    for (int slotIndex = 0; slotIndex < hw; ++slotIndex)
    {
        if (slotL[slotIndex] == nullptr || consumed[slotIndex])
            continue;
        const float* l = slotL[slotIndex];
        const float* r = slotR[slotIndex] != nullptr ? slotR[slotIndex] : l;

        if (sink != nullptr)
        {
            const int id = acousticsId[static_cast<size_t>(slotIndex)].load(std::memory_order_relaxed);
            if (id >= 0 && id < AcousticsSink::maxSources)
            {
                srcL[id] = l;
                srcR[id] = slotR[slotIndex];
                numSrc = std::max(numSrc, id + 1);
                continue;
            }
        }

        if (numChannels >= 2)
        {
            float* o0 = out[0] + offset;
            float* o1 = out[1] + offset;
            for (int i = 0; i < n; ++i) { o0[i] += l[i]; o1[i] += r[i]; }
        }
        else if (numChannels == 1)
        {
            float* o0 = out[0] + offset;
            for (int i = 0; i < n; ++i) o0[i] += 0.5f * (l[i] + r[i]);
        }
    }

    if (sink != nullptr)
    {
        const auto a0 = std::chrono::steady_clock::now();
        float* const accL = acousticsOut.get();
        float* const accR = acousticsOut.get() + acousticsPiece;
        for (int p0 = 0; p0 < n; p0 += acousticsPiece)
        {
            const int m = std::min(acousticsPiece, n - p0);
            const float* pl[AcousticsSink::maxSources];
            const float* pr[AcousticsSink::maxSources];
            for (int i = 0; i < numSrc; ++i)
            {
                pl[i] = srcL[i] != nullptr ? srcL[i] + p0 : nullptr;
                pr[i] = srcR[i] != nullptr ? srcR[i] + p0 : nullptr;
            }
            // Stage B: with several render threads the per-source work of the reverb is shared out; the shared late field and
            // the mix stay serial in finish(). One thread (or a library without the pass): the plain call, as before.
            const int threads = renderPool.threads();
            int jobs = threads > 1 ? sink->parallelBegin(pl, pr, numSrc, m, threads) : -1;
            if (jobs >= 0)
            {
                struct AcousticsContext { AcousticsSink* sink; int jobs; } ac { sink, jobs };
                renderPool.run(
                    [](void* ctx, int job) noexcept {
                        auto& c = *static_cast<AcousticsContext*>(ctx);
                        c.sink->parallelRender(job, c.jobs);
                    },
                    &ac, jobs);
                sink->parallelFinish(accL, accR);
                parallelAcousticsBlocks.fetch_add(1, std::memory_order_relaxed);
            }
            else
                sink->process(pl, pr, numSrc, accL, accR, m);
            if (!blockIsSane(accL, m) || !blockIsSane(accR, m))
            {
                // The reverb produced NaN / inf (the library also clears its own state): this piece is silent.
                std::fill(accL, accL + m, 0.0f);
                std::fill(accR, accR + m, 0.0f);
                nonFiniteAcousticsBlocks.fetch_add(1, std::memory_order_relaxed);
            }
            if (numChannels >= 2)
            {
                float* o0 = out[0] + offset + p0;
                float* o1 = out[1] + offset + p0;
                for (int i = 0; i < m; ++i) { o0[i] += accL[i]; o1[i] += accR[i]; }
            }
            else if (numChannels == 1)
            {
                float* o0 = out[0] + offset + p0;
                for (int i = 0; i < m; ++i) o0[i] += 0.5f * (accL[i] + accR[i]);
            }
        }
        const double used = std::chrono::duration<double>(std::chrono::steady_clock::now() - a0).count();
        const float ratio = static_cast<float>(used * sr.load(std::memory_order_relaxed) / n);
        acousticsCpu.store(0.9f * acousticsCpu.load(std::memory_order_relaxed) + 0.1f * ratio, std::memory_order_relaxed);
    }
    else if (acousticsCpu.load(std::memory_order_relaxed) != 0.0f)
        acousticsCpu.store(0.0f, std::memory_order_relaxed);

    masterBus.process(out, numChannels, offset, n);

    // Capture: loaded once per chunk (seq_cst, see unpublishCapture()). Master is taken after the master bus (exactly what
    // the device receives); instruments are their dry output.
    if (auto* cap = capture.load())
        feedCapture(*cap, inst.data(), out, numChannels, offset, blockStart, blockEnd, n);
    if (auto* cap = bgCapture.load())
        feedCapture(*cap, inst.data(), out, numChannels, offset, blockStart, blockEnd, n);

    pos.store(blockEnd, std::memory_order_release);
}

void Engine::feedCapture(CaptureSession& cap, Instrument* const* inst, float* const* out, int numChannels, int offset,
                         std::int64_t blockStart, std::int64_t blockEnd, int n) noexcept
{
    const int from = cap.begin(blockStart, n);
    if (from >= n)
        return;
    const int count = n - from;
    for (size_t k = 0; k < cap.numSources(); ++k)
    {
        const auto& src = cap.source(k);
        if (src.master)
        {
            const float* l = out[0] + offset + from;
            cap.push(k, l, numChannels >= 2 ? out[1] + offset + from : l, count);
            continue;
        }
        if (src.sum)
        {
            // Sum of the dry outputs of several instruments (a performer's instrument parts), in pieces of the scratch size.
            const int piece = std::max(1, cap.scratchFrames());
            for (int p0 = 0; p0 < count; p0 += piece)
            {
                const int m = std::min(piece, count - p0);
                if (cap.scratchFrames() < 1)
                {
                    cap.push(k, nullptr, nullptr, m);
                    continue;
                }
                float* sl = cap.scratch(0);
                float* sr2 = cap.scratch(1);
                std::fill(sl, sl + m, 0.0f);
                std::fill(sr2, sr2 + m, 0.0f);
                for (size_t q = 0; q < src.sumSlots.size(); ++q)
                {
                    const int slot = src.sumSlots[q];
                    Instrument* p = inst[static_cast<size_t>(slot)];
                    if (p == nullptr || gens[static_cast<size_t>(slot)].load(std::memory_order_relaxed) != src.sumGens[q])
                        continue; // unloaded part: silence
                    const auto& buf = p->output();
                    const float* l = buf.getReadPointer(0) + from + p0;
                    const float* r = buf.getReadPointer(p->mainOutputChannels() > 1 ? 1 : 0) + from + p0;
                    for (int i = 0; i < m; ++i) { sl[i] += l[i]; sr2[i] += r[i]; }
                }
                cap.push(k, sl, sr2, m);
            }
            continue;
        }
        Instrument* p = inst[static_cast<size_t>(src.slot)];
        if (p != nullptr && gens[static_cast<size_t>(src.slot)].load(std::memory_order_relaxed) == src.gen)
        {
            const auto& buf = p->output();
            if (src.pair > 0)
            {
                // Aux output pair (channels 2*pair, 2*pair+1); silence if the plugin has no such pair.
                const int c = 2 * src.pair;
                if (c + 1 < buf.getNumChannels())
                    cap.push(k, buf.getReadPointer(c) + from, buf.getReadPointer(c + 1) + from, count);
                else
                    cap.push(k, nullptr, nullptr, count);
                continue;
            }
            const float* l = buf.getReadPointer(0) + from;
            const float* r = buf.getReadPointer(p->mainOutputChannels() > 1 ? 1 : 0) + from;
            cap.push(k, l, r, count);
        }
        else
            cap.push(k, nullptr, nullptr, count); // unloaded: silence keeps the alignment
    }
    cap.end(blockEnd);
}

void Engine::setSleepConfig(const SleepConfig& c)
{
    sleepThresholdDb.store(std::clamp(c.thresholdDb, -200.0f, 0.0f));
    sleepHoldMs.store(std::clamp(c.holdMs, 0, 600000));
    sleepEnabled.store(c.enabled);
}

Engine::SleepConfig Engine::sleepConfig() const
{
    return { sleepEnabled.load(), sleepThresholdDb.load(), sleepHoldMs.load() };
}

bool Engine::setAcousticsSink(AcousticsSink* sink)
{
    acousticsSink.store(sink); // seq_cst
    return waitForBlockBoundary();
}

void Engine::setAcousticsRoute(int slot, int sourceId)
{
    if (slot >= 0 && slot < EngineConfig::maxInstruments)
        acousticsId[static_cast<size_t>(slot)].store(sourceId >= 0 && sourceId < AcousticsSink::maxSources ? sourceId : -1);
}

void Engine::setMixInto(int slot, int leaderSlot)
{
    if (slot >= 0 && slot < EngineConfig::maxInstruments)
        mixLeader[static_cast<size_t>(slot)].store(leaderSlot >= 0 && leaderSlot < EngineConfig::maxInstruments && leaderSlot != slot ? leaderSlot : -1);
}

void Engine::setCcDrop(int slot, std::uint64_t lo, std::uint64_t hi)
{
    if (slot < 0 || slot >= EngineConfig::maxInstruments)
        return;
    ccDropMask[static_cast<size_t>(slot) * 2].store(lo);
    ccDropMask[static_cast<size_t>(slot) * 2 + 1].store(hi);
}

bool Engine::ccDropOf(int slot, std::uint64_t& lo, std::uint64_t& hi) const
{
    if (slot < 0 || slot >= EngineConfig::maxInstruments)
        return false;
    lo = ccDropMask[static_cast<size_t>(slot) * 2].load();
    hi = ccDropMask[static_cast<size_t>(slot) * 2 + 1].load();
    return true;
}

int Engine::mixInto(int slot) const
{
    return slot >= 0 && slot < EngineConfig::maxInstruments ? mixLeader[static_cast<size_t>(slot)].load() : -1;
}

int Engine::acousticsRoute(int slot) const
{
    return slot >= 0 && slot < EngineConfig::maxInstruments ? acousticsId[static_cast<size_t>(slot)].load() : -1;
}


bool Engine::unpublishCapture(bool background)
{
    (background ? bgCapture : capture).store(nullptr);
    return waitForBlockBoundary();
}

Engine::Attached Engine::attach(std::unique_ptr<Instrument> instrument)
{
    for (int i = 0; i < EngineConfig::maxInstruments; ++i)
    {
        const auto idx = static_cast<size_t>(i);
        if (owners[idx] == nullptr)
        {
            const auto gen = gens[idx].fetch_add(1) + 1;
            Instrument* raw = instrument.get();
            owners[idx] = std::move(instrument);
            if (i >= slotHigh.load())
                slotHigh.store(i + 1); // before the slot is published, so the audio loops reach it
            live[idx].store(raw); // publish (seq_cst)
            return { i, gen, raw };
        }
    }
    return {};
}

std::unique_ptr<Instrument> Engine::detach(int slot)
{
    if (slot < 0 || slot >= EngineConfig::maxInstruments)
        return nullptr;
    const auto idx = static_cast<size_t>(slot);

    acousticsId[idx].store(-1); // back to dry; the acoustics service re-routes a slot only for a loaded token
    mixLeader[idx].store(-1);
    ccDropMask[idx * 2].store(0);
    ccDropMask[idx * 2 + 1].store(0);
    for (auto& m : mixLeader)
        if (m.load() == slot)
            m.store(-1); // followers of this slot play on their own until the performer service re-applies the group
    live[idx].store(nullptr); // new callbacks will not see it
    gens[idx].fetch_add(1);   // invalidates events still queued for it

    // The wait is on the message thread; the audio thread never waits for us.
    if (!waitForBlockBoundary())
    {
        // Audio thread appears stuck: leak rather than risk a use-after-free.
        (void) owners[idx].release();
        return nullptr;
    }
    auto out = std::move(owners[idx]);
    int hi = slotHigh.load();
    while (hi > 0 && owners[static_cast<size_t>(hi - 1)] == nullptr)
        --hi;
    slotHigh.store(hi); // shrink only after the block boundary: the audio thread no longer sees the slot
    return out;
}

bool Engine::waitForBlockBoundary()
{
    // callbackSeq is odd while inside process(). If a callback is in flight, wait until it has finished; any
    // callback that starts later sees everything published before this call (all seq_cst).
    const auto s = callbackSeq.load();
    if ((s & 1u) == 0)
        return true;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (callbackSeq.load() == s)
    {
        if (std::chrono::steady_clock::now() > deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

void Engine::publishParamTable(Instrument& instrument, std::shared_ptr<const ParamTable> table)
{
    auto old = std::move(instrument.paramOwner);
    instrument.paramOwner = std::move(table);
    instrument.paramPtr.store(instrument.paramOwner.get()); // seq_cst publish
    if (!waitForBlockBoundary())
        (void) new std::shared_ptr<const ParamTable>(std::move(old)); // audio thread stuck: leak rather than free in use
    // else: `old` is released here, on the message thread, after the audio thread has passed a block boundary
}

int Engine::liveCount() const
{
    int n = 0;
    for (auto& l : live)
        if (l.load(std::memory_order_relaxed) != nullptr)
            ++n;
    return n;
}

int Engine::attachedCount() const
{
    int n = 0;
    for (auto& o : owners)
        if (o != nullptr)
            ++n;
    return n;
}

} // namespace delta
