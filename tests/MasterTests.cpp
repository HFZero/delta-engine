// Master output stage: gain, meters, clip counter, safety limiter, commands, persistence, templates.
#include "AllocCounter.h"
#include "Rig.h"
#include <catch2/catch_approx.hpp>
#include <chrono>
#include <cmath>
#include <random>
#include <thread>

using namespace dtest;
using delta::MasterBus;

namespace
{
struct Buf
{
    std::vector<float> l, r;
    explicit Buf(int n, float v = 0.0f) : l(static_cast<size_t>(n), v), r(static_cast<size_t>(n), v) {}
    float* const* ptrs() { p[0] = l.data(); p[1] = r.data(); return p; }
    float* p[2] {};
};

double dbOf(double lin) { return 20.0 * std::log10(lin); }

/** Runs `blocks` blocks of `n` samples of a constant through the bus, returns the last block. */
Buf runConstant(MasterBus& bus, float v, int blocks, int n = 128)
{
    Buf b(n);
    for (int i = 0; i < blocks; ++i)
    {
        std::fill(b.l.begin(), b.l.end(), v);
        std::fill(b.r.begin(), b.r.end(), v);
        bus.process(b.ptrs(), 2, 0, n);
    }
    return b;
}

float maxAbs(const std::vector<float>& v)
{
    float m = 0;
    for (float x : v) m = std::max(m, std::fabs(x));
    return m;
}
} // namespace

TEST_CASE("master: gain is applied and smoothed per block", "[master]")
{
    MasterBus bus;
    bus.setLimiter(false, -0.3f);
    bus.setGainDb(-6.0206f);
    Buf first(128, 1.0f);
    bus.process(first.ptrs(), 2, 0, 128);
    // ramps from unity: the first sample is almost untouched, the last has reached the target
    CHECK(first.l[0] > 0.99f);
    CHECK(first.l[127] == Catch::Approx(0.5f).margin(1e-3));
    for (size_t i = 1; i < 128; ++i)
        CHECK(first.l[i] <= first.l[i - 1]); // monotonic, no zipper
    const auto b = runConstant(bus, 0.8f, 2);
    CHECK(b.l[64] == Catch::Approx(0.4f).margin(1e-3));
    CHECK(b.r[64] == Catch::Approx(0.4f).margin(1e-3));

    bus.setGainDb(12.0f);
    const auto c = runConstant(bus, 0.1f, 3);
    CHECK(c.l[0] == Catch::Approx(0.1f * 3.981f).margin(1e-3));

    bus.setGainDb(-std::numeric_limits<float>::infinity());
    const auto d = runConstant(bus, 0.5f, 3);
    CHECK(maxAbs(d.l) == 0.0f);

    bus.setGainDb(0.0f);
    const auto e = runConstant(bus, 0.25f, 3);
    CHECK(e.l[10] == 0.25f);
}

TEST_CASE("master: meter reports peak and RMS per channel, since the last reset", "[master][meter]")
{
    MasterBus bus;
    bus.setLimiter(false, -0.3f);
    Buf b(128);
    for (int i = 0; i < 128; ++i)
    {
        b.l[static_cast<size_t>(i)] = 0.5f;               // DC 0.5: peak = rms = -6.02 dBFS
        b.r[static_cast<size_t>(i)] = (i % 2 ? 0.25f : -0.25f); // +-0.25: peak = rms = -12.04 dBFS
    }
    bus.process(b.ptrs(), 2, 0, 128);
    auto m = bus.read(false);
    REQUIRE(m.channels == 2);
    CHECK(m.peakDb[0] == Catch::Approx(dbOf(0.5)).margin(0.01));
    CHECK(m.rmsDb[0] == Catch::Approx(dbOf(0.5)).margin(0.01));
    CHECK(m.peakDb[1] == Catch::Approx(dbOf(0.25)).margin(0.01));
    CHECK(m.rmsDb[1] == Catch::Approx(dbOf(0.25)).margin(0.01));
    CHECK(m.clips == 0);

    // a read without reset does not clear; the peak is held, the RMS averages over the interval
    Buf quiet(128, 0.0f);
    bus.process(quiet.ptrs(), 2, 0, 128);
    m = bus.read(false);
    CHECK(m.peakDb[0] == Catch::Approx(dbOf(0.5)).margin(0.01));
    CHECK(m.rmsDb[0] == Catch::Approx(dbOf(0.5) - 3.01).margin(0.02));

    m = bus.read(true); // returns the values and clears them
    CHECK(m.peakDb[0] == Catch::Approx(dbOf(0.5)).margin(0.01));
    m = bus.read(false);
    CHECK(m.peakDb[0] == -150.0f);
    CHECK(m.rmsDb[1] == -150.0f);
    CHECK(m.limiterGrMaxDb == 0.0f);

    // the "meter" topic window is independent of the command's resets
    bus.process(b.ptrs(), 2, 0, 128);
    bus.read(true);
    const auto w = bus.takeWindow();
    CHECK(w.peakDb[0] > -7.0f);
    CHECK(bus.takeWindow().peakDb[0] == -150.0f);
}

