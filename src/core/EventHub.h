// Unsolicited event stream ("played", "instruments", "dropped") for subscribed connections.
//
// Threading
//   audio thread : only Engine::process() (pushes PlayedRecord into a lock-free FIFO; see Engine.h)
//   hub thread   : drains that FIFO (non-real-time), formats lines, offers them to subscribed sinks
//   any thread   : subscribe / unsubscribe / instrumentsChanged / registerInstrument
// A sink never blocks the hub: a full per-connection buffer makes offerEvent() fail and the hub counts a drop.
#pragma once
#include "Engine.h"
#include "WindowTypes.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace delta
{

/** One connection's outgoing side, as seen by the hub. Implemented by the socket server (and by test fakes). */
class EventSink
{
public:
    virtual ~EventSink() = default;
    /** Queues one whole line (no trailing newline) if it fits the sink's bounded buffer. Never blocks. */
    virtual bool offerEvent(const std::string& line) = 0;
    /** Writes as much queued data as the peer accepts right now. Never blocks. */
    virtual void pump() = 0;
    virtual bool alive() const = 0;
};

namespace topic
{
inline constexpr unsigned played = 1u, instruments = 2u, templates = 4u, windows = 8u, params = 16u, meter = 32u, acoustics = 64u;
}

class EventHub
{
public:
    explicit EventHub(Engine& engine);
    ~EventHub();

    /** Snapshot for the "instruments" event: array of {token,name,format}. Called from any thread. */
    void setInstrumentSource(std::function<juce::var()> source);

    /** Message thread (at attach time, before the instrument can receive events). */
    void registerInstrument(int slot, std::uint32_t gen, const juce::String& token);
    /** After a load / unload / restore: tells subscribers of "instruments". */
    void instrumentsChanged();

    /** Offers one whole line to every sink subscribed to `topicBit` (non-blocking, any thread). */
    void publish(unsigned topicBit, const std::string& line);
    /** `{"event":"window",...}` for the "windows" topic. */
    void windowEvent(const WindowEvent& ev);

    /** Adds topics to the sink's subscription; returns the resulting topic mask. */
    unsigned subscribe(const std::shared_ptr<EventSink>& sink, unsigned topics);
    unsigned unsubscribe(const std::shared_ptr<EventSink>& sink, unsigned topics);
    /** Sends the current instrument list to one sink (used right after the subscribe reply). */
    void sendInstrumentsTo(const std::shared_ptr<EventSink>& sink);

    static juce::var topicNames(unsigned mask);

private:
    struct Subscription
    {
        std::shared_ptr<EventSink> sink;
        unsigned topics = 0;
        std::uint64_t dropped = 0;
        bool instrumentsStale = false;
    };

    void run();
    void updateCaptureLocked();
    std::string instrumentsLineLocked();
    void deliverLocked(Subscription& s, const std::string& line);
    void housekeepingLocked();
    void publishMeterLocked();
    std::string tokenFor(int slot, std::uint32_t gen) const;

    Engine& engine;
    std::function<juce::var()> instrumentSource;

    mutable std::mutex mutex;
    std::vector<Subscription> subs;
    struct SlotName { std::uint64_t key; std::string token; };
    std::vector<SlotName> names; // (slot, gen) -> token, bounded history

    std::mutex wakeMutex;
    std::condition_variable wake;
    bool stopping = false;
    std::chrono::steady_clock::time_point lastMeter {};
    std::thread thread;
};

} // namespace delta
