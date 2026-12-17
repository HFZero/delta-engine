#include "AllocCounter.h"
#include "Rig.h"
#include "core/RenderClock.h"
#include <catch2/catch_approx.hpp>
#include <atomic>
#include <chrono>
#include <thread>

using namespace dtest;

static juce::String noteOnAt(const juce::String& token, juce::int64 at, int note = 69, int channel = 1)
{
    return R"({"id":1,"cmd":"events.schedule","token":")" + token + R"(","events":[{"at":)" + juce::String(at)
           + R"(,"type":"noteOn","channel":)" + juce::String(channel) + R"(,"note":)" + juce::String(note)
           + R"(,"velocity":100}]})";
}

TEST_CASE("note starts exactly at the scheduled sample (block-boundary sweep)", "[engine][scheduler]")
{
    // 128 = block size. 127/128/129 straddle a boundary; 0 is the very first sample.
    for (juce::int64 at : { 0, 1, 63, 127, 128, 129, 255, 256, 257, 300, 1000, 4096 })
    {
        DYNAMIC_SECTION("at = " << at)
        {
            Rig rig;
            REQUIRE(isOk(rig.load("T")));
            auto reply = rig.send(noteOnAt("T", at));
            REQUIRE(isOk(reply));
            CHECK_FALSE(reply["results"][0].hasProperty("lateBySamples"));

            std::vector<float> L, R;
            rig.render(static_cast<int>(at) + 512, L, R, 128);
            CHECK(firstNonZero(L) == at);
            CHECK(firstNonZero(R) == at);
        }
    }
}

TEST_CASE("output is independent of the callback block size", "[engine][scheduler]")
{
    auto renderWith = [](int block) {
        Rig rig(48000.0, 128);
        REQUIRE(isOk(rig.load("T")));
        rig.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":[
            {"at":100,"type":"noteOn","channel":1,"note":60,"velocity":90},
            {"at":777,"type":"noteOn","channel":1,"note":67,"velocity":70},
            {"at":2000,"type":"noteOff","channel":1,"note":60},
            {"at":3001,"type":"cc","channel":1,"controller":7,"value":50},
            {"at":3500,"type":"pitchBend","channel":1,"value":12000},
            {"at":4000,"type":"noteOff","channel":1,"note":67}]})");
        std::vector<float> L, R;
        rig.render(8192, L, R, block);
        return L;
    };

    const auto reference = renderWith(128);
    CHECK(firstNonZero(reference) == 100);
    CHECK(renderWith(37) == reference);
    CHECK(renderWith(1) == reference);
    CHECK(renderWith(512) == reference); // larger than the prepared max block: process() splits it
    CHECK(renderWith(1000) == reference);
}

TEST_CASE("late events are reported and played at the start of the next block", "[engine][scheduler]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    std::vector<float> L, R;
    rig.render(512, L, R);
    REQUIRE(rig.engine.position() == 512);

    auto reply = rig.send(noteOnAt("T", 100));
    REQUIRE(isOk(reply));
    CHECK(static_cast<int>(reply["accepted"]) == 1);
    CHECK(static_cast<int>(reply["results"][0]["lateBySamples"]) == 412);

    rig.render(256, L, R);
    CHECK(firstNonZero(L) == 512); // start of the next block
    CHECK(rig.engine.lateEventCount() == 1);
}

TEST_CASE("\"now\" resolves to the current engine position and is never late", "[engine][scheduler]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    std::vector<float> L, R;
    rig.render(384, L, R);

    auto reply = rig.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":[{"at":"now","type":"noteOn","channel":1,"note":60}]})");
    REQUIRE(isOk(reply));
    CHECK_FALSE(reply["results"][0].hasProperty("lateBySamples"));
    rig.render(256, L, R);
    CHECK(firstNonZero(L) == 384);
}