TEST_CASE("master: clip counter counts samples above 0 dBFS before the limiter", "[master][meter]")
{
    MasterBus bus;
    bus.setLimiter(true, -0.3f);
    Buf b(128, 0.5f);
    b.l[3] = 1.5f; b.l[4] = -2.0f; b.r[10] = 1.0001f; b.r[11] = 1.0f; // 1.0 is not above 0 dBFS
    bus.process(b.ptrs(), 2, 0, 128);
    auto m = bus.read(false);
    CHECK(m.clips == 3);
    CHECK(m.limiterGrMaxDb > 5.0f); // the -2.0 sample needed ~6.3 dB
    CHECK(bus.takeWindow().clips == 3);
    bus.process(b.ptrs(), 2, 0, 128); // b was limited in place: nothing left above 0 dBFS
    CHECK(bus.read(false).clips == 3);
    CHECK(bus.read(true).clips == 3);
    CHECK(bus.read(false).clips == 0);

    // gain can push a signal over 0 dBFS: that counts too
    bus.setGainDb(6.0f);
    runConstant(bus, 0.9f, 4);
    CHECK(bus.read(false).clips > 0);
}

TEST_CASE("master: the limiter never lets a peak above the ceiling and leaves quiet signals alone", "[master][limiter]")
{
    for (float ceilingDb : { -0.3f, -3.0f, -12.0f })
    {
        MasterBus bus;
        bus.prepare(48000.0);
        bus.setLimiter(true, ceilingDb);
        const float ceil = std::pow(10.0f, ceilingDb / 20.0f);
        std::mt19937 rng(7);
        std::uniform_real_distribution<float> d(-1.0f, 1.0f);
        float peak = 0;
        for (int blk = 0; blk < 400; ++blk)
        {
            Buf b(128);
            const float amp = blk % 5 == 0 ? 0.01f : (blk % 5 == 1 ? 8.0f : 1.7f); // quiet, very hot, hot
            for (size_t i = 0; i < 128; ++i) { b.l[i] = amp * d(rng); b.r[i] = amp * d(rng); }
            bus.process(b.ptrs(), 2, 0, 128);
            peak = std::max({ peak, maxAbs(b.l), maxAbs(b.r) });
        }
        CHECK(peak <= ceil);
        CHECK(peak > ceil * 0.9f); // it limits, it does not mute
        CHECK(bus.read(false).limiterGrMaxDb > 10.0f);
    }

    // below the ceiling, with the gain recovered, the signal is bit-exact
    MasterBus bus;
    bus.setLimiter(true, -0.3f);
    Buf quiet(256, 0.3f);
    bus.process(quiet.ptrs(), 2, 0, 256);
    CHECK(maxAbs(quiet.l) == 0.3f);
    CHECK(bus.read(false).limiterGrMaxDb == 0.0f);

    // zero latency: a sample over the ceiling is limited in the very same sample; nothing is delayed
    Buf impulse(64, 0.0f);
    impulse.l[5] = 2.0f;
    bus.process(impulse.ptrs(), 2, 0, 64);
    CHECK(impulse.l[5] == Catch::Approx(std::pow(10.0f, -0.3f / 20.0f)).margin(1e-6));
    CHECK(impulse.l[4] == 0.0f);
    // fast release (50 ms time constant): after 1 s the gain is back at unity
    Buf after(48000, 0.5f);
    bus.process(after.ptrs(), 2, 0, 48000);
    CHECK(after.l[47999] == 0.5f);
    CHECK(after.l[2400] > 0.4f);  // already recovering within one time constant

    // limiter off: nothing is touched
    bus.setLimiter(false, -0.3f);
    Buf hot(64, 3.0f);
    bus.process(hot.ptrs(), 2, 0, 64);
    CHECK(hot.l[10] == 3.0f);
}

TEST_CASE("master: non-finite samples never reach the output while the limiter is on", "[master][limiter]")
{
    MasterBus bus;
    Buf b(64, 0.2f);
    b.l[7] = std::numeric_limits<float>::quiet_NaN();
    b.r[9] = std::numeric_limits<float>::infinity();
    bus.process(b.ptrs(), 2, 0, 64);
    CHECK(std::isfinite(b.l[7]));
    CHECK(std::isfinite(b.r[9]));
    CHECK(b.l[8] == 0.2f);
}

