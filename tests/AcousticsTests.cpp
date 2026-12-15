// DELTA Acoustics in the engine output. The functional tests need the library (DELTA_WITH_ACOUSTICS); without it only the
// "unavailable" behaviour is tested.
#include "AllocCounter.h"
#include "Rig.h"
#include <catch2/catch_approx.hpp>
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

namespace
{
struct EventCollector final : delta::EventSink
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
    std::vector<juce::var> snapshot() { std::lock_guard<std::mutex> l(m); return events; }
};
} // namespace

TEST_CASE("acoustics topic: master changes are announced with an increasing version, status carries it", "[acoustics][events][master]")
{
    Rig rig;
    auto sink = std::make_shared<EventCollector>();
    auto sub = juce::JSON::parse(rig.dispatcher.handleLine(R"({"id":1,"cmd":"engine.subscribe","topics":["acoustics"]})", sink).replyLine);
    REQUIRE(isOk(sub));
    CHECK(sub["topics"][0].toString() == "acoustics");
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.gain.set","db":-3})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.limiter.set","enabled":false})")));
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"master.gain.set","db":"loud"})")) == "invalid_field"); // failure: no event
    const auto ev = sink->snapshot();
    REQUIRE(ev.size() == 2);
    CHECK(ev[0]["event"].toString() == "acoustics");
    CHECK(ev[0]["change"].toString() == "master.gain.set");
    CHECK(static_cast<int>(ev[0]["version"]) == 1);
    CHECK(static_cast<int>(ev[1]["version"]) == 2);
    CHECK(static_cast<int>(ev[1]["status"]["version"]) == 2);
    CHECK(static_cast<double>(ev[1]["master"]["gainDb"]) == -3.0);
    CHECK(static_cast<int>(rig.send(R"({"id":1,"cmd":"acoustics.status"})")["version"]) == 2);
}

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
    for (const char* c : { R"({"id":1,"cmd":"acoustics.mic.list"})", R"({"id":1,"cmd":"acoustics.mic.reset"})",
                           R"({"id":1,"cmd":"acoustics.mic.set","name":"m","x":1,"y":1,"z":1})", R"({"id":1,"cmd":"acoustics.positions.list"})",
                           R"({"id":1,"cmd":"acoustics.scene.save","name":"a"})", R"({"id":1,"cmd":"acoustics.scene.load","name":"a"})",
                           R"({"id":1,"cmd":"acoustics.scene.list"})", R"({"id":1,"cmd":"acoustics.hall.set","hall":"foyer","micsFile":"/x/m.json"})" })
        CHECK(errCode(rig.send(c)) == "acoustics_unavailable");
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

