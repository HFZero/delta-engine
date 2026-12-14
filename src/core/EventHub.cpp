#include "EventHub.h"
#include "Protocol.h"
#include <algorithm>
#include <chrono>
#include <cstdio>

namespace delta
{

namespace
{
constexpr size_t maxNameHistory = 256;
constexpr int batch = 256;

std::uint64_t nameKey(int slot, std::uint32_t gen) { return (static_cast<std::uint64_t>(gen) << 16) | static_cast<std::uint16_t>(slot); }

std::string jsonEscape(const std::string& in)
{
    std::string out;
    for (const char c : in)
    {
        if (c == '"' || c == '\\')
        {
            out += '\\';
            out += c;
        }
        else if (static_cast<unsigned char>(c) >= 0x20)
            out += c;
    }
    return out;
}

/** Optional extra members of a noteOn line: `,"technique":..,"path":..,"fallback":true` and `,"ks":true`. */
std::string noteExtras(const Engine& engine, const PlayedRecord& r)
{
    std::string x;
    std::string id, path;
    if (r.tech != 0 && engine.techniqueInfo(r.tech, id, path))
    {
        x += R"(,"technique":")" + jsonEscape(id) + "\"";
        if (!path.empty())
            x += R"(,"path":")" + jsonEscape(path) + "\"";
        if (r.flags & eventFlag::fallback)
            x += R"(,"fallback":true)";
    }
    if (r.flags & eventFlag::keyswitch)
        x += R"(,"ks":true)";
    return x;
}

std::string playedLine(const Engine& engine, const std::string& token, const PlayedRecord& r)
{
    char buf[256];
    const long long at = static_cast<long long>(r.at);
    const int ch = r.channel + 1;
    int n = 0;
    switch (r.type)
    {
        case EventType::noteOn:
        case EventType::noteOff:
        {
            n = std::snprintf(buf, sizeof(buf), R"({"event":"played","token":"%s","at":%lld,"type":"%s","channel":%d,"note":%d,"velocity":%d)",
                              token.c_str(), at, r.type == EventType::noteOn ? "noteOn" : "noteOff", ch, r.data1, r.data2);
            std::string line(buf, static_cast<size_t>(std::max(0, std::min(n, static_cast<int>(sizeof(buf)) - 1))));
            line += noteExtras(engine, r); // noteOff only ever carries `ks`
            return line + "}";
        }
        case EventType::cc:
            n = std::snprintf(buf, sizeof(buf), R"({"event":"played","token":"%s","at":%lld,"type":"cc","channel":%d,"controller":%d,"value":%d})",
                              token.c_str(), at, ch, r.data1, r.data2);
            break;
        case EventType::pitchBend:
        default:
            n = std::snprintf(buf, sizeof(buf), R"({"event":"played","token":"%s","at":%lld,"type":"pitchBend","channel":%d,"value":%d})",
                              token.c_str(), at, ch, r.data2);
            break;
    }
    return std::string(buf, static_cast<size_t>(std::max(0, std::min(n, static_cast<int>(sizeof(buf)) - 1))));
}
} // namespace

EventHub::EventHub(Engine& e) : engine(e)
{
    thread = std::thread([this] { run(); });
}

EventHub::~EventHub()
{
    {
        std::lock_guard<std::mutex> lock(wakeMutex);
        stopping = true;
    }
    wake.notify_all();
    thread.join();
    engine.setPlayedCapture(false);
}

void EventHub::setInstrumentSource(std::function<juce::var()> source)
{
    std::lock_guard<std::mutex> lock(mutex);
    instrumentSource = std::move(source);
}

void EventHub::registerInstrument(int slot, std::uint32_t gen, const juce::String& token)
{
    std::lock_guard<std::mutex> lock(mutex);
    names.push_back({ nameKey(slot, gen), token.toStdString() });
    if (names.size() > maxNameHistory)
        names.erase(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(names.size() - maxNameHistory));
}

std::string EventHub::tokenFor(int slot, std::uint32_t gen) const
{
    const auto key = nameKey(slot, gen);
    for (auto it = names.rbegin(); it != names.rend(); ++it)
        if (it->key == key)
            return it->token;
    return {};
}

juce::var EventHub::topicNames(unsigned mask)
{
    juce::Array<juce::var> out;
    if (mask & topic::played) out.add("played");
    if (mask & topic::instruments) out.add("instruments");
    if (mask & topic::templates) out.add("template");
    if (mask & topic::windows) out.add("windows");
    if (mask & topic::params) out.add("params");
    if (mask & topic::meter) out.add("meter");
    if (mask & topic::acoustics) out.add("acoustics");
    return juce::var(out);
}

void EventHub::updateCaptureLocked()
{
    bool any = false;
    for (auto& s : subs)
        any = any || (s.topics & topic::played) != 0;
    engine.setPlayedCapture(any);
}

std::string EventHub::instrumentsLineLocked()
{
    juce::var tokens = instrumentSource ? instrumentSource() : juce::var(juce::Array<juce::var>());
    return protocol::toLine(protocol::makeObject({ { "event", "instruments" }, { "tokens", tokens } })).toStdString();
}

unsigned EventHub::subscribe(const std::shared_ptr<EventSink>& sink, unsigned topics)
{
    std::lock_guard<std::mutex> lock(mutex);
    auto it = std::find_if(subs.begin(), subs.end(), [&](auto& s) { return s.sink == sink; });
    if (it == subs.end())
    {
        subs.push_back({ sink, 0, 0, false });
        it = subs.end() - 1;
    }
    it->topics |= topics;
    updateCaptureLocked();
    return it->topics;
}