TEST_CASE("master: engine output goes through gain, meter and limiter", "[master][engine]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    auto play = [&] {
        const auto at = rig.engine.position() + 128;
        REQUIRE(isOk(rig.send(juce::String(R"({"id":1,"cmd":"events.schedule","token":"A","events":[{"at":)") + juce::String(at)
                              + R"(,"type":"noteOn","channel":1,"note":69,"velocity":127}]})")));
    };
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.limiter.set","enabled":false})")));
    play();
    std::vector<float> L, R;
    rig.render(6000, L, R);
    const float base = maxAbs(L);
    REQUIRE(base > 0.01f);
    CHECK(rig.send(R"({"id":1,"cmd":"master.meter"})")["peakDb"][0].operator double() == Catch::Approx(dbOf(base)).margin(0.1));

    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.gain.set","db":-6.0206})")));
    L.clear(); R.clear();
    rig.render(6000, L, R);
    L.erase(L.begin(), L.begin() + 256); // the first block ramps from the old gain
    CHECK(maxAbs(L) == Catch::Approx(base * 0.5f).margin(base * 0.02f));

    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.gain.set","db":24})")));
    L.clear(); R.clear();
    rig.render(6000, L, R, 256);
    const float loud = maxAbs(L);
    CHECK(loud > 1.0f);
    CHECK(rig.send(R"({"id":1,"cmd":"master.meter"})")["clipCount"].operator juce::int64() > 0);
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.limiter.set","enabled":true,"ceilingDb":-6})")));
    L.clear(); R.clear();
    rig.render(6000, L, R, 256);
    CHECK(maxAbs(L) <= std::pow(10.0f, -6.0f / 20.0f));
    CHECK(maxAbs(L) > 0.4f);
    CHECK(static_cast<double>(rig.send(R"({"id":1,"cmd":"engine.status"})")["master"]["limiter"]["grMaxDb"]) > 1.0);
}

TEST_CASE("master: the render path does not allocate (gain ramps, limiter, meters, reads)", "[master][realtime]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.gain.set","db":18})")));
    juce::String events = "[";
    for (int i = 0; i < 100; ++i)
        events << (i ? "," : "") << R"({"at":)" << juce::String(rig.engine.position() + 300 + i * 5) << R"(,"type":"noteOn","channel":1,"note":)"
               << juce::String(40 + (i % 30)) << R"(,"velocity":120})";
    events << "]";
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":"A","events":)" + events + "}")));
    std::vector<float> l(512), r(512);
    float* ch[2] = { l.data(), r.data() };
    for (int i = 0; i < 4; ++i)
        rig.engine.process(ch, 2, 128);
    {
        ScopedAllocTracking guard;
        for (int i = 0; i < 30; ++i)
        {
            rig.engine.master().setGainDb(static_cast<float>(i % 7) * 3.0f - 6.0f); // ramps
            rig.engine.process(ch, 2, 128);
            (void) rig.engine.master().read(i % 3 == 0);
            (void) rig.engine.master().takeWindow();
        }
        for (int n : { 1, 7, 64, 333, 512 })
            rig.engine.process(ch, 2, n);
        CHECK(guard.count() == 0);
    }
    CHECK(rig.engine.master().read(false).clips > 0);
}

TEST_CASE("master: commands and validation", "[master]")
{
    Rig rig;
    auto st = rig.send(R"({"id":1,"cmd":"engine.status"})");
    CHECK(static_cast<bool>(st["master"]["limiter"]["enabled"])); // on by default
    CHECK(static_cast<double>(st["master"]["limiter"]["ceilingDb"]) == Catch::Approx(-0.3).margin(1e-6));
    CHECK(static_cast<int>(st["master"]["limiter"]["latencySamples"]) == 0);
    CHECK(static_cast<double>(st["master"]["gainDb"]) == 0.0);

    CHECK(errCode(rig.send(R"({"id":1,"cmd":"master.gain.set"})")) == "missing_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"master.gain.set","db":30})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"master.gain.set","db":-101})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"master.gain.set","db":"loud"})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"master.limiter.set"})")) == "missing_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"master.limiter.set","enabled":true,"ceilingDb":3})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"master.nope"})")) == "unknown_command");

    auto r = rig.send(R"({"id":1,"cmd":"master.gain.set","db":"-inf"})");
    REQUIRE(isOk(r));
    CHECK(static_cast<bool>(r["muted"]));
    CHECK(r["gainDb"].isVoid());
    r = rig.send(R"({"id":1,"cmd":"master.gain.set","db":null})");
    CHECK(static_cast<bool>(r["muted"]));
    r = rig.send(R"({"id":1,"cmd":"master.gain.set","db":-3.5})");
    CHECK_FALSE(static_cast<bool>(r["muted"]));
    CHECK(static_cast<double>(r["gainDb"]) == -3.5);
    r = rig.send(R"({"id":1,"cmd":"master.limiter.set","enabled":true,"ceilingDb":-1})");
    CHECK(static_cast<double>(r["limiter"]["ceilingDb"]) == -1.0);
    r = rig.send(R"({"id":1,"cmd":"master.limiter.set","enabled":false})"); // ceiling kept
    CHECK_FALSE(static_cast<bool>(r["limiter"]["enabled"]));
    CHECK(static_cast<double>(r["limiter"]["ceilingDb"]) == -1.0);

    auto m = rig.send(R"({"id":1,"cmd":"master.meter","reset":true})");
    REQUIRE(isOk(m));
    CHECK(static_cast<int>(m["channels"]) == 2);
    CHECK(m["peakDb"].size() == 2);
}

