#include "LatencyProbe.h"
#include <algorithm>
#include <cmath>

namespace delta
{

std::uint32_t LatencyProbe::begin(std::int64_t receiveNs) noexcept
{
    std::uint32_t t = head.fetch_add(1) + 1;
    if (t == 0)
        t = head.fetch_add(1) + 1; // skip 0 after wrap-around
    auto& r = ring[t & (ringSize - 1)];
    r.state.store(open, std::memory_order_relaxed);
    r.receiveNs.store(receiveNs, std::memory_order_relaxed);
    r.enqueueNs.store(0, std::memory_order_relaxed);
    r.renderNs.store(0, std::memory_order_relaxed);
    r.onsetNs.store(0, std::memory_order_relaxed);
    r.ticket.store(t, std::memory_order_release);
    return t;
}

void LatencyProbe::markEnqueue(std::uint32_t ticket, std::int64_t ns) noexcept
{
    if (auto* r = find(ticket))
        r->enqueueNs.store(ns, std::memory_order_relaxed);
}

void LatencyProbe::finish(std::uint32_t ticket, State s, std::int64_t onsetNs) noexcept
{
    if (auto* r = find(ticket))
    {
        r->onsetNs.store(onsetNs, std::memory_order_relaxed);
        r->state.store(s, std::memory_order_release);
    }
}

void LatencyProbe::arm(std::uint32_t ticket, int slot, std::int64_t blockStartPos, std::int64_t blockStartNs,
                       int offsetInBlock, double sampleRate) noexcept
{
    auto* r = find(ticket);
    if (r == nullptr || slot < 0 || slot >= static_cast<int>(audible.size()))
        return;

    // Never earlier than the enqueue stamp: the host time of the block start is taken just before the FIFO drain.
    const auto offsetNs = static_cast<std::int64_t>(std::llround(1e9 * offsetInBlock / sampleRate));
    const auto renderNs = std::max(blockStartNs + offsetNs, r->enqueueNs.load(std::memory_order_relaxed));
    r->renderNs.store(renderNs, std::memory_order_relaxed);

    bool alreadySounding = audible[static_cast<size_t>(slot)];
    for (int i = 0; i < armedCount && !alreadySounding; ++i)
        alreadySounding = armed[static_cast<size_t>(i)].slot == slot;
    if (alreadySounding)
    {
        finish(ticket, masked, 0);
        return;
    }
    if (armedCount >= maxArmed)
    {
        finish(ticket, timedOut, 0);
        return;
    }
    armed[static_cast<size_t>(armedCount++)] = { ticket, slot, blockStartPos, offsetInBlock, renderNs + onsetTimeoutNs };
}

void LatencyProbe::onInstrumentBlock(int slot, const float* l, const float* r, int n, std::int64_t blockStartPos,
                                     std::int64_t blockStartNs, double sampleRate) noexcept
{
    if (slot < 0 || slot >= static_cast<int>(audible.size()))
        return;

    // First sample of the block above the threshold (n if none), computed lazily from a start offset.
    auto firstAbove = [&](int from) {
        for (int i = std::max(0, from); i < n; ++i)
            if (std::fabs(l[i]) > onsetThreshold || std::fabs(r[i]) > onsetThreshold)
                return i;
        return n;
    };

    for (int i = 0; i < armedCount;)
    {
        auto& a = armed[static_cast<size_t>(i)];
        bool resolved = false;
        if (a.slot == slot)
        {
            const int from = a.firstBlockPos == blockStartPos ? a.firstOffset : 0;
            const int idx = firstAbove(from);
            if (idx < n)
            {
                finish(a.ticket, done,
                       blockStartNs + static_cast<std::int64_t>(std::llround(1e9 * idx / sampleRate)));
                resolved = true;
            }
            else if (blockStartNs > a.deadlineNs)
            {
                finish(a.ticket, timedOut, 0);
                resolved = true;
            }
        }
        if (resolved)
            armed[static_cast<size_t>(i)] = armed[static_cast<size_t>(--armedCount)];
        else
            ++i;
    }
    audible[static_cast<size_t>(slot)] = firstAbove(0) < n;
}

void LatencyProbe::forgetSlot(int slot) noexcept
{
    if (slot < 0 || slot >= static_cast<int>(audible.size()))
        return;
    audible[static_cast<size_t>(slot)] = false;
    for (int i = 0; i < armedCount;)
    {
        if (armed[static_cast<size_t>(i)].slot == slot)
        {
            finish(armed[static_cast<size_t>(i)].ticket, timedOut, 0);
            armed[static_cast<size_t>(i)] = armed[static_cast<size_t>(--armedCount)];
        }
        else
            ++i;
    }
}

LatencyProbe::Snapshot LatencyProbe::snapshot() const
{
    Snapshot s;
    const auto reset = resetTicket.load();
    const auto top = head.load();
    const std::uint32_t first = top > ringSize ? top - ringSize + 1 : 1;
    for (std::uint32_t t = std::max(first, reset + 1); t != 0 && t <= top; ++t)
    {
        const auto& r = ring[t & (ringSize - 1)];
        if (r.ticket.load(std::memory_order_acquire) != t)
            continue;
        const auto state = r.state.load(std::memory_order_acquire);
        const auto rx = r.receiveNs.load(std::memory_order_relaxed);
        const auto en = r.enqueueNs.load(std::memory_order_relaxed);
        const auto rd = r.renderNs.load(std::memory_order_relaxed);
        const auto on = r.onsetNs.load(std::memory_order_relaxed);
        if (r.ticket.load(std::memory_order_acquire) != t)
            continue; // overwritten while reading
        ++s.notes;
        switch (state)
        {
            case masked:   ++s.masked; break;
            case timedOut: ++s.noOnset; break;
            case done:
            {
                const auto en2 = std::max(en, rx), rd2 = std::max(rd, en2), on2 = std::max(on, rd2);
                s.samples.push_back({ (en2 - rx) * 1e-6, (rd2 - en2) * 1e-6, (on2 - rd2) * 1e-6, (on2 - rx) * 1e-6 });
                break;
            }
            default: ++s.pending; break;
        }
    }
    return s;
}

} // namespace delta
