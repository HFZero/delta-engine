// Deep parameter access: instrument.params.*, "param" events in events.schedule, "params" topic.
#include "AllocCounter.h"
#include "Rig.h"
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/catch_approx.hpp>
#include "core/TestSineProcessor.h"
#include <atomic>
#include <chrono>
#include <thread>

using namespace dtest;

namespace
{
struct ParamSink final : delta::EventSink
{
    std::mutex m;
    std::vector<juce::var> events;
    bool offerEvent(const std::string& line) override
    {
        std::lock_guard<std::mutex> l(m);
        events.push_back(juce::JSON::parse(juce::String(line)));
        return true;
    }
    void pump() override {}
    bool alive() const override { return true; }
    std::vector<juce::var> snapshot()
    {
        std::lock_guard<std::mutex> l(m);
        return events;
    }
    /** Waits (the controller's own 20 ms poll thread publishes) until `pred` holds or 2 s pass. */
    template <class Pred> bool waitFor(Pred pred)
    {
        for (int i = 0; i < 200; ++i)
        {
            if (pred(snapshot()))
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }
};

juce::String scheduleParam(const juce::String& token, juce::int64 at, const juce::String& id, double value)
{
    return R"({"id":1,"cmd":"events.schedule","token":")" + token + R"(","events":[{"at":)" + juce::String(at)
           + R"(,"type":"param","id":")" + id + R"(","value":)" + juce::String(value) + "}]}";
}

juce::String noteOn(const juce::String& token, juce::int64 at)
{
    return R"({"id":1,"cmd":"events.schedule","token":")" + token + R"(","events":[{"at":)" + juce::String(at)
           + R"(,"type":"noteOn","channel":1,"note":69,"velocity":100}]})";
}

void renderOne(Rig& rig, std::vector<float>& l, std::vector<float>& r, int n = 128)
{
    rig.render(n, l, r, n);
}
} // namespace

TEST_CASE("params.list describes every parameter", "[params]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    auto reply = rig.send(R"({"id":1,"cmd":"instrument.params.list","token":"T"})");
    REQUIRE(isOk(reply));
    CHECK(static_cast<int>(reply["count"]) == 4);
    const auto* params = reply["params"].getArray();
    REQUIRE(params->size() == 4);

    const auto& gain = (*params)[0];
    CHECK(static_cast<int>(gain["index"]) == 0);
    CHECK(gain["id"].toString() == "gain");
    CHECK(gain["name"].toString() == "Gain");
    CHECK(static_cast<double>(gain["defaultValue"]) == Catch::Approx(0.5));
    CHECK(static_cast<double>(gain["value"]) == Catch::Approx(0.5));
    CHECK(gain["text"].toString().isNotEmpty());
    CHECK(static_cast<bool>(gain["automatable"]));
    CHECK_FALSE(static_cast<bool>(gain["isDiscrete"]));
    CHECK(gain["category"].toString() == "generic");

    const auto& detune = (*params)[1];
    CHECK(detune["id"].toString() == "detune");
    CHECK(detune["label"].toString() == "cents");
    CHECK(static_cast<double>(detune["defaultValue"]) == Catch::Approx(0.5)); // 0 cents of -100..100

    const auto& octave = (*params)[2];
    CHECK(octave["id"].toString() == "octave");
    CHECK(static_cast<bool>(octave["isDiscrete"]));
    CHECK(static_cast<int>(octave["numSteps"]) == 3);
    CHECK(octave["text"].toString() == "Normal");

    const auto& mute = (*params)[3];
    CHECK(static_cast<bool>(mute["isBoolean"]));
    CHECK(static_cast<int>(mute["numSteps"]) == 2);

    auto refreshed = rig.send(R"({"id":1,"cmd":"instrument.params.list","token":"T","refresh":true})");
    REQUIRE(isOk(refreshed));
    CHECK(static_cast<int>(refreshed["count"]) == 4);

    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.params.list","token":"nope"})")) == "not_loaded");
}

