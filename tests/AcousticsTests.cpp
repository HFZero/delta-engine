// DELTA Acoustics in the engine output. The functional tests need the library (DELTA_WITH_ACOUSTICS); without it only the
// "unavailable" behaviour is tested.
#include "AllocCounter.h"
#include "Rig.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <random>
#include <thread>

using namespace dtest;

#if DELTA_WITH_ACOUSTICS
namespace
{
/** Plays a 100 ms note on `token` 256 samples after the current position and renders `total` samples (block-aligned start). */
std::vector<float> playNote(Rig& rig, const char* token, int total, int note = 60, int block = 128)
{
    const auto at = rig.engine.position() + 256;
    const auto on = juce::String(R"({"id":1,"cmd":"events.schedule","token":")") + token + R"(","events":[{"at":)" + juce::String(at)
                    + R"(,"type":"noteOn","channel":1,"note":)" + juce::String(note) + R"(,"velocity":100},{"at":)" + juce::String(at + 4800)
                    + R"(,"type":"noteOff","channel":1,"note":)" + juce::String(note) + "}]}";
    REQUIRE(isOk(rig.send(on)));
    std::vector<float> L, R;
    rig.render(total, L, R, block);
    return L;
}

double rms(const std::vector<float>& v, size_t from, size_t to)
{
    double s = 0;
    for (size_t i = from; i < to && i < v.size(); ++i)
        s += static_cast<double>(v[i]) * v[i];
    return std::sqrt(s / static_cast<double>(std::max<size_t>(1, to - from)));
}

double maxDiff(const std::vector<float>& a, const std::vector<float>& b)
{
    double m = 0;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        m = std::max(m, static_cast<double>(std::abs(a[i] - b[i])));
    return m;
}
} // namespace
#endif

#if !DELTA_WITH_ACOUSTICS

TEST_CASE("acoustics commands report unavailable when the library is not built in", "[acoustics]")
{
    Rig rig;
    auto s = rig.send(R"({"id":1,"cmd":"acoustics.status"})");
    REQUIRE(isOk(s));
    CHECK_FALSE(static_cast<bool>(s["available"]));
    CHECK_FALSE(static_cast<bool>(s["enabled"]));
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.enable"})")) == "acoustics_unavailable");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","position":"cellos"})")) == "acoustics_unavailable");
    CHECK_FALSE(static_cast<bool>(rig.send(R"({"id":1,"cmd":"engine.status"})")["acoustics"]["available"]));
}

#else

namespace
{
const char* enableCmd = R"({"id":1,"cmd":"acoustics.enable"})";
const char* cellos = R"({"id":1,"cmd":"acoustics.source.set","token":"T","position":"cellos"})";

/** Renders silence until the audio thread has taken over the first scene of every source (moves stop being pending). */
void settle(Rig& rig, int blocks = 40)
{
    std::vector<float> L, R;
    for (int i = 0; i < 20; ++i)
    {
        rig.render(128 * blocks / 20, L, R);
        rig.acoustics.reconcile();
    }
}
} // namespace

TEST_CASE("acoustics: enabling changes the output and leaves a tail, disabling returns to dry", "[acoustics]")
{
    std::vector<float> dry;
    {
        Rig rig;
        REQUIRE(isOk(rig.load("T")));
        dry = playNote(rig, "T", 48000);
    }
    REQUIRE(rms(dry, 0, 4000) > 0.01);
    CHECK(rms(dry, 12000, 48000) == 0.0); // dry: nothing after note off + release

    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    auto st = rig.send(enableCmd);
    REQUIRE(isOk(st));
    CHECK(static_cast<bool>(st["enabled"]));
    REQUIRE(isOk(rig.send(cellos)));
    CHECK(static_cast<bool>(rig.send(R"({"id":1,"cmd":"acoustics.status"})")["sources"][0]["attached"]));
    settle(rig);

    const auto wet = playNote(rig, "T", 48000);
    CHECK(maxDiff(dry, wet) > 1e-3);
    CHECK(rms(wet, 0, 4000) > 1e-4);
    CHECK(rms(wet, 12000, 36000) > 1e-6); // reverb tail long after the dry note has died
    for (float v : wet)
        REQUIRE(std::isfinite(v));
    CHECK(rig.engine.acousticsLoad() > 0.0f);

    auto es = rig.send(R"({"id":1,"cmd":"engine.status"})");
    CHECK(static_cast<bool>(es["acoustics"]["enabled"]));
    CHECK(static_cast<int>(es["acoustics"]["sources"]) == 1);

    // Disabled: exactly the dry signal again (allow the old tail to finish first: it is gone with the object).
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.disable"})")));
    CHECK_FALSE(static_cast<bool>(rig.send(R"({"id":1,"cmd":"acoustics.status"})")["enabled"]));
    const auto again = playNote(rig, "T", 48000);
    CHECK(maxDiff(dry, again) == 0.0);
    CHECK(rig.engine.acousticsLoad() == 0.0f);
}