namespace
{
/** Four routed instruments with notes, acoustics on, the given number of render threads; returns the stereo output of `total` frames. */
std::pair<std::vector<float>, std::vector<float>> renderWithReverb(int threads, int total, int block, std::uint64_t* parallelBlocks = nullptr)
{
    Rig rig;
    const char* tokens[] = { "A", "B", "C", "D" };
    for (auto* t : tokens)
        REQUIRE(isOk(rig.load(t)));
    REQUIRE(isOk(rig.send(enableCmd)));
    int k = 0;
    for (auto* t : tokens)
    {
        REQUIRE(isOk(rig.send(juce::String(R"({"id":1,"cmd":"acoustics.source.set","token":")") + t + R"(","x":)" + juce::String(9.0 + k * 1.1) + R"(,"y":)"
                              + juce::String(6.0 + k * 0.7) + R"(,"z":1.2,"az":180})")));
        ++k;
    }
    settle(rig);
    rig.engine.setRenderThreads(threads);
    k = 0;
    for (auto* t : tokens)
        REQUIRE(isOk(rig.send(juce::String(R"({"id":1,"cmd":"events.schedule","token":")") + t + R"(","events":[{"at":"now","type":"noteOn","channel":1,"note":)"
                              + juce::String(48 + 5 * k++) + R"(,"velocity":100}]})")));
    std::vector<float> L, R;
    rig.render(total, L, R, block);
    if (parallelBlocks) *parallelBlocks = rig.engine.parallelAcousticsBlockCount();
    return { L, R };
}
} // namespace

TEST_CASE("acoustics: several render threads share the sources and give the same sound (stage B)", "[acoustics][render]")
{
    std::uint64_t serialBlocks = 99;
    const auto serial = renderWithReverb(1, 24000, 128, &serialBlocks);
    CHECK(serialBlocks == 0);
    REQUIRE(rms(serial.first, 12000, 24000) > 1e-6);
    for (int threads : { 2, 4 })
    {
        std::uint64_t parBlocks = 0;
        const auto par = renderWithReverb(threads, 24000, 128, &parBlocks);
        CHECK(parBlocks == 24000 / 128 + 1);   // every chunk went through the parallel pass (the parallel path really ran)
        double worst = 0.0, ref = 0.0;
        for (size_t i = 0; i < serial.first.size(); ++i)
        {
            worst = std::max({ worst, std::fabs(double(serial.first[i]) - double(par.first[i])), std::fabs(double(serial.second[i]) - double(par.second[i])) });
            ref = std::max(ref, std::fabs(double(serial.first[i])));
        }
        INFO("threads " << threads << " worst difference " << worst << " of " << ref);
        CHECK(worst < 1e-5 * ref);   // float summation order only
    }
}

TEST_CASE("acoustics: the parallel reverb pass does not allocate on any thread", "[acoustics][render][realtime]")
{
    Rig rig;
    for (auto* t : { "A", "B", "C" })
        REQUIRE(isOk(rig.load(t)));
    REQUIRE(isOk(rig.send(enableCmd)));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"A","position":"cellos"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"B","x":10,"y":8,"z":1.2,"az":180})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"C","x":11,"y":7,"z":1.2,"az":180})")));
    settle(rig);
    rig.engine.renderThreadPool().setWorkerStartHook([](void*, int) { g_countsForAnyThread = true; }, nullptr);
    rig.engine.setRenderThreads(4);
    for (auto* t : { "A", "B", "C" })
        REQUIRE(isOk(rig.send(juce::String(R"({"id":1,"cmd":"events.schedule","token":")") + t + R"(","events":[{"at":"now","type":"noteOn","channel":1,"note":55,"velocity":100}]})")));
    std::vector<float> l(512), r(512);
    float* ch[2] = { l.data(), r.data() };
    for (int i = 0; i < 8; ++i)
        rig.engine.process(ch, 2, 128);
    g_allocAnyThread.store(0);
    g_trackAllThreads.store(true);
    {
        ScopedAllocTracking guard;
        for (int i = 0; i < 300; ++i)
            rig.engine.process(ch, 2, 128);
        CHECK(guard.count() == 0);
    }
    g_trackAllThreads.store(false);
    CHECK(g_allocAnyThread.load() == 0);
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


namespace
{
juce::var statusOf(Rig& rig) { return rig.send(R"({"id":1,"cmd":"acoustics.status"})"); }

juce::var sourceOf(const juce::var& st, const char* token)
{
    for (auto& s : *st["sources"].getArray())
        if (s["token"].toString() == token)
            return s;
    return {};
}

juce::var micNamed(const juce::var& list, const juce::String& name)
{
    for (auto& m : *list["mics"].getArray())
        if (m["name"].toString() == name)
            return m;
    return {};
}

juce::var remapOf(const juce::var& reply, const char* token)
{
    for (auto& r : *reply["remapped"].getArray())
        if (r["token"].toString() == token)
            return r;
    return {};
}

juce::File presetsDir() { return juce::File(DELTA_ACOUSTICS_DEFAULT_DIR).getChildFile("presets"); }
} // namespace

TEST_CASE("acoustics: mic list / set / reset, persistence and the hall change dropping overrides", "[acoustics][mics]")
{
    TempDir keep;
    const auto stateDir = keep.dir.getChildFile("state");
    juce::String name;
    {
        Rig rig(48000.0, 128, nullptr, stateDir);
        CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.mic.list"})")) == "acoustics_error"); // not enabled
        CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.mic.set","name":"x","x":1,"y":1,"z":1})")) == "acoustics_error");
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.enable","hall":"foyer"})")));
        auto list = rig.send(R"({"id":1,"cmd":"acoustics.mic.list"})");
        REQUIRE(isOk(list));
        REQUIRE(list["mics"].size() > 1);
        const auto first = list["mics"][0];
        name = first["name"].toString();
        CHECK(first["pattern"].toString().isNotEmpty());
        CHECK_FALSE(static_cast<bool>(first["overridden"]));
        const double x0 = first["x"], y0 = first["y"], az0 = first["az"], el0 = first["el"];

        CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.mic.set","name":"no_such_mic","x":1,"y":1,"z":1})")) == "invalid_field");
        CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.mic.set","name":")" + name + R"(","y":1,"z":1})")) == "missing_field");
        CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.mic.set","name":")" + name + R"(","x":1,"y":1,"z":1,"el":120})")) == "invalid_field");

        // x only moves; az / el omitted keep the current values
        auto set = rig.send(R"({"id":1,"cmd":"acoustics.mic.set","name":")" + name + R"(","x":)" + juce::String(x0 + 1.5) + R"(,"y":)"
                            + juce::String(y0) + R"(,"z":2.5})");
        REQUIRE(isOk(set));
        auto m = micNamed(set, name);
        CHECK(static_cast<bool>(m["overridden"]));
        CHECK(static_cast<double>(m["x"]) == Catch::Approx(x0 + 1.5).margin(1e-3));
        CHECK(static_cast<double>(m["z"]) == Catch::Approx(2.5).margin(1e-3));
        CHECK(static_cast<double>(m["az"]) == Catch::Approx(az0).margin(1e-3));
        CHECK(static_cast<double>(m["el"]) == Catch::Approx(el0).margin(1e-3));
        // and with az / el
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.mic.set","name":")" + name + R"(","x":)" + juce::String(x0 + 1.5) + R"(,"y":)"
                              + juce::String(y0) + R"(,"z":2.5,"az":45,"el":10})")));
        auto st = statusOf(rig);
        CHECK(static_cast<double>(st["mics"][name.toRawUTF8()]["az"]) == 45.0);
        auto tpl = rig.send(R"({"id":1,"cmd":"template.save","name":"micstpl"})");
        REQUIRE(isOk(tpl));
        CHECK(juce::JSON::parse(rig.templates.fileFor("micstpl").loadFileAsString())["acoustics"]["mics"][name.toRawUTF8()]["az"].operator double() == 45.0);
    }
    CHECK(stateDir.getChildFile("acoustics.json").loadFileAsString().contains("\"mics\""));

    // restart: the override comes back with the hall
    {
        Rig rig(48000.0, 128, nullptr, stateDir);
        CHECK(rig.acoustics.restore().isEmpty());
        auto list = rig.send(R"({"id":1,"cmd":"acoustics.mic.list"})");
        REQUIRE(isOk(list));
        const auto m = micNamed(list, name);
        CHECK(static_cast<bool>(m["overridden"]));
        CHECK(static_cast<double>(m["az"]) == Catch::Approx(45.0).margin(1e-3));

        // a mix / mode change keeps the overrides; the hall change drops them (as the library does)
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"foyer","mode":"compose"})")));
        CHECK(static_cast<bool>(micNamed(rig.send(R"({"id":1,"cmd":"acoustics.mic.list"})"), name)["overridden"]));
        auto sw = rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"abbey_road_studio1"})");
        REQUIRE(isOk(sw));
        CHECK(statusOf(rig)["mics"].getDynamicObject()->getProperties().size() == 0);
        CHECK(juce::JSON::parse(stateDir.getChildFile("acoustics.json").loadFileAsString())["mics"].getDynamicObject()->getProperties().size() == 0);

        // reset
        auto first = rig.send(R"({"id":1,"cmd":"acoustics.mic.list"})")["mics"][0];
        const juce::String n2 = first["name"].toString();
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.mic.set","name":")" + n2 + R"(","x":14,"y":8,"z":2,"az":0,"el":0})")));
        CHECK(statusOf(rig)["mics"].getDynamicObject()->getProperties().size() == 1);
        auto reset = rig.send(R"({"id":1,"cmd":"acoustics.mic.reset"})");
        REQUIRE(isOk(reset));
        CHECK_FALSE(static_cast<bool>(micNamed(reset, n2)["overridden"]));
        CHECK(static_cast<double>(micNamed(reset, n2)["x"]) == Catch::Approx(static_cast<double>(first["x"])).margin(1e-3));
        CHECK(statusOf(rig)["mics"].getDynamicObject()->getProperties().size() == 0);
    }
}