unsigned EventHub::unsubscribe(const std::shared_ptr<EventSink>& sink, unsigned topics)
{
    std::lock_guard<std::mutex> lock(mutex);
    auto it = std::find_if(subs.begin(), subs.end(), [&](auto& s) { return s.sink == sink; });
    if (it == subs.end())
        return 0;
    it->topics &= ~topics;
    if ((it->topics & topic::instruments) == 0)
        it->instrumentsStale = false;
    const auto remaining = it->topics;
    if (remaining == 0)
        subs.erase(it);
    updateCaptureLocked();
    return remaining;
}

void EventHub::deliverLocked(Subscription& s, const std::string& line)
{
    if (s.dropped > 0
        && s.sink->offerEvent(R"({"event":"dropped","count":)" + std::to_string(s.dropped) + "}"))
        s.dropped = 0;
    if (!s.sink->offerEvent(line))
        ++s.dropped;
}

void EventHub::sendInstrumentsTo(const std::shared_ptr<EventSink>& sink)
{
    std::lock_guard<std::mutex> lock(mutex);
    for (auto& s : subs)
        if (s.sink == sink && (s.topics & topic::instruments))
        {
            if (!s.sink->offerEvent(instrumentsLineLocked()))
                s.instrumentsStale = true;
            s.sink->pump();
        }
}

void EventHub::instrumentsChanged()
{
    std::lock_guard<std::mutex> lock(mutex);
    std::string line;
    for (auto& s : subs)
        if (s.topics & topic::instruments)
        {
            if (line.empty())
                line = instrumentsLineLocked();
            if (!s.sink->offerEvent(line))
                s.instrumentsStale = true;
            else
                s.instrumentsStale = false;
            s.sink->pump();
        }
}

void EventHub::publish(unsigned topicBit, const std::string& line)
{
    std::lock_guard<std::mutex> lock(mutex);
    for (auto& s : subs)
        if (s.topics & topicBit)
        {
            deliverLocked(s, line);
            s.sink->pump();
        }
}

void EventHub::windowEvent(const WindowEvent& ev)
{
    auto line = protocol::makeObject({ { "event", "window" }, { "token", ev.token }, { "visible", ev.visible },
                                       { "onTop", ev.onTop } });
    addGeometry(line, ev.geometry);
    publish(topic::windows, protocol::toLine(line).toStdString());
}

void EventHub::housekeepingLocked()
{
    const auto before = subs.size();
    subs.erase(std::remove_if(subs.begin(), subs.end(), [](auto& s) { return !s.sink->alive(); }), subs.end());
    if (subs.size() != before)
        updateCaptureLocked();

    std::string line;
    for (auto& s : subs)
    {
        if (s.instrumentsStale)
        {
            if (line.empty())
                line = instrumentsLineLocked();
            if (s.sink->offerEvent(line))
                s.instrumentsStale = false;
        }
        if (s.dropped > 0
            && s.sink->offerEvent(R"({"event":"dropped","count":)" + std::to_string(s.dropped) + "}"))
            s.dropped = 0;
        s.sink->pump();
    }
}

// ~10 Hz "meter" event: the window accumulators since the previous event.
void EventHub::publishMeterLocked()
{
    bool any = false;
    for (auto& s : subs)
        any = any || (s.topics & topic::meter) != 0;
    if (!any)
        return;
    auto line = MasterService::meterToVar(engine.master().takeWindow());
    line.getDynamicObject()->setProperty("event", "meter");
    const auto text = protocol::toLine(line).toStdString();
    for (auto& s : subs)
        if (s.topics & topic::meter)
            {
                deliverLocked(s, text);
                s.sink->pump();
            }
}

void EventHub::run()
{
    std::vector<PlayedRecord> records(batch);
    for (;;)
    {
        bool idle = true;
        for (;;)
        {
            const int n = engine.popPlayed(records.data(), batch);
            if (n == 0)
                break;
            idle = false;
            std::lock_guard<std::mutex> lock(mutex);
            for (int i = 0; i < n; ++i)
            {
                const auto& r = records[static_cast<size_t>(i)];
                std::string line;
                bool resolved = false;
                for (auto& s : subs)
                {
                    if ((s.topics & topic::played) == 0)
                        continue;
                    if (!resolved)
                    {
                        resolved = true;
                        const auto token = tokenFor(r.slot, r.gen);
                        if (!token.empty())
                            line = playedLine(engine, token, r);
                    }
                    if (!line.empty())
                        deliverLocked(s, line);
                }
            }
        }

        if (const auto lost = engine.takePlayedDropped(); lost > 0)
        {
            std::lock_guard<std::mutex> lock(mutex);
            for (auto& s : subs)
                if (s.topics & topic::played)
                    s.dropped += lost;
        }

        {
            std::lock_guard<std::mutex> lock(mutex);
            housekeepingLocked();
            const auto now = std::chrono::steady_clock::now();
            if (now - lastMeter >= std::chrono::milliseconds(100))
            {
                lastMeter = now;
                publishMeterLocked();
            }
            idle = idle && subs.empty();
        }

        std::unique_lock<std::mutex> lock(wakeMutex);
        if (stopping)
            return;
        wake.wait_for(lock, std::chrono::milliseconds(idle ? 20 : 2), [this] { return stopping; });
        if (stopping)
            return;
    }
}

} // namespace delta