TEST_CASE("acoustics: instruments that are not sources stay dry", "[acoustics]")
{
    std::vector<float> dry;
    {
        Rig rig;
        REQUIRE(isOk(rig.load("D")));
        dry = playNote(rig, "D", 8000);
    }
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    REQUIRE(isOk(rig.load("D")));
    REQUIRE(isOk(rig.send(enableCmd)));
    REQUIRE(isOk(rig.send(cellos)));
    settle(rig);
    // D is not a source: its dry signal reaches the master unchanged (T is silent here, only its late field rings: nothing yet).
    const auto out = playNote(rig, "D", 8000);
    CHECK(maxDiff(dry, out) == 0.0);
}

TEST_CASE("acoustics: the render path does not allocate with acoustics enabled", "[acoustics][realtime]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(rig.load("B")));
    REQUIRE(isOk(rig.load("C"))); // stays dry
    REQUIRE(isOk(rig.send(enableCmd)));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"A","position":"cellos"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"B","x":10,"y":8,"z":1.2,"az":180})")));
    settle(rig);

    juce::String events = "[";
    for (int i = 0; i < 100; ++i)
        events << (i ? "," : "") << R"({"at":)" << juce::String(rig.engine.position() + 300 + i * 5) << R"(,"type":"noteOn","channel":1,"note":)"
               << juce::String(40 + (i % 30)) << R"(,"velocity":90})";
    events << "]";
    for (auto* tok : { "A", "B", "C" })
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":")" + juce::String(tok) + R"(","events":)" + events + "}")));

    std::vector<float> l(512), r(512);
    float* ch[2] = { l.data(), r.data() };
    for (int i = 0; i < 4; ++i)
        rig.engine.process(ch, 2, 128);
    {
        ScopedAllocTracking guard;
        for (int i = 0; i < 30; ++i)
            rig.engine.process(ch, 2, 128);
        for (int n : { 1, 7, 64, 333, 512, 1000 }) // variable block sizes, one larger than the prepared size
            rig.engine.process(ch, 2, std::min(n, 512));
        CHECK(guard.count() == 0);
    }
    CHECK(firstNonZero(l) != -1);
}

TEST_CASE("acoustics: sources can be added, moved and removed while audio renders", "[acoustics][stress]")
{
    Rig rig(48000.0, 256);
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(rig.load("B")));
    REQUIRE(isOk(rig.send(enableCmd)));

    std::atomic<bool> stop { false };
    std::atomic<bool> bad { false };
    std::atomic<long> blocks { 0 };
    std::thread audio([&] {
        std::mt19937 rng(7);
        std::vector<float> l(512), r(512);
        float* ch[2] = { l.data(), r.data() };
        while (!stop)
        {
            const int n = 1 + static_cast<int>(rng() % 512);
            rig.engine.process(ch, 2, n);
            for (int i = 0; i < n; ++i)
                if (!std::isfinite(l[static_cast<size_t>(i)]) || !std::isfinite(r[static_cast<size_t>(i)]))
                    bad = true;
            ++blocks;
            std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
    });

    // keep notes sounding
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":"A","events":[{"at":"now","type":"noteOn","channel":1,"note":50,"velocity":100}]})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":"B","events":[{"at":"now","type":"noteOn","channel":1,"note":64,"velocity":100}]})")));

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    std::mt19937 rng(11);
    int ops = 0;
    while (std::chrono::steady_clock::now() < deadline)
    {
        const char* tok = (rng() & 1) ? "A" : "B";
        switch (rng() % 5)
        {
            case 0: REQUIRE(isOk(rig.send(juce::String(R"({"id":1,"cmd":"acoustics.source.set","token":")") + tok + R"(","position":"cellos"})"))); break;
            case 1:
            case 2:
                REQUIRE(isOk(rig.send(juce::String(R"({"id":1,"cmd":"acoustics.source.set","token":")") + tok + R"(","x":)"
                                      + juce::String(8.0 + (rng() % 100) * 0.05) + R"(,"y":)" + juce::String(6.0 + (rng() % 100) * 0.05)
                                      + R"(,"z":1.2,"az":)" + juce::String(static_cast<int>(rng() % 360)) + "}")));
                break;
            case 3: REQUIRE(isOk(rig.send(juce::String(R"({"id":1,"cmd":"acoustics.source.remove","token":")") + tok + R"("})"))); break;
            default: REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.balance.set","direct_db":-1,"early_db":-3,"late_db":-6})"))); break;
        }
        ++ops;
    }
    stop = true;
    audio.join();

    CHECK(ops > 10);
    CHECK(blocks.load() > 100);
    CHECK_FALSE(bad.load());
    CHECK(isOk(rig.send(R"({"id":1,"cmd":"acoustics.status"})")));
}