TEST_CASE("acoustics: positions.list gives the hall's stage positions", "[acoustics][mics]")
{
    Rig rig;
    auto p = rig.send(R"({"id":1,"cmd":"acoustics.positions.list"})"); // works before enabling: from the hall file
    REQUIRE(isOk(p));
    CHECK(p["hall"].toString() == "abbey_road_studio1");
    REQUIRE(p["positions"].size() > 3);
    bool cello = false;
    for (auto& pos : *p["positions"].getArray())
        if (pos["name"].toString() == "cellos")
        {
            cello = true;
            CHECK(static_cast<double>(pos["x"]) > 0.0);
            CHECK(pos["directivity"].toString().isNotEmpty());
        }
    CHECK(cello);
    CHECK(static_cast<double>(p["sourceRegion"]["max"]["x"]) > static_cast<double>(p["sourceRegion"]["min"]["x"]));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.enable","hall":"foyer"})")));
    CHECK(rig.send(R"({"id":1,"cmd":"acoustics.positions.list"})")["hall"].toString() == "foyer");
}

TEST_CASE("acoustics: hall.set with micsFile (absolute path), kept while the hall stays, dropped on a hall change", "[acoustics][mics]")
{
    Rig rig;
    // a copy of the foyer mics with decca_C moved
    juce::var mics = juce::JSON::parse(presetsDir().getChildFile("mics_foyer.json"));
    REQUIRE(mics["mics"].isObject());
    auto* deccaC = mics["mics"]["decca_C"].getDynamicObject();
    REQUIRE(deccaC != nullptr);
    juce::Array<juce::var> pos;
    pos.add(21.0); pos.add(7.5); pos.add(2.3);
    deccaC->setProperty("pos", juce::var(pos));
    const auto file = rig.tmp.dir.getChildFile("my_mics.json");
    REQUIRE(file.replaceWithText(juce::JSON::toString(mics)));

    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"foyer","micsFile":"relative/mics.json"})")) == "invalid_field");
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.enable","hall":"foyer"})")));
    const auto before = micNamed(rig.send(R"({"id":1,"cmd":"acoustics.mic.list"})"), "decca_C");
    CHECK(static_cast<double>(before["x"]) == Catch::Approx(19.5).margin(1e-3));

    auto r = rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"foyer","micsFile":")" + file.getFullPathName().replace("\\", "\\\\") + R"("})");
    REQUIRE(isOk(r));
    CHECK(r["micsFile"].toString() == file.getFullPathName());
    CHECK(static_cast<double>(micNamed(rig.send(R"({"id":1,"cmd":"acoustics.mic.list"})"), "decca_C")["x"]) == Catch::Approx(21.0).margin(1e-3));
    CHECK(juce::JSON::parse(rig.tmp.dir.getChildFile("state").getChildFile("acoustics.json").loadFileAsString())["micsFile"].toString() == file.getFullPathName());

    // same hall, no micsFile given: kept; an override on top of it
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"foyer","mode":"compose"})")));
    CHECK(statusOf(rig)["micsFile"].toString() == file.getFullPathName());
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.mic.set","name":"decca_C","x":20,"y":7.5,"z":2.3})")));
    CHECK(statusOf(rig)["mics"].getDynamicObject()->getProperties().size() == 1);
    // an empty micsFile goes back to the hall's own file (and drops the overrides: the mic file changed)
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"foyer","micsFile":""})")));
    CHECK(statusOf(rig)["micsFile"].toString().isEmpty());
    CHECK(statusOf(rig)["mics"].getDynamicObject()->getProperties().size() == 0);
    CHECK(static_cast<double>(micNamed(rig.send(R"({"id":1,"cmd":"acoustics.mic.list"})"), "decca_C")["x"]) == Catch::Approx(19.5).margin(1e-3));

    // a hall change drops the mic file
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"foyer","micsFile":")" + file.getFullPathName().replace("\\", "\\\\") + R"("})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"abbey_road_studio1"})")));
    CHECK(statusOf(rig)["micsFile"].toString().isEmpty());
}

