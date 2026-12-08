// Plugin sleep: a quiet instrument with no held notes and no MIDI is not rendered; the first event wakes it in the same
// block. A performer part (mix-group follower) is not woken by controllers: they are replayed ahead of the waking event.
// Any other instrument is woken by controllers too (docs/PLUGIN_SLEEP.md).
#include "AllocCounter.h"
#include "Rig.h"
#include <cmath>

using namespace dtest;

namespace
{
juce::var sched(Rig& rig, const juce::String& token, const juce::String& events)
{
    return rig.send(R"({"id":1,"cmd":"events.schedule","token":")" + token + R"(","events":)" + events + "}");
}

juce::var sleepSet(Rig& rig, const juce::String& fields)
{
    return rig.send(R"({"id":1,"cmd":"engine.sleep.set")" + (fields.isEmpty() ? juce::String() : "," + fields) + "}");
}

int sleepingNow(Rig& rig) { return static_cast<int>(rig.send(R"({"id":1,"cmd":"engine.status"})")["sleep"]["sleeping"]); }

float peak(const std::vector<float>& v, size_t from, size_t to)
{
    float p = 0.0f;
    for (size_t i = from; i < std::min(to, v.size()); ++i)
        p = std::max(p, std::abs(v[i]));
    return p;
}

/** Note, release, long silence, controllers + bend while silent, then a second note in the middle of a block. */
const char* phrase = R"([
    {"at":0,"type":"noteOn","channel":1,"note":60,"velocity":100},
    {"at":2000,"type":"noteOff","channel":1,"note":60},
    {"at":20000,"type":"cc","channel":1,"controller":11,"value":40},
    {"at":21000,"type":"cc","channel":1,"controller":7,"value":90},
    {"at":22000,"type":"pitchBend","channel":1,"value":12000},
    {"at":23000,"type":"cc","channel":1,"controller":11,"value":70},
    {"at":30037,"type":"noteOn","channel":1,"note":64,"velocity":80},
    {"at":36000,"type":"noteOff","channel":1,"note":64}])";
} // namespace

TEST_CASE("sleep: defaults and engine.sleep.set", "[engine][sleep]")
{
    Rig rig;
    auto st = rig.send(R"({"id":1,"cmd":"engine.status"})")["sleep"];
    CHECK(static_cast<bool>(st["enabled"]));
    CHECK(static_cast<double>(st["thresholdDb"]) == -90.0);
    CHECK(static_cast<int>(st["holdMs"]) == 1000);
    CHECK(static_cast<int>(st["sleeping"]) == 0);

    auto r = sleepSet(rig, R"("holdMs":250,"thresholdDb":-80)");
    REQUIRE(isOk(r));
    CHECK(static_cast<int>(r["holdMs"]) == 250);
    CHECK(static_cast<double>(r["thresholdDb"]) == -80.0);
    CHECK(static_cast<bool>(r["enabled"])); // untouched field kept
    CHECK(errCode(sleepSet(rig, R"("thresholdDb":3)")) == "invalid_field");
    CHECK(errCode(sleepSet(rig, R"("holdMs":-1)")) == "invalid_field");
    CHECK(errCode(sleepSet(rig, R"("enabled":"yes")")) == "invalid_field");
}

TEST_CASE("sleep: a silent instrument falls asleep after the hold time, not before", "[engine][sleep]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(sleepSet(rig, R"("holdMs":100)"))); // 4800 samples at 48 kHz
    std::vector<float> L, R;
    rig.render(128 * 37, L, R); // 4736 quiet samples: not yet
    CHECK(sleepingNow(rig) == 0);
    rig.render(128, L, R);
    CHECK(sleepingNow(rig) == 1);
    CHECK(static_cast<int>(rig.send(R"({"id":1,"cmd":"engine.status"})")["sleep"]["instruments"]) == 1);
    CHECK(firstNonZero(L) == -1);
}