TEST_CASE("events at the same sample keep arrival order", "[engine][scheduler]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    // noteOff before noteOn at the same sample: the note must sound (arrival order is kept)...
    rig.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":[
        {"at":200,"type":"noteOff","channel":1,"note":60},
        {"at":200,"type":"noteOn","channel":1,"note":60}]})");
    std::vector<float> L, R;
    rig.render(4800, L, R);
    CHECK(firstNonZero(L) == 200);
    float late = 0;
    for (size_t i = 4000; i < L.size(); ++i) late = std::max(late, std::abs(L[i]));
    CHECK(late > 0.1f);

    // ...and the reverse order is a zero-length note: it never sounds.
    Rig rig2;
    REQUIRE(isOk(rig2.load("T")));
    rig2.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":[
        {"at":200,"type":"noteOn","channel":1,"note":60},
        {"at":200,"type":"noteOff","channel":1,"note":60}]})");
    std::vector<float> L2, R2;
    rig2.render(4800, L2, R2);
    CHECK(firstNonZero(L2) == -1);
}

TEST_CASE("note off releases the note", "[engine][instrument]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    rig.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":[
        {"at":0,"type":"noteOn","channel":1,"note":69,"velocity":127},
        {"at":4800,"type":"noteOff","channel":1,"note":69}]})");
    std::vector<float> L, R;
    rig.render(24000, L, R);
    float before = 0, after = 0;
    for (int i = 2000; i < 4800; ++i) before = std::max(before, std::abs(L[static_cast<size_t>(i)]));
    for (int i = 4800 + 1500; i < 24000; ++i) after = std::max(after, std::abs(L[static_cast<size_t>(i)]));
    CHECK(before > 0.1f);
    CHECK(after == 0.0f);
}

TEST_CASE("several instruments are summed to the stereo bus", "[engine]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(rig.load("B")));
    rig.send(noteOnAt("A", 0));
    std::vector<float> L1, R1;
    rig.render(2048, L1, R1);

    Rig rig2;
    REQUIRE(isOk(rig2.load("A")));
    REQUIRE(isOk(rig2.load("B")));
    rig2.send(noteOnAt("A", 0));
    rig2.send(noteOnAt("B", 0));
    std::vector<float> L2, R2;
    rig2.render(2048, L2, R2);

    for (size_t i = 100; i < 2048; ++i)
        REQUIRE(std::abs(L2[i] - 2.0f * L1[i]) < 1e-6f); // identical instruments: exactly double
}

TEST_CASE("anchor and position", "[engine]")
{
    Rig rig;
    std::vector<float> L, R;
    rig.render(1000, L, R);
    CHECK(rig.engine.position() == 1000);

    CHECK(rig.engine.anchor().speed == 0.0);
    rig.engine.setRunning(true);
    rig.render(300, L, R, 100); // blocks: ..., last block starts at 1200
    const auto a = rig.engine.anchor();
    CHECK(a.speed == 1.0);
    CHECK(a.position == 1200);
    CHECK(a.sampleRate == 48000.0);
    CHECK(a.hostNs > 0);
    CHECK(a.hostNs <= delta::Engine::hostNowNs());
}

TEST_CASE("FIFO overflow is reported as queue_full", "[engine][realtime]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));

    // The audio thread is not running, so nothing drains the FIFO (capacity 8192).
    auto batch = [&] {
        juce::String events = "[";
        for (int i = 0; i < 4096; ++i)
            events << (i ? "," : "") << R"({"at":100000,"type":"cc","channel":1,"controller":1,"value":1})";
        events << "]";
        return rig.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":)" + events + "}");
    };

    auto first = batch();
    REQUIRE(isOk(first));
    CHECK(static_cast<int>(first["accepted"]) == 4096);

    auto second = batch(); // fits only partially
    REQUIRE(isOk(second));
    const int accepted = static_cast<int>(second["accepted"]);
    CHECK(accepted > 0);
    CHECK(accepted < 4096);
    CHECK(second["results"][4095]["error"].toString() == "queue_full");
    CHECK(second["results"][0]["accepted"] == juce::var(true));

    auto third = batch(); // nothing fits at all
    CHECK_FALSE(isOk(third));
    CHECK(errCode(third) == "queue_full");

    CHECK(rig.engine.fifoOverflowCount() > 0);
    auto status = rig.send(R"({"id":1,"cmd":"engine.status"})");
    CHECK(static_cast<juce::int64>(status["counters"]["fifoOverflow"]) > 0);
}