TEST_CASE("acoustics: hall switch large to small remaps sources instead of failing", "[acoustics][remap]")
{
    Rig rig;
    for (const char* t : { "T", "U", "V", "W" })
        REQUIRE(isOk(rig.load(t)));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.enable","hall":"cathedral_gothic"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","position":"concertmaster"})"))); // not in the small hall
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"U","x":60,"y":36,"z":1.5,"az":10})")));    // far outside the small hall
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"V","x":5,"y":25,"z":1,"az":0})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"W","x":5,"y":3,"z":1})")));                  // inside the tank, outside the cathedral's region (y < 18)
    settle(rig);

    auto r = rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"steel_tank"})");
    REQUIRE(isOk(r));
    CHECK(r["hall"].toString() == "steel_tank");
    // A19: everything keeps its place relative to the mic array; the named seat becomes coordinates and keeps its directivity
    const auto t = remapOf(r, "T");
    REQUIRE(t.isObject());
    CHECK(t["from"]["position"].toString() == "concertmaster");
    CHECK(t["to"]["position"].isVoid());
    CHECK(t["to"]["directivity"].toString() == "strings");
    CHECK(t["reason"].toString().contains("mic array"));
    for (const char* tok : { "T", "U", "V", "W" })
    {
        const auto m = remapOf(r, tok);
        REQUIRE(m.isObject());
        const double x = m["to"]["x"], y = m["to"]["y"], z = m["to"]["z"];
        CHECK((x >= 1.0 && x <= 7.0 && y >= 1.0 && y <= 4.0 && z >= 0.0 && z <= 1.5)); // inside the tank's source region
    }
    const auto u = remapOf(r, "U");
    CHECK(u["reason"].toString().contains("pulled in")); // 30 m from the array does not fit a 7 m tank

    // the store and the library agree, and every source is live again
    settle(rig);
    auto st = statusOf(rig);
    for (const char* tok : { "T", "U", "V", "W" })
        CHECK(static_cast<bool>(sourceOf(st, tok)["attached"]));
    CHECK(static_cast<double>(sourceOf(st, "U")["placement"]["x"]) == Catch::Approx(static_cast<double>(u["to"]["x"])));
    CHECK(sourceOf(st, "T")["placement"]["directivity"].toString() == "strings");
    CHECK(st["lastError"].isVoid());

    // and it sounds
    const auto wet = playNote(rig, "U", 24000);
    for (float x : wet)
        REQUIRE(std::isfinite(x));
    CHECK(rms(wet, 0, 4000) > 1e-5);
}