TEST_CASE("sleep: the release tail is rendered before the instrument sleeps", "[engine][sleep]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(sleepSet(rig, R"("holdMs":10)"))); // 480 samples: shorter than the 20 ms (960 samples) release
    REQUIRE(isOk(sched(rig, "A", R"([{"at":0,"type":"noteOn","channel":1,"note":69,"velocity":127},
                                      {"at":4800,"type":"noteOff","channel":1,"note":69}])")));
    std::vector<float> L, R;
    rig.render(4800 + 640, L, R);
    CHECK(sleepingNow(rig) == 0);
    CHECK(peak(L, 4800 + 512, 4800 + 640) > 0.0f); // still releasing
    rig.render(4800, L, R);
    CHECK(sleepingNow(rig) == 1);

    // The tail is the same as with sleep off.
    Rig ref;
    REQUIRE(isOk(ref.load("A")));
    REQUIRE(isOk(sleepSet(ref, R"("enabled":false)")));
    REQUIRE(isOk(sched(ref, "A", R"([{"at":0,"type":"noteOn","channel":1,"note":69,"velocity":127},
                                      {"at":4800,"type":"noteOff","channel":1,"note":69}])")));
    std::vector<float> L2, R2;
    ref.render(static_cast<int>(L.size()), L2, R2);
    CHECK(L == L2);
}

TEST_CASE("sleep: a held note keeps the instrument awake even when its output is silent", "[engine][sleep]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(sleepSet(rig, R"("holdMs":10)")));
    // CC11 = 0: the note is held but silent (a modelled instrument before its expression rises).
    REQUIRE(isOk(sched(rig, "A", R"([{"at":0,"type":"cc","channel":1,"controller":11,"value":0},
                                      {"at":0,"type":"noteOn","channel":1,"note":60,"velocity":100},
                                      {"at":9600,"type":"cc","channel":1,"controller":11,"value":100}])")));
    std::vector<float> L, R;
    rig.render(9600, L, R);
    CHECK(peak(L, 0, 9600) == 0.0f);
    CHECK(sleepingNow(rig) == 0);
    rig.render(1024, L, R);
    CHECK(firstNonZero(L) == 9600); // the expression rise is heard at once
}

TEST_CASE("sleep: wake-up is sample-accurate and loses no events (same output as with sleep off)", "[engine][sleep]")
{
    // follower = true: "A" is a performer part (mix-group follower of the silent "L"), so its controllers are deferred.
    auto renderWith = [](bool sleepOn, int block, bool follower) {
        Rig rig;
        REQUIRE(isOk(rig.load("L"))); // slot 0
        REQUIRE(isOk(rig.load("A"))); // slot 1
        if (follower)
            rig.engine.setMixInto(1, 0);
        REQUIRE(isOk(sleepSet(rig, sleepOn ? R"("holdMs":50)" : R"("enabled":false)")));
        REQUIRE(isOk(sched(rig, "A", phrase)));
        std::vector<float> L, R;
        rig.render(40000, L, R, block);
        return std::make_pair(L, rig.engine.wakeCount());
    };
    const auto ref = renderWith(false, 128, false);
    CHECK(ref.second == 0);
    CHECK(renderWith(false, 128, true).first == ref.first);
    for (bool follower : { false, true })
        for (int block : { 128, 37, 64, 512 })
        {
            DYNAMIC_SECTION((follower ? "part" : "standalone") << ", block " << block)
            {
                const auto got = renderWith(true, block, follower);
                CHECK(got.second == (follower ? 1u : 2u)); // standalone: also woken by the first controller (the rest fall in its hold time)
                CHECK(got.first == ref.first);
            }
        }
    // The second note starts exactly on its sample and carries the CC11 / CC7 / bend sent while it was silent.
    size_t first = 0;
    for (size_t i = 30000; i < ref.first.size(); ++i)
        if (ref.first[i] != 0.0f) { first = i; break; }
    CHECK(first == 30037);
}

TEST_CASE("sleep: a controller wakes a standalone instrument at once", "[engine][sleep]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(sleepSet(rig, R"("holdMs":10)")));
    std::vector<float> L, R;
    rig.render(4096, L, R);
    REQUIRE(sleepingNow(rig) == 1);
    REQUIRE(isOk(sched(rig, "A", R"([{"at":4500,"type":"cc","channel":1,"controller":11,"value":0}])")));
    rig.render(512, L, R);
    CHECK(rig.engine.wakeCount() == 1);
    CHECK(sleepingNow(rig) == 0);
    rig.render(1024, L, R);
    CHECK(sleepingNow(rig) == 1); // and sleeps again after the hold time
}

TEST_CASE("sleep: a part's controllers sent while asleep are replayed before the waking note (CC11 before the note)", "[engine][sleep]")
{
    // The part needs CC11 before the note: a note at the very start of a block must already see CC11 = 0 (silent) when the
    // composer sent it while the part slept.
    Rig rig;
    REQUIRE(isOk(rig.load("L"))); // slot 0, leader (stays silent)
    REQUIRE(isOk(rig.load("A"))); // slot 1, part
    rig.engine.setMixInto(1, 0);
    REQUIRE(isOk(sleepSet(rig, R"("holdMs":10)")));
    std::vector<float> L, R;
    rig.render(4096, L, R);
    REQUIRE(sleepingNow(rig) == 2);
    REQUIRE(isOk(sched(rig, "A", R"([{"at":4500,"type":"cc","channel":1,"controller":11,"value":0}])")));
    rig.render(1024, L, R);
    CHECK(sleepingNow(rig) == 2); // a controller alone does not wake a part
    REQUIRE(isOk(sched(rig, "A", R"([{"at":6144,"type":"noteOn","channel":1,"note":60,"velocity":100},
                                      {"at":7000,"type":"cc","channel":1,"controller":11,"value":127}])")));
    rig.render(2048, L, R);
    CHECK(sleepingNow(rig) == 1);
    CHECK(firstNonZero(L) == 7000); // silent until CC11 rises: the deferred CC11 = 0 came first
    CHECK(rig.engine.wakeCount() == 1);
}

TEST_CASE("sleep: channel-mode messages and parameter events wake the instrument", "[engine][sleep]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(sleepSet(rig, R"("holdMs":10)")));
    std::vector<float> L, R;
    rig.render(2048, L, R);
    REQUIRE(sleepingNow(rig) == 1);
    REQUIRE(isOk(sched(rig, "A", R"([{"at":2100,"type":"cc","channel":1,"controller":123,"value":0}])")));
    rig.render(128, L, R);
    CHECK(sleepingNow(rig) == 0);
    CHECK(rig.engine.wakeCount() == 1);
}

TEST_CASE("sleep: switching it off wakes every instrument and replays deferred controllers", "[engine][sleep]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(rig.load("B")));
    rig.engine.setMixInto(0, 1); // A is a part of B: its controllers are deferred while it sleeps
    REQUIRE(isOk(sleepSet(rig, R"("holdMs":10)")));
    std::vector<float> L, R;
    rig.render(2048, L, R);
    REQUIRE(sleepingNow(rig) == 2);
    REQUIRE(isOk(sched(rig, "A", R"([{"at":2100,"type":"cc","channel":1,"controller":11,"value":0}])")));
    rig.render(256, L, R);
    REQUIRE(sleepingNow(rig) == 2);
    REQUIRE(isOk(sleepSet(rig, R"("enabled":false)")));
    rig.render(128, L, R);
    CHECK(sleepingNow(rig) == 0);
    REQUIRE(isOk(sched(rig, "A", R"([{"at":"now","type":"noteOn","channel":1,"note":60,"velocity":100}])")));
    rig.render(1024, L, R);
    CHECK(peak(L, 2048 + 256 + 128, L.size()) == 0.0f); // CC11 = 0 reached the plugin
    CHECK(rig.engine.wakeCount() == 2);
}

TEST_CASE("sleep: sleeping, deferring, replaying and waking do not allocate", "[engine][sleep][realtime]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(rig.load("B")));
    rig.engine.setMixInto(0, 1); // A is a part of B: the whole controller set below is deferred and replayed
    REQUIRE(isOk(sleepSet(rig, R"("holdMs":5)")));
    std::vector<float> l(128), r(128);
    float* ch[2] = { l.data(), r.data() };
    for (int i = 0; i < 4; ++i) rig.engine.process(ch, 2, 128); // warm-up

    // Every channel and controller while asleep (the largest possible replay), then a note.
    juce::String events = "[";
    int k = 0;
    for (int c = 1; c <= 16; ++c)
    {
        for (int cc = 0; cc < 120; ++cc)
            events << (k++ ? "," : "") << R"({"at":1024,"type":"cc","channel":)" << c << R"(,"controller":)" << cc << R"(,"value":64})";
        events << R"(,{"at":1024,"type":"pitchBend","channel":)" << c << R"(,"value":9000})";
    }
    events << R"(,{"at":2048,"type":"noteOn","channel":1,"note":60,"velocity":90},{"at":3000,"type":"noteOff","channel":1,"note":60}])";
    REQUIRE(isOk(sched(rig, "A", events)));
    REQUIRE(isOk(sched(rig, "B", R"([{"at":2100,"type":"noteOn","channel":2,"note":62,"velocity":90},{"at":2200,"type":"noteOff","channel":2,"note":62}])")));
    {
        ScopedAllocTracking guard;
        for (int i = 0; i < 80; ++i)
            rig.engine.process(ch, 2, 128);
        CHECK(guard.count() == 0);
    }
    CHECK(rig.engine.wakeCount() == 2);
    CHECK(rig.engine.sleepCount() >= 4); // both slept, woke and slept again
    CHECK(sleepingNow(rig) == 2);
}