TEST_CASE("pending buffer overflow is counted, not fatal", "[engine][realtime]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    auto flood = [&] {
        juce::String events = "[";
        for (int i = 0; i < 4000; ++i)
            events << (i ? "," : "") << R"({"at":1000000,"type":"cc","channel":1,"controller":1,"value":1})";
        events << "]";
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":)" + events + "}")));
    };
    std::vector<float> L, R;
    for (int round = 0; round < 4; ++round) // 16000 future events > pending capacity 8192
    {
        flood();
        rig.render(128, L, R);
    }
    CHECK(rig.engine.pendingOverflowCount() > 0);
    // policy: when the pending buffer is full, NEW events are dropped (and counted); the engine
    // keeps rendering and already-queued events are untouched.
    rig.render(1024, L, R);
    CHECK(rig.engine.position() == 4 * 128 + 1024);
}

TEST_CASE("events queued for an unloaded instrument never reach a later one", "[engine]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    REQUIRE(isOk(rig.send(noteOnAt("T", 5000))));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"instrument.unload","token":"T"})")));
    REQUIRE(isOk(rig.load("T"))); // same token, likely the same slot
    std::vector<float> L, R;
    rig.render(8000, L, R);
    CHECK(firstNonZero(L) == -1);
    CHECK(rig.engine.staleEventCount() >= 1);
}

TEST_CASE("the render path does not allocate", "[engine][realtime]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(rig.load("B")));

    std::vector<float> l(128), r(128);
    float* ch[2] = { l.data(), r.data() };
    for (int i = 0; i < 4; ++i) rig.engine.process(ch, 2, 128); // warm-up

    // Plenty of events: note ons/offs, cc, bends, more voices than the instrument has (stealing),
    // events in the past and in the future, and a block larger than the prepared size.
    juce::String events = "[";
    for (int i = 0; i < 200; ++i)
        events << (i ? "," : "") << R"({"at":)" << juce::String(512 + i * 3) << R"(,"type":"noteOn","channel":1,"note":)"
               << juce::String(40 + (i % 40)) << R"(,"velocity":90})";
    events << R"(,{"at":600,"type":"cc","channel":1,"controller":7,"value":64},{"at":610,"type":"pitchBend","channel":1,"value":9000},{"at":0,"type":"noteOff","channel":1,"note":40}])";
    for (auto* tok : { "A", "B" })
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":")" + juce::String(tok) + R"(","events":)" + events + "}")));

    {
        ScopedAllocTracking guard;
        for (int i = 0; i < 40; ++i)
            rig.engine.process(ch, 2, 128);
        std::vector<float>* none = nullptr; (void) none;
        CHECK(guard.count() == 0);
    }
    CHECK(rig.engine.position() > 4000);
    CHECK(firstNonZero(l) != -1);
}