TEST_CASE("acoustics: hall switch small to large with out-of-range coordinates", "[acoustics][remap]")
{
    Rig rig;
    for (const char* t : { "T", "U" })
        REQUIRE(isOk(rig.load(t)));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.enable","hall":"steel_tank"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","position":"hit_center"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"U","x":5,"y":3,"z":1,"az":0})"))); // y = 3 is below the cathedral's source region (y >= 18)
    settle(rig);

    auto r = rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"cathedral_gothic"})");
    REQUIRE(isOk(r));
    for (const char* tok : { "T", "U" })
    {
        const auto m = remapOf(r, tok);
        REQUIRE(m.isObject());
        const double x = m["to"]["x"], y = m["to"]["y"];
        CHECK((x >= 2.0 && x <= 100.0 && y >= 18.0 && y <= 47.0)); // the cathedral's source region
        CHECK(m["reason"].toString().contains("mic array"));
    }
    settle(rig);
    auto st = statusOf(rig);
    for (const char* tok : { "T", "U" })
        CHECK(static_cast<bool>(sourceOf(st, tok)["attached"]));
}

TEST_CASE("acoustics: a position that exists in both halls follows the mic array too; a disabled hall switch remaps as well", "[acoustics][remap]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.enable","hall":"abbey_road_studio1"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","position":"concertmaster"})")));
    auto r = rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"cathedral_gothic"})");
    REQUIRE(isOk(r));
    CHECK(r["remapped"].size() == 1);
    settle(rig);
    CHECK(sourceOf(statusOf(rig), "T")["placement"]["position"].isVoid()); // coordinates now, not the cathedral's own 'concertmaster'
    CHECK(sourceOf(statusOf(rig), "T")["placement"]["directivity"].toString().isNotEmpty());
    CHECK(static_cast<bool>(sourceOf(statusOf(rig), "T")["attached"]));

    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.disable"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"U","x":90,"y":40,"z":1,"az":0})")));
    auto d = rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"foyer"})");
    REQUIRE(isOk(d));
    const auto u = remapOf(d, "U");
    REQUIRE(u.isObject());
    CHECK((static_cast<double>(u["to"]["x"]) >= 2.0 && static_cast<double>(u["to"]["x"]) <= 34.0)); // foyer region [2,2,0 .. 34,13,3]
    CHECK((static_cast<double>(u["to"]["y"]) >= 2.0 && static_cast<double>(u["to"]["y"]) <= 13.0));
    // enabling afterwards works with the stored, remapped placements
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.enable"})")));
    REQUIRE(isOk(rig.load("U")));
    rig.acoustics.reconcile();
    CHECK(static_cast<bool>(sourceOf(statusOf(rig), "U")["attached"]));
}