TEST_CASE("params.get / set / fromText", "[params]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));

    auto set = rig.send(R"({"id":1,"cmd":"instrument.params.set","token":"T","values":[{"id":"gain","value":0.9},{"id":"octave","text":"Up 1"},{"id":"mute","value":1}]})");
    REQUIRE(isOk(set));
    CHECK(static_cast<int>(set["accepted"]) == 3);

    // Not applied from the socket thread: the plugin still has its old value until the audio thread runs.
    auto before = rig.send(R"({"id":1,"cmd":"instrument.params.get","token":"T","ids":["gain"]})");
    CHECK(static_cast<double>(before["values"][0]["value"]) == Catch::Approx(0.5));

    std::vector<float> L, R;
    renderOne(rig, L, R);

    auto got = rig.send(R"({"id":1,"cmd":"instrument.params.get","token":"T","ids":["gain","octave","mute"]})");
    REQUIRE(isOk(got));
    CHECK(static_cast<double>(got["values"][0]["value"]) == Catch::Approx(0.9));
    CHECK(static_cast<double>(got["values"][1]["value"]) == Catch::Approx(0.5)); // "Up 1" = index 1 of 3 choices
    CHECK(got["values"][1]["text"].toString() == "Up 1");
    CHECK(static_cast<double>(got["values"][2]["value"]) == Catch::Approx(1.0));

    auto text = rig.send(R"({"id":1,"cmd":"instrument.params.fromText","token":"T","items":[{"id":"detune","text":"50"},{"id":"octave","text":"Up 2"}]})");
    REQUIRE(isOk(text));
    CHECK(static_cast<double>(text["values"][0]["value"]) == Catch::Approx(0.75));
    CHECK(static_cast<double>(text["values"][1]["value"]) == Catch::Approx(1.0));
    CHECK(text["values"][1]["text"].toString() == "Up 2");

    // all-or-nothing validation
    auto bad = rig.send(R"({"id":1,"cmd":"instrument.params.set","token":"T","values":[{"id":"gain","value":0.1},{"id":"nope","value":0.1}]})");
    CHECK(errCode(bad) == "invalid_field");
    CHECK(bad["error"]["message"].toString().contains("values[1]"));
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.params.set","token":"T","values":[{"id":"gain","value":1.5}]})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.params.get","token":"T","ids":["nope"]})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.params.get","token":"T"})")) == "missing_field");
    renderOne(rig, L, R);
    auto after = rig.send(R"({"id":1,"cmd":"instrument.params.get","token":"T","ids":["gain"]})");
    CHECK(static_cast<double>(after["values"][0]["value"]) == Catch::Approx(0.9)); // the rejected call changed nothing
}

TEST_CASE("params.set applies in order with notes", "[params][scheduler]")
{
    // gain = 0 (muted by value) set "now", then a note at the same position: the note must start silent-then-never,
    // while a note scheduled before the set is not affected retroactively.
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"instrument.params.set","token":"T","values":[{"id":"gain","value":0.0}]})")));
    REQUIRE(isOk(rig.send(noteOn("T", 10))));
    std::vector<float> L, R;
    rig.render(512, L, R);
    CHECK(firstNonZero(L) == -1);
}

TEST_CASE("scheduled param changes land on the exact sample", "[params][scheduler]")
{
    const int total = 1500;
    auto renderCase = [&](double gainValue, juce::int64 changeAt, double changeTo, int block) {
        Rig rig;
        REQUIRE(isOk(rig.load("T")));
        REQUIRE(rig.controller.withProcessor("T", [&](juce::AudioProcessor& p) {
            p.getParameters()[0]->setValue(static_cast<float>(gainValue));
        }));
        REQUIRE(isOk(rig.send(noteOn("T", 0))));
        if (changeAt >= 0)
            REQUIRE(isOk(rig.send(scheduleParam("T", changeAt, "gain", changeTo))));
        std::vector<float> L, R;
        rig.render(total, L, R, block);
        return L;
    };

    for (int block : { 128, 64, 50 })
        for (juce::int64 at : { 0, 1, 31, 32, 33, 100, 127, 128, 129, 700, 1000 })
        {
            DYNAMIC_SECTION("block " << block << " at " << at)
            {
                const auto a = renderCase(0.5, -1, 0, block);            // gain 0.5 throughout
                const auto b = renderCase(1.0, -1, 0, block);            // gain 1.0 throughout
                const auto c = renderCase(0.5, at, 1.0, block);          // 0.5, then 1.0 from sample `at`
                REQUIRE(c.size() == a.size());
                for (int i = 0; i < total; ++i)
                {
                    const float expected = i < at ? a[static_cast<size_t>(i)] : b[static_cast<size_t>(i)];
                    if (c[static_cast<size_t>(i)] != expected)
                    {
                        FAIL("first mismatch at sample " << i);
                    }
                }
            }
        }
}