TEST_CASE("acoustics: a hall switch while audio renders cross-fades without a gap", "[acoustics][stress]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    REQUIRE(isOk(rig.send(enableCmd)));
    REQUIRE(isOk(rig.send(cellos)));
    settle(rig);
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":"T","events":[{"at":"now","type":"noteOn","channel":1,"note":50,"velocity":100}]})")));

    std::atomic<bool> stop { false }, bad { false };
    std::thread audio([&] {
        std::vector<float> l(128), r(128);
        float* ch[2] = { l.data(), r.data() };
        while (!stop)
        {
            rig.engine.process(ch, 2, 128);
            for (int i = 0; i < 128; ++i)
                if (!std::isfinite(l[static_cast<size_t>(i)]))
                    bad = true;
            std::this_thread::sleep_for(std::chrono::microseconds(800));
        }
    });
    auto r = rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"foyer","mode":"compose"})");
    stop = true;
    audio.join();
    REQUIRE(isOk(r));
    CHECK(r["hall"].toString() == "foyer");
    CHECK_FALSE(bad.load());

    auto bad2 = rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"no_such_hall"})");
    CHECK(errCode(bad2) == "acoustics_error");
    CHECK(rig.send(R"({"id":1,"cmd":"acoustics.status"})")["hall"].toString() == "foyer"); // unchanged
}

TEST_CASE("acoustics: a move right after attaching is retried until the audio thread takes it", "[acoustics]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    REQUIRE(isOk(rig.send(enableCmd)));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","x":10,"y":8,"z":1.2,"az":0})")));
    // audio has not run: the library reports "hand-off pending"; the command must still reply ok at once
    auto r = rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","x":11,"y":8,"z":1.2,"az":0})");
    REQUIRE(isOk(r));
    CHECK(static_cast<bool>(r["attached"]));
    settle(rig, 100);
    auto st = rig.send(R"({"id":1,"cmd":"acoustics.status"})");
    CHECK_FALSE(static_cast<bool>(st["sources"][0]["pendingMove"]));
    CHECK(st["lastError"].isVoid());
    CHECK(static_cast<double>(st["sources"][0]["placement"]["x"]) == 11.0);
}

TEST_CASE("acoustics: validation", "[acoustics]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.enable","mode":"loud"})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.enable","hall":"no_such_hall"})")) == "acoustics_error");
    CHECK_FALSE(static_cast<bool>(rig.send(R"({"id":1,"cmd":"acoustics.status"})")["enabled"]));
    CHECK(rig.send(R"({"id":1,"cmd":"acoustics.status"})")["hall"].toString() == "abbey_road_studio1"); // failed enable changed nothing
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T"})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","position":"cellos","x":1,"y":1,"z":1})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"bad token","position":"cellos"})")) == "invalid_token");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","x":"a","y":1,"z":1})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.balance.set","direct_db":0,"early_db":0})")) == "missing_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.balance.set","direct_db":0,"early_db":0,"late_db":"x"})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.hall.set"})")) == "missing_field");

    REQUIRE(isOk(rig.send(enableCmd)));
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","position":"no_such_position"})")) == "invalid_field");
    CHECK(rig.send(R"({"id":1,"cmd":"acoustics.status"})")["sources"].size() == 0); // refused placement is not stored
    auto st = rig.send(R"({"id":1,"cmd":"acoustics.status"})");
    CHECK(st["positions"].size() > 3);
    // enabling again is a no-op; a source for a token that is not loaded is stored and waits
    CHECK(isOk(rig.send(enableCmd)));
    auto w = rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"Later","position":"cellos"})");
    REQUIRE(isOk(w));
    CHECK_FALSE(static_cast<bool>(w["attached"]));
    REQUIRE(isOk(rig.load("Later")));
    rig.acoustics.reconcile();
    CHECK(static_cast<bool>(rig.send(R"({"id":1,"cmd":"acoustics.status"})")["sources"][0]["attached"]));
    // unloading removes the source from the library but keeps the placement
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"instrument.unload","token":"Later"})")));
    rig.acoustics.reconcile();
    auto after = rig.send(R"({"id":1,"cmd":"acoustics.status"})");
    CHECK_FALSE(static_cast<bool>(after["sources"][0]["attached"]));
    CHECK_FALSE(static_cast<bool>(after["sources"][0]["loaded"]));
    CHECK(static_cast<bool>(rig.send(R"({"id":1,"cmd":"acoustics.source.remove","token":"Later"})")["removed"]));
}