TEST_CASE("acoustics: a source squeezed by a small hall gets its original distance back", "[acoustics][remap]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("U")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.enable","hall":"cathedral_gothic","mix":"blumlein"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"U","x":52,"y":30,"z":1.0,"az":170})")));
    settle(rig);
    auto there = rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"steel_tank"})");
    REQUIRE(isOk(there));
    REQUIRE(remapOf(there, "U").isObject());
    settle(rig);
    auto back = rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"cathedral_gothic","mix":"blumlein"})");
    REQUIRE(isOk(back));
    settle(rig);
    const auto pl = sourceOf(statusOf(rig), "U")["placement"];
    CHECK(static_cast<double>(pl["x"]) == Catch::Approx(52.0).margin(0.02));
    CHECK(static_cast<double>(pl["y"]) == Catch::Approx(30.0).margin(0.02));
    CHECK(static_cast<double>(pl["z"]) == Catch::Approx(1.0).margin(0.02));
    CHECK(static_cast<double>(pl["az"]) == Catch::Approx(170.0).margin(0.1));
    // a move in between forgets the original distance (the new placement is the truth)
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"steel_tank"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"U","x":3,"y":2,"z":1,"az":0})")));
    settle(rig);
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"cathedral_gothic","mix":"blumlein"})")));
    settle(rig);
    const auto moved = sourceOf(statusOf(rig), "U")["placement"];
    CHECK(static_cast<double>(moved["x"]) != Catch::Approx(52.0).margin(1.0));
}

TEST_CASE("acoustics: retryWhilePending retries only the pending hand-off, within its budget", "[acoustics][retry]")
{
    int calls = 0;
    juce::String msg;
    auto rc = delta::AcousticsService::retryWhilePending(1000, 1, [&](juce::String& m) {
        if (++calls < 4) { m = "hand-off pending (retry later) or scene refused"; return -1; }
        return 0;
    }, msg);
    CHECK(rc == 0);
    CHECK(calls == 4);

    calls = 0;
    rc = delta::AcousticsService::retryWhilePending(1000, 1, [&](juce::String& m) { ++calls; m = "source outside the hall"; return -1; }, msg);
    CHECK(rc == -1);
    CHECK(calls == 1); // another error is not retried
    CHECK(msg == "source outside the hall");

    calls = 0;
    const auto t0 = std::chrono::steady_clock::now();
    rc = delta::AcousticsService::retryWhilePending(60, 5, [&](juce::String& m) { ++calls; m = "hand-off pending"; return -1; }, msg);
    CHECK(rc == -1);
    CHECK(calls > 2);
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5)); // bounded
}