TEST_CASE("dense param lists: many events in one chunk are all applied, last one wins", "[params][scheduler]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    juce::String events = "[";
    for (int i = 0; i < 128; ++i) // one per sample: far above the 32 sub-block bound
        events << (i ? "," : "") << R"({"at":)" << i << R"(,"type":"param","id":"gain","value":)" << juce::String(i / 127.0, 6) << "}";
    events << "]";
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":)" + events + "}")));
    std::vector<float> L, R;
    renderOne(rig, L, R);
    auto got = rig.send(R"({"id":1,"cmd":"instrument.params.get","token":"T","ids":["gain"]})");
    CHECK(static_cast<double>(got["values"][0]["value"]) == Catch::Approx(1.0).margin(1e-5));
    CHECK(rig.engine.pendingOverflowCount() == 0);
}

TEST_CASE("param event validation", "[params]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    auto bad = [&](const juce::String& ev) {
        return rig.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":[)" + ev + "]}");
    };
    CHECK(errCode(bad(R"({"at":0,"type":"param","id":"nope","value":0.5})")) == "invalid_field");
    CHECK(errCode(bad(R"({"at":0,"type":"param","id":"gain","value":2})")) == "invalid_field");
    CHECK(errCode(bad(R"({"at":0,"type":"param","id":"gain"})")) == "missing_field");
    CHECK(errCode(bad(R"({"at":0,"type":"param","value":0.5})")) == "missing_field");
    CHECK(errCode(bad(R"({"at":0,"type":"noteOn","note":60})")) == "missing_field"); // channel still required
    CHECK(isOk(bad(R"({"at":0,"type":"param","id":"gain","value":0.5})")));
}

TEST_CASE("params topic: plugin-originated changes are reported, coalesced", "[params][events]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    auto sink = std::make_shared<ParamSink>();
    rig.hub.subscribe(sink, delta::topic::params);

    REQUIRE(rig.controller.withProcessor("T", [&](juce::AudioProcessor& p) {
        auto* gain = p.getParameters()[0];
        for (float v : { 0.1f, 0.2f, 0.3f, 0.4f, 0.25f }) // a burst: the last value must arrive
            gain->setValueNotifyingHost(v);
    }));

    REQUIRE(sink->waitFor([](const std::vector<juce::var>& ev) {
        for (auto& e : ev)
            if (e["event"].toString() == "param" && static_cast<double>(e["value"]) == Catch::Approx(0.25))
                return true;
        return false;
    }));
    const auto ev = sink->snapshot();
    CHECK(ev.size() <= 3); // burst of 5 within a few ms: coalesced to <= 1 line per 20 ms tick
    for (auto& e : ev)
    {
        CHECK(e["token"].toString() == "T");
        CHECK(e["id"].toString() == "gain");
        CHECK(e["source"].toString() == "plugin");
    }

    // The engine's own writes (params.set / param events) are not echoed.
    const auto count = ev.size();
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"instrument.params.set","token":"T","values":[{"id":"gain","value":0.7}]})")));
    std::vector<float> L, R;
    renderOne(rig, L, R);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(sink->snapshot().size() == count);
}

TEST_CASE("params topic: parameter-info change", "[params][events]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    auto sink = std::make_shared<ParamSink>();
    rig.hub.subscribe(sink, delta::topic::params);
    REQUIRE(rig.controller.withProcessor("T", [&](juce::AudioProcessor& p) {
        p.updateHostDisplay(juce::AudioProcessor::ChangeDetails().withParameterInfoChanged(true));
    }));
    REQUIRE(sink->waitFor([](const std::vector<juce::var>& ev) {
        for (auto& e : ev)
            if (e["event"].toString() == "paramsChanged" && e["token"].toString() == "T")
                return true;
        return false;
    }));
    // after a change, listing keeps working and values still report
    CHECK(isOk(rig.send(R"({"id":1,"cmd":"instrument.params.list","token":"T"})")));
    rig.controller.withProcessor("T", [&](juce::AudioProcessor& p) { p.getParameters()[0]->setValueNotifyingHost(0.6f); });
    CHECK(sink->waitFor([](const std::vector<juce::var>& ev) {
        for (auto& e : ev)
            if (e["event"].toString() == "param" && static_cast<double>(e["value"]) == Catch::Approx(0.6))
                return true;
        return false;
    }));
}