TEST_CASE("acoustics: configuration survives a restart", "[acoustics][state]")
{
    TempDir keep;
    const auto stateDir = keep.dir.getChildFile("state");
    {
        Rig rig(48000.0, 128, nullptr, stateDir);
        REQUIRE(isOk(rig.load("T")));
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.enable","hall":"classic_hall","mode":"compose"})")));
        REQUIRE(isOk(rig.send(cellos)));
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"U","x":3.5,"y":4,"z":1.25,"az":90})")));
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.balance.set","direct_db":-2,"early_db":-4,"late_db":-6,"wet_db":-1})")));
    }
    CHECK(stateDir.getChildFile("acoustics.json").existsAsFile());
    Rig rig(48000.0, 128, nullptr, stateDir);
    CHECK(rig.acoustics.restore().isEmpty());
    auto st = rig.send(R"({"id":1,"cmd":"acoustics.status"})");
    CHECK(static_cast<bool>(st["enabled"])); // an engine shut down while enabled comes back enabled
    CHECK(st["hall"].toString() == "classic_hall");
    CHECK(st["mode"].toString() == "compose");
    CHECK(static_cast<double>(st["balance"]["late_db"]) == -6.0);
    CHECK(static_cast<double>(st["balance"]["wet_db"]) == -1.0);
    REQUIRE(st["sources"].size() == 2);
    REQUIRE(isOk(rig.load("T")));
    rig.acoustics.reconcile();
    st = rig.send(R"({"id":1,"cmd":"acoustics.status"})");
    for (auto& s : *st["sources"].getArray())
    {
        if (s["token"].toString() == "T")
        {
            CHECK(s["placement"]["position"].toString() == "cellos");
            CHECK(static_cast<bool>(s["attached"]));
        }
        else
        {
            CHECK(static_cast<double>(s["placement"]["x"]) == 3.5);
            CHECK(static_cast<double>(s["placement"]["az"]) == 90.0);
            CHECK_FALSE(static_cast<bool>(s["loaded"]));
        }
    }
}

TEST_CASE("acoustics: a damaged state file is reported, not fatal", "[acoustics][state]")
{
    TempDir keep;
    const auto stateDir = keep.dir.getChildFile("state");
    stateDir.createDirectory();
    stateDir.getChildFile("acoustics.json").replaceWithText("{ not json");
    Rig rig(48000.0, 128, nullptr, stateDir);
    CHECK(rig.acoustics.restore().isNotEmpty());
    auto st = rig.send(R"({"id":1,"cmd":"acoustics.status"})");
    CHECK_FALSE(static_cast<bool>(st["enabled"]));
    CHECK(st["lastError"].isString());
}

TEST_CASE("acoustics: templates carry hall, balance and placements", "[acoustics][template]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    REQUIRE(isOk(rig.load("U")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.enable","hall":"classic_hall"})")));
    REQUIRE(isOk(rig.send(cellos)));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"U","x":5,"y":5,"z":1.2,"az":0})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.balance.set","direct_db":-3,"early_db":0,"late_db":-9})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"template.save","name":"hall","tokens":["T"]})")));

    auto file = juce::JSON::parse(rig.templates.fileFor("hall").loadFileAsString());
    REQUIRE(file["acoustics"].isObject());
    CHECK(file["acoustics"]["hall"].toString() == "classic_hall");
    CHECK(file["acoustics"]["sources"]["T"]["position"].toString() == "cellos");
    CHECK_FALSE(file["acoustics"]["sources"].hasProperty("U")); // only the saved tokens

    // wreck the configuration, then load the template
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.disable"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.remove","token":"T"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"abbey_road_studio1"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.balance.set","direct_db":0,"early_db":0,"late_db":0})")));

    auto l = rig.send(R"({"id":1,"cmd":"template.load","name":"hall"})");
    REQUIRE(isOk(l));
    for (int i = 0; i < 500; ++i)
    {
        auto s = rig.send(R"({"id":1,"cmd":"template.status","jobId":")" + l["jobId"].toString() + R"("})");
        if (s["state"].toString() == "done")
        {
            CHECK(s["acoustics"].toString() == "applied");
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    auto st = rig.send(R"({"id":1,"cmd":"acoustics.status"})");
    CHECK(static_cast<bool>(st["enabled"]));
    CHECK(st["hall"].toString() == "classic_hall");
    CHECK(static_cast<double>(st["balance"]["late_db"]) == -9.0);
    bool found = false;
    for (auto& s : *st["sources"].getArray())
        if (s["token"].toString() == "T")
            found = static_cast<bool>(s["attached"]) && s["placement"]["position"].toString() == "cellos";
    CHECK(found);
}

TEST_CASE("acoustics: an invalid acoustics block makes the template invalid", "[acoustics][template]")
{
    Rig rig;
    rig.templates.directory().createDirectory();
    rig.templates.fileFor("bad").replaceWithText(
        R"({"format":"delta-engine-template","version":1,"name":"bad","instruments":[],"acoustics":{"mode":"loud"}})");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"template.load","name":"bad"})")) == "template_error");
}

#endif