TEST_CASE("acoustics: scenes save, list, load, overwrite with a backup", "[acoustics][scene]")
{
    Rig rig;
    const auto dir = rig.tmp.dir.getChildFile("state").getChildFile("acoustics-scenes");
    for (const char* t : { "T", "U" })
        REQUIRE(isOk(rig.load(t)));
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.scene.save","name":"bad/name"})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.scene.save","name":""})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.scene.load","name":"nope"})")) == "acoustics_error");
    CHECK(rig.send(R"({"id":1,"cmd":"acoustics.scene.list"})")["scenes"].size() == 0);

    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.enable","hall":"steel_tank","mode":"compose"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","position":"hit_center"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"U","x":3,"y":2,"z":1,"az":30})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.balance.set","direct_db":-3,"early_db":-4,"late_db":-5,"wet_db":-1})")));
    const auto first = rig.send(R"({"id":1,"cmd":"acoustics.mic.list"})")["mics"][0];
    const juce::String mic = first["name"].toString();
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.mic.set","name":")" + mic + R"(","x":3,"y":2,"z":1.2,"az":15,"el":0})")));

    auto saved = rig.send(R"({"id":1,"cmd":"acoustics.scene.save","name":"tank_a"})");
    REQUIRE(isOk(saved));
    CHECK_FALSE(static_cast<bool>(saved["overwritten"]));
    CHECK(dir.getChildFile("tank_a.json").existsAsFile());
    auto doc = juce::JSON::parse(dir.getChildFile("tank_a.json").loadFileAsString());
    CHECK(doc["hall"].toString() == "steel_tank");
    CHECK(doc["sources"]["U"]["az"].operator double() == 30.0);
    CHECK(doc["mics"][mic.toRawUTF8()]["az"].operator double() == 15.0);
    CHECK_FALSE(doc.hasProperty("enabled"));
    auto list = rig.send(R"({"id":1,"cmd":"acoustics.scene.list"})");
    REQUIRE(list["scenes"].size() == 1);
    CHECK(list["scenes"][0]["name"].toString() == "tank_a");
    CHECK(list["scenes"][0]["hall"].toString() == "steel_tank");

    // change everything: another hall (big), another balance, other sources, no mic overrides, an extra source
    REQUIRE(isOk(rig.load("V")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"cathedral_gothic","mode":"mix"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"V","x":50,"y":30,"z":1,"az":0})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.balance.set","direct_db":0,"early_db":0,"late_db":0})")));
    settle(rig);

    auto l = rig.send(R"({"id":1,"cmd":"acoustics.scene.load","name":"tank_a"})");
    REQUIRE(isOk(l));
    CHECK(l["scene"].toString() == "tank_a");
    CHECK(l["problems"].size() == 0);
    CHECK(l["removed"].size() == 1);
    CHECK(l["removed"][0].toString() == "V");
    settle(rig);
    auto st = statusOf(rig);
    CHECK(st["hall"].toString() == "steel_tank");
    CHECK(st["mode"].toString() == "compose");
    CHECK(static_cast<double>(st["balance"]["late_db"]) == -5.0);
    CHECK(static_cast<double>(st["balance"]["wet_db"]) == -1.0);
    CHECK(static_cast<double>(st["mics"][mic.toRawUTF8()]["az"]) == 15.0);
    CHECK(static_cast<bool>(st["enabled"])); // enabled state is not part of a scene
    CHECK(st["sources"].size() == 2);
    CHECK(sourceOf(st, "T")["placement"]["position"].toString() == "hit_center");
    CHECK(static_cast<double>(sourceOf(st, "U")["placement"]["az"]) == 30.0);
    CHECK(static_cast<bool>(sourceOf(st, "U")["attached"]));
    CHECK(static_cast<double>(micNamed(rig.send(R"({"id":1,"cmd":"acoustics.mic.list"})"), mic)["az"]) == Catch::Approx(15.0).margin(1e-3));

    // overwrite: the old file is kept as a timestamped backup, never lost
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.balance.set","direct_db":-9,"early_db":0,"late_db":0})")));
    auto again = rig.send(R"({"id":1,"cmd":"acoustics.scene.save","name":"tank_a"})");
    REQUIRE(isOk(again));
    CHECK(static_cast<bool>(again["overwritten"]));
    const auto backup = dir.getChildFile(again["backup"].toString());
    REQUIRE(backup.existsAsFile());
    CHECK(backup.getFileName().endsWith(".bak"));
    CHECK(juce::JSON::parse(backup.loadFileAsString())["balance"]["direct_db"].operator double() == -3.0);
    CHECK(juce::JSON::parse(dir.getChildFile("tank_a.json").loadFileAsString())["balance"]["direct_db"].operator double() == -9.0);
    // a second overwrite in the same second gets its own backup
    auto third = rig.send(R"({"id":1,"cmd":"acoustics.scene.save","name":"tank_a"})");
    REQUIRE(isOk(third));
    CHECK(third["backup"].toString() != again["backup"].toString());
    CHECK(dir.findChildFiles(juce::File::findFiles, false, "tank_a.*.bak").size() == 2);
    CHECK(rig.send(R"({"id":1,"cmd":"acoustics.scene.list"})")["scenes"].size() == 1); // backups are not scenes

    // a damaged scene is reported, not applied
    dir.getChildFile("broken.json").replaceWithText("{ nope");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.scene.load","name":"broken"})")) == "acoustics_error");
}