TEST_CASE("topic params can be subscribed over the dispatcher", "[params][events]")
{
    Rig rig;
    auto sink = std::make_shared<ParamSink>();
    auto reply = juce::JSON::parse(rig.dispatcher.handleLine(R"({"id":1,"cmd":"engine.subscribe","topics":["params"]})", sink).replyLine);
    REQUIRE(isOk(reply));
    CHECK(reply["topics"][0].toString() == "params");
}

TEST_CASE("the render path does not allocate with params scheduled", "[params][realtime]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(rig.load("B")));

    std::vector<float> l(128), r(128);
    float* ch[2] = { l.data(), r.data() };
    for (int i = 0; i < 4; ++i) rig.engine.process(ch, 2, 128); // warm-up

    juce::String events = "[";
    for (int i = 0; i < 400; ++i)
    {
        const char* id[] = { "gain", "detune", "octave", "mute" };
        events << (i ? "," : "") << R"({"at":)" << juce::String(512 + i * 5) << R"(,"type":"param","id":")" << id[i % 4]
               << R"(","value":)" << juce::String((i % 10) / 10.0, 2) << "}";
    }
    for (int i = 0; i < 60; ++i) // notes in between, and a dense burst inside one chunk
        events << R"(,{"at":)" << juce::String(512 + i * 31) << R"(,"type":"noteOn","channel":1,"note":)" << juce::String(40 + i % 30) << R"(,"velocity":90})";
    for (int i = 0; i < 100; ++i)
        events << R"(,{"at":3000,"type":"param","id":"gain","value":)" << juce::String(i / 100.0, 2) << "}";
    events << "]";
    for (auto* tok : { "A", "B" })
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":")" + juce::String(tok) + R"(","events":)" + events + "}")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"instrument.params.set","token":"A","values":[{"id":"gain","value":0.4}]})")));

    {
        ScopedAllocTracking guard;
        for (int i = 0; i < 40; ++i)
            rig.engine.process(ch, 2, 128);
        CHECK(guard.count() == 0);
    }
    CHECK(rig.engine.position() > 4000);
    CHECK(rig.engine.pendingOverflowCount() == 0);
}

// ---- parameter-table snapshots ---------------------------------------------------------------------------------
namespace
{
juce::int64 staleCount(Rig& rig)
{
    auto s = rig.send(R"({"id":1,"cmd":"engine.status"})");
    return static_cast<juce::int64>(s["counters"]["paramEventsStale"]);
}
void setNextSet(Rig& rig, int set)
{
    REQUIRE(rig.controller.withProcessor("T", [&](juce::AudioProcessor& p) {
        static_cast<delta::TestSineProcessor&>(p).setNextParameterSet(set);
    }));
}
} // namespace

TEST_CASE("param events resolved against a replaced parameter table are dropped and counted", "[params][snapshot]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    std::vector<float> L, R;
    renderOne(rig, L, R); // warm-up
    CHECK(staleCount(rig) == 0);

    // queued against the 4-parameter table, due in the future
    REQUIRE(isOk(rig.send(scheduleParam("T", 1000, "gain", 0.9))));
    setNextSet(rig, 1);
    auto refreshed = rig.send(R"({"id":1,"cmd":"instrument.params.list","token":"T","refresh":true})");
    REQUIRE(isOk(refreshed));
    CHECK(static_cast<int>(refreshed["count"]) == 5);

    rig.render(2048, L, R);
    CHECK(staleCount(rig) == 1);
    auto got = rig.send(R"({"id":1,"cmd":"instrument.params.get","token":"T","ids":["gain"]})");
    CHECK(static_cast<double>(got["values"][0]["value"]) == Catch::Approx(0.5)); // the stale event never applied

    // a new index resolves at once and applies; nothing more is dropped
    REQUIRE(isOk(rig.send(scheduleParam("T", 3000, "tone", 0.8))));
    REQUIRE(isOk(rig.send(scheduleParam("T", 3000, "gain", 0.25))));
    rig.render(2048, L, R);
    CHECK(staleCount(rig) == 1);
    got = rig.send(R"({"id":1,"cmd":"instrument.params.get","token":"T","ids":["tone","gain"]})");
    CHECK(static_cast<double>(got["values"][0]["value"]) == Catch::Approx(0.8));
    CHECK(static_cast<double>(got["values"][1]["value"]) == Catch::Approx(0.25));
}