TEST_CASE("latency probe measures live notes with non-negative segments", "[engine][latency]")
{
    Rig rig(48000.0, 128);
    REQUIRE(isOk(rig.load("T")));
    std::vector<float> L, R;
    rig.render(512, L, R);

    for (int k = 0; k < 5; ++k)
    {
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":[
            {"at":"now","type":"noteOn","channel":1,"note":60,"velocity":100}]})")));
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        rig.render(4800, L, R);
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":[
            {"at":"now","type":"noteOff","channel":1,"note":60}]})")));
        rig.render(9600, L, R); // release tail dies out (20 ms release) so the next note is measurable
    }

    auto r = rig.send(R"({"id":2,"cmd":"engine.latency"})");
    REQUIRE(isOk(r));
    CHECK(static_cast<int>(r["measured"]) == 5);
    for (auto* seg : { "receiveToEnqueue", "enqueueToRender", "renderToOnset", "total" })
    {
        CHECK(static_cast<int>(r["segments"][seg]["count"]) == 5);
        CHECK(static_cast<double>(r["segments"][seg]["medianMs"]) >= 0.0);
        CHECK(static_cast<double>(r["segments"][seg]["maxMs"]) >= static_cast<double>(r["segments"][seg]["p95Ms"]));
    }
    // 2 ms attack to -50 dBFS (sine at gain 0.5 * velocity): onset is within a few hundred microseconds of render.
    const double onset = static_cast<double>(r["segments"]["renderToOnset"]["medianMs"]);
    CHECK(onset < 1.0);
    CHECK(static_cast<double>(r["segments"]["total"]["maxMs"]) >= onset);
    CHECK(static_cast<int>(r["device"]["bufferSamples"]) == 128);
    CHECK(r["instruments"].getArray()->size() == 1);

    // reset clears
    CHECK(isOk(rig.send(R"({"id":3,"cmd":"engine.latency","reset":true})")));
    auto after = rig.send(R"({"id":4,"cmd":"engine.latency"})");
    CHECK(static_cast<int>(after["notes"]) == 0);
    CHECK(rig.send(R"({"id":5,"cmd":"engine.latency","reset":"x"})")["ok"] == juce::var(false));
}

TEST_CASE("latency probe marks a retriggered note as masked and stays allocation free", "[engine][latency][realtime]")
{
    Rig rig(48000.0, 128);
    REQUIRE(isOk(rig.load("T")));
    std::vector<float> l(128), r(128);
    float* ch[2] = { l.data(), r.data() };
    for (int i = 0; i < 4; ++i) rig.engine.process(ch, 2, 128);

    const juce::String two = R"({"id":1,"cmd":"events.schedule","token":"T","events":[
        {"at":"now","type":"noteOn","channel":1,"note":60,"velocity":100},
        {"at":"now","type":"noteOn","channel":1,"note":64,"velocity":100},
        {"at":"now","type":"cc","channel":1,"controller":7,"value":90}]})";
    REQUIRE(isOk(rig.send(two)));
    {
        ScopedAllocTracking guard;
        for (int i = 0; i < 60; ++i)
            rig.engine.process(ch, 2, 128);
        CHECK(guard.count() == 0);
    }
    REQUIRE(isOk(rig.send(two))); // while still sounding
    for (int i = 0; i < 4; ++i) rig.engine.process(ch, 2, 128);

    auto s = rig.send(R"({"id":2,"cmd":"engine.latency"})");
    CHECK(static_cast<int>(s["notes"]) == 4);
    CHECK(static_cast<int>(s["measured"]) == 1);
    CHECK(static_cast<int>(s["masked"]) == 3);
}

TEST_CASE("the render path does not allocate for oversized blocks", "[engine][realtime]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    std::vector<float> l(1000), r(1000);
    float* ch[2] = { l.data(), r.data() };
    rig.engine.process(ch, 2, 1000);
    REQUIRE(isOk(rig.send(noteOnAt("A", 1100))));
    ScopedAllocTracking guard;
    rig.engine.process(ch, 2, 1000);
    CHECK(guard.count() == 0);
}

TEST_CASE("load and unload while the audio thread renders", "[engine][realtime]")
{
    Rig rig;
    rig.engine.setRunning(true);
    std::atomic<bool> stop { false };
    std::thread audio([&] {
        std::vector<float> l(64), r(64);
        float* ch[2] = { l.data(), r.data() };
        while (!stop)
        {
            rig.engine.process(ch, 2, 64);
            std::this_thread::yield();
        }
    });

    for (int i = 0; i < 150; ++i)
    {
        REQUIRE(isOk(rig.load("T")));
        for (int k = 0; k < 5; ++k)
            rig.send(noteOnAt("T", rig.engine.position() + k * 10, 50 + k));
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"instrument.unload","token":"T"})")));
    }

    stop = true;
    audio.join();
    SUCCEED();
}