TEST_CASE("acoustics: every change is announced on the acoustics topic with an increasing version", "[acoustics][events]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    auto sink = std::make_shared<EventCollector>();
    rig.hub.subscribe(sink, delta::topic::acoustics);
    const int v0 = static_cast<int>(rig.send(R"({"id":1,"cmd":"acoustics.status"})")["version"]);
    CHECK(v0 == 0);

    REQUIRE(isOk(rig.send(enableCmd)));
    REQUIRE(isOk(rig.send(cellos)));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.balance.set","direct_db":-3,"early_db":0,"late_db":0})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.hall.set","hall":"abbey_road_studio1","mode":"mix"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.remove","token":"T"})")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.gain.set","db":-6})")));
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","position":"no_such_position"})")) == "invalid_field"); // failure: silent

    const auto ev = sink->snapshot();
    REQUIRE(ev.size() == 6);
    const char* names[] = { "enable", "source.set", "balance.set", "hall.set", "source.remove", "master.gain.set" };
    int last = v0;
    for (size_t i = 0; i < ev.size(); ++i)
    {
        CHECK(ev[i]["event"].toString() == "acoustics");
        CHECK(ev[i]["change"].toString() == names[i]);
        const int v = static_cast<int>(ev[i]["version"]);
        CHECK(v == last + 1);
        CHECK(static_cast<int>(ev[i]["status"]["version"]) == v);
        last = v;
    }
    CHECK(ev[0]["status"]["enabled"]);
    CHECK(static_cast<double>(ev[2]["status"]["balance"]["direct_db"]) == -3.0);
    CHECK(static_cast<double>(ev[5]["master"]["gainDb"]) == -6.0);
    CHECK(static_cast<int>(rig.send(R"({"id":1,"cmd":"acoustics.status"})")["version"]) == last);
}

TEST_CASE("acoustics: source elevation round trip (stored, returned, persisted, rendered)", "[acoustics][elevation]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    REQUIRE(isOk(rig.send(enableCmd)));
    auto r = rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","x":10,"y":8,"z":1.2,"az":45,"el":30})");
    REQUIRE(isOk(r));
    CHECK(static_cast<double>(r["placement"]["el"]) == 30.0);
    CHECK(static_cast<bool>(r["elApplied"])); // dacoust_live >= 1.2.0 renders source elevation
    CHECK(static_cast<double>(rig.send(R"({"id":1,"cmd":"acoustics.status"})")["sources"][0]["placement"]["el"]) == 30.0);
    auto flat = rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","x":10,"y":8,"z":1.2})");
    CHECK(static_cast<double>(flat["placement"]["el"]) == 0.0);
    CHECK(static_cast<bool>(flat["elApplied"]));
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","x":1,"y":1,"z":1,"el":91})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","x":1,"y":1,"z":1,"el":"up"})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","position":"cellos","el":10})")) == "invalid_field");
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"acoustics.source.set","token":"T","x":3,"y":4,"z":1.25,"az":90,"el":-15})")));
    const auto doc = juce::JSON::parse(rig.tmp.dir.getChildFile("state").getChildFile("acoustics.json").loadFileAsString());
    CHECK(static_cast<double>(doc["sources"]["T"]["el"]) == -15.0);
}

#endif

TEST_CASE("acoustics: a section extent parses, round-trips and is refused when malformed", "[acoustics]")
{
    juce::String err;
    const auto good = juce::JSON::parse(R"({"position":"violins_I","width":3.5,"depth":2.5,"widthAxis":90,"emitters":3,"stereoIn":true})");
    const auto p = delta::AcousticsPlacement::fromVar(good, err);
    REQUIRE(p.has_value());
    CHECK(p->named());
    CHECK(p->extent.any());
    CHECK(p->extent.emitters == 3);
    CHECK(p->extent.stereoIn);
    const auto again = delta::AcousticsPlacement::fromVar(p->toVar(), err);
    REQUIRE(again.has_value());
    CHECK(again->extent == p->extent);
    CHECK(again->position == "violins_I");

    const auto point = delta::AcousticsPlacement::fromVar(juce::JSON::parse(R"({"x":1,"y":2,"z":0})"), err);
    REQUIRE(point.has_value());
    CHECK(!point->extent.any());
    CHECK(!point->toVar().hasProperty("width")); // a point keeps the old file format

    for (const char* bad : { R"({"position":"a","width":-1})", R"({"position":"a","width":99})", R"({"position":"a","emitters":9})",
                             R"({"position":"a","stereoIn":"yes"})", R"({"position":"a","widthAxis":"x"})" })
        CHECK(!delta::AcousticsPlacement::fromVar(juce::JSON::parse(bad), err).has_value());
}