TEST_CASE("a plugin-initiated parameter-list rebuild is picked up immediately, not lazily", "[params][snapshot]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    std::vector<float> L, R;
    renderOne(rig, L, R);

    REQUIRE(isOk(rig.send(scheduleParam("T", 1000, "mute", 1.0))));
    // the plugin rebuilds its own list (and announces it) behind the engine's back
    REQUIRE(rig.controller.withProcessor("T", [&](juce::AudioProcessor& p) {
        auto& sine = static_cast<delta::TestSineProcessor&>(p);
        sine.setNextParameterSet(1);
        sine.refreshParameterList();
    }));
    // no params.list / refresh call in between: the new id is already known
    REQUIRE(isOk(rig.send(scheduleParam("T", 1500, "tone", 0.7))));
    rig.render(2048, L, R);
    CHECK(staleCount(rig) == 1); // only the event queued before the change
    auto got = rig.send(R"({"id":1,"cmd":"instrument.params.get","token":"T","ids":["tone","mute"]})");
    CHECK(static_cast<double>(got["values"][0]["value"]) == Catch::Approx(0.7));
    CHECK(static_cast<double>(got["values"][1]["value"]) == Catch::Approx(0.0));
}

TEST_CASE("parameter-set changes while the audio thread renders and events are in flight", "[params][snapshot][realtime][asan]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    std::atomic<bool> stop { false };
    std::thread audio([&] {
        std::vector<float> l(128), r(128);
        float* ch[2] = { l.data(), r.data() };
        while (!stop.load())
        {
            rig.engine.process(ch, 2, 128);
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
    });

    for (int round = 0; round < 150; ++round)
    {
        const auto now = static_cast<juce::int64>(rig.engine.position());
        for (int k = 0; k < 8; ++k)
        {
            const char* id[] = { "gain", "detune", "octave", "mute" };
            REQUIRE(isOk(rig.send(scheduleParam("T", now + k * 50, id[k % 4], (k % 10) / 10.0))));
        }
        setNextSet(rig, round % 2);
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"instrument.params.list","token":"T","refresh":true})")));
        if (round % 3 == 0) // plugin-initiated, too
            rig.controller.withProcessor("T", [&](juce::AudioProcessor& p) { p.refreshParameterList(); });
    }
    stop.store(true);
    audio.join();

    std::vector<float> L, R;
    rig.render(4096, L, R); // drains everything still queued
    CHECK(staleCount(rig) > 0);
    CHECK(isOk(rig.send(R"({"id":1,"cmd":"instrument.params.get","token":"T","ids":["gain"]})")));
}

TEST_CASE("the render path does not allocate when the parameter table is replaced", "[params][snapshot][realtime]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    std::vector<float> l(128), r(128);
    float* ch[2] = { l.data(), r.data() };
    for (int i = 0; i < 4; ++i) rig.engine.process(ch, 2, 128);
    for (int k = 0; k < 50; ++k)
        REQUIRE(isOk(rig.send(scheduleParam("T", 300 + k * 7, "gain", 0.3))));
    setNextSet(rig, 1);
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"instrument.params.list","token":"T","refresh":true})")));
    for (int k = 0; k < 50; ++k)
        REQUIRE(isOk(rig.send(scheduleParam("T", 700 + k * 7, "tone", 0.3))));
    {
        ScopedAllocTracking guard;
        for (int i = 0; i < 20; ++i)
            rig.engine.process(ch, 2, 128);
        CHECK(guard.count() == 0);
    }
    CHECK(staleCount(rig) == 50);
}