TEST_CASE("master: settings survive a restart and travel in templates", "[master][state][template]")
{
    TempDir keep;
    const auto stateDir = keep.dir.getChildFile("state");
    {
        Rig rig(48000.0, 128, nullptr, stateDir);
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.gain.set","db":-4})")));
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.limiter.set","enabled":true,"ceilingDb":-2})")));
        REQUIRE(isOk(rig.load("T")));
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"template.save","name":"m"})")));
        const auto file = juce::JSON::parse(rig.templates.fileFor("m").loadFileAsString());
        CHECK(static_cast<double>(file["master"]["gainDb"]) == -4.0);
        CHECK(static_cast<double>(file["master"]["limiter"]["ceilingDb"]) == -2.0);
    }
    CHECK(stateDir.getChildFile("master.json").existsAsFile());
    Rig rig(48000.0, 128, nullptr, stateDir);
    CHECK(rig.master.restore().isEmpty());
    auto st = rig.send(R"({"id":1,"cmd":"engine.status"})")["master"];
    CHECK(static_cast<double>(st["gainDb"]) == -4.0);
    CHECK(static_cast<double>(st["limiter"]["ceilingDb"]) == -2.0);
    const auto b = runConstant(rig.engine.master(), 0.5f, 3);
    CHECK(b.l[100] == Catch::Approx(0.5f * std::pow(10.0f, -4.0f / 20.0f)).margin(1e-3));

    // wreck, then load the template
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.gain.set","db":0})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.limiter.set","enabled":false,"ceilingDb":-0.3})")));
    auto l = rig.send(R"({"id":1,"cmd":"template.load","name":"m"})");
    REQUIRE(isOk(l));
    for (int i = 0; i < 500; ++i)
    {
        auto s = rig.send(R"({"id":1,"cmd":"template.status","jobId":")" + l["jobId"].toString() + R"("})");
        if (s["state"].toString() == "done")
        {
            CHECK(s["master"].toString() == "applied");
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    st = rig.send(R"({"id":1,"cmd":"engine.status"})")["master"];
    CHECK(static_cast<double>(st["gainDb"]) == -4.0);
    CHECK(static_cast<bool>(st["limiter"]["enabled"]));
    CHECK(static_cast<double>(st["limiter"]["ceilingDb"]) == -2.0);
}

TEST_CASE("master: a damaged state file is reported, defaults stay", "[master][state]")
{
    TempDir keep;
    const auto stateDir = keep.dir.getChildFile("state");
    stateDir.createDirectory();
    stateDir.getChildFile("master.json").replaceWithText("{ not json");
    Rig rig(48000.0, 128, nullptr, stateDir);
    CHECK(rig.master.restore().isNotEmpty());
    CHECK(static_cast<bool>(rig.send(R"({"id":1,"cmd":"engine.status"})")["master"]["limiter"]["enabled"]));
}

namespace
{
struct MeterSink final : delta::EventSink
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
    size_t count() { std::lock_guard<std::mutex> l(m); return events.size(); }
};
} // namespace

TEST_CASE("master: the meter topic emits about 10 events per second", "[master][meter][events]")
{
    Rig rig;
    auto sink = std::make_shared<MeterSink>();
    auto r = juce::JSON::parse(rig.dispatcher.handleLine(R"({"id":1,"cmd":"engine.subscribe","topics":["meter"]})", sink).replyLine);
    REQUIRE(isOk(r));
    CHECK(r["topics"][0].toString() == "meter");
    Buf b(128, 0.5f);
    std::this_thread::sleep_for(std::chrono::milliseconds(1050));
    rig.engine.master().process(b.ptrs(), 2, 0, 128);
    const auto n = sink->count();
    CHECK(n >= 6);
    CHECK(n <= 14);
    std::lock_guard<std::mutex> l(sink->m);
    REQUIRE_FALSE(sink->events.empty());
    CHECK(sink->events[0]["event"].toString() == "meter");
    CHECK(sink->events[0]["peakDb"].size() == 2);
    CHECK(sink->events[0].hasProperty("clipCount"));
}