TEST_CASE("RenderClock advances the engine position at real-time pace", "[engine][clock]")
{
    Rig rig(48000.0, 128);
    delta::RenderClock clock(rig.engine, 128);
    clock.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    auto status = rig.send(R"({"id":1,"cmd":"engine.status"})");
    clock.stop();

    CHECK(status["running"] == juce::var(true));
    CHECK(static_cast<double>(status["anchor"]["speed"]) == 1.0);
    const auto pos = static_cast<juce::int64>(status["anchor"]["position"]);
    CHECK(pos > 48000 * 0.15);  // generous bounds: this is a timing sanity check only
    CHECK(pos < 48000 * 0.6);
    CHECK(rig.engine.isRunning() == false);
}

TEST_CASE("instrument.trim.set scales the output smoothly and is validated", "[engine][trim]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    rig.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":[{"at":"now","type":"noteOn","channel":1,"note":60}]})");
    std::vector<float> L, R;
    rig.render(9600, L, R);
    auto peakOf = [](const std::vector<float>& v, size_t a, size_t b) {
        float p = 0;
        for (size_t i = a; i < b && i < v.size(); ++i) p = std::max(p, std::abs(v[i]));
        return p;
    };
    const float before = peakOf(L, 8000, 9600);
    REQUIRE(before > 0.1f);

    L.clear(); R.clear();
    REQUIRE(isOk(rig.send(R"({"id":2,"cmd":"instrument.trim.set","token":"T","db":-6.0})")));
    rig.render(9600, L, R);
    const float after = peakOf(L, 8000, 9600);
    CHECK(after / before == Catch::Approx(0.5012f).margin(0.02f));
    // No step: the first samples after the command are close to the old level (ramped over one block).
    CHECK(std::abs(L[0]) > 0.0f);

    L.clear(); R.clear();
    REQUIRE(isOk(rig.send(R"({"id":3,"cmd":"instrument.trim.set","token":"T","db":0})")));
    rig.render(9600, L, R);
    CHECK(peakOf(L, 8000, 9600) == Catch::Approx(before).margin(0.01f));

    // Up to +24 dB (texture libraries seated in the hall need more than +12): +18 dB against -12 dB is a factor 31.6 (master
    // limiter off, so the float output may pass full scale).
    REQUIRE(isOk(rig.send(R"({"id":10,"cmd":"master.limiter.set","enabled":false})")));
    L.clear(); R.clear();
    REQUIRE(isOk(rig.send(R"({"id":7,"cmd":"instrument.trim.set","token":"T","db":-12})")));
    rig.render(9600, L, R);
    const float low = peakOf(L, 8000, 9600);
    L.clear(); R.clear();
    REQUIRE(isOk(rig.send(R"({"id":9,"cmd":"instrument.trim.set","token":"T","db":18})")));
    rig.render(9600, L, R);
    CHECK(peakOf(L, 8000, 9600) / low == Catch::Approx(31.62f).margin(1.0f));
    REQUIRE(isOk(rig.send(R"({"id":8,"cmd":"instrument.trim.set","token":"T","db":0})")));
    CHECK_FALSE(isOk(rig.send(R"({"id":4,"cmd":"instrument.trim.set","token":"T","db":30})")));
    CHECK_FALSE(isOk(rig.send(R"({"id":5,"cmd":"instrument.trim.set","token":"nope","db":0})")));
    CHECK_FALSE(isOk(rig.send(R"({"id":6,"cmd":"instrument.trim.set","token":"T"})")));
}
