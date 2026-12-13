// Multi-core render (docs/MULTICORE_RENDER.md): the pool runs every job exactly once, and the engine's output does not
// depend on the number of render threads (bit-identical to the serial render).
#include "AllocCounter.h"
#include "Rig.h"
#include "core/RenderPool.h"
#include <atomic>
#include <thread>

using namespace dtest;

namespace
{
juce::var sched(Rig& rig, const juce::String& token, const juce::String& events)
{
    return rig.send(R"({"id":1,"cmd":"events.schedule","token":")" + token + R"(","events":)" + events + "}");
}

juce::String tokenName(int i) { return "T" + juce::String(i); }

/** `count` instruments, each with its own notes, some in mix groups, then renders and returns the stereo output. */
std::pair<std::vector<float>, std::vector<float>> renderRig(int threads, int count, int block, bool sleepOn)
{
    Rig rig;
    for (int i = 0; i < count; ++i)
        REQUIRE(isOk(rig.load(tokenName(i))));
    for (int i = 1; i < count; i += 3)
        rig.engine.setMixInto(i, i - 1); // every third instrument is a follower of its neighbour
    REQUIRE(isOk(rig.send(sleepOn ? R"({"id":1,"cmd":"engine.sleep.set","holdMs":50})"
                                  : R"({"id":1,"cmd":"engine.sleep.set","enabled":false})")));
    rig.engine.setRenderThreads(threads);
    for (int i = 0; i < count; ++i)
    {
        const int note = 40 + (i * 7) % 40;
        const int at = (i * 331) % 3000;
        REQUIRE(isOk(sched(rig, tokenName(i),
                           juce::String(R"([{"at":)") + juce::String(at) + R"(,"type":"noteOn","channel":1,"note":)" + juce::String(note)
                               + R"(,"velocity":)" + juce::String(60 + i % 60) + R"(},{"at":)" + juce::String(at + 9000)
                               + R"(,"type":"noteOff","channel":1,"note":)" + juce::String(note) + R"(},{"at":30000,"type":"noteOn","channel":1,"note":)"
                               + juce::String(note + 3) + R"(,"velocity":90}])")));
    }
    std::vector<float> L, R;
    rig.render(48000, L, R, block);
    return { L, R };
}
} // namespace

TEST_CASE("render pool: every job runs exactly once, over many runs and thread counts", "[engine][render]")
{
    delta::RenderPool pool;
    constexpr int maxJobs = 300;
    static std::atomic<int> hits[maxJobs];
    for (int threads : { 1, 2, 4, 8 })
    {
        pool.setThreads(threads);
        REQUIRE(pool.threads() == threads);
        for (int run = 0; run < 3000; ++run)
        {
            const int n = 1 + (run * 37) % maxJobs;
            for (int i = 0; i < n; ++i)
                hits[i].store(0);
            pool.run([](void*, int job) noexcept { hits[job].fetch_add(1); }, nullptr, n);
            for (int i = 0; i < n; ++i)
                REQUIRE(hits[i].load() == 1);
        }
    }
}

TEST_CASE("render pool: workers park and wake again after idle time", "[engine][render]")
{
    delta::RenderPool pool;
    pool.setThreads(4);
    static std::atomic<int> sum;
    for (int round = 0; round < 5; ++round)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(20)); // longer than the spin time: all parked
        sum.store(0);
        pool.run([](void*, int job) noexcept { std::this_thread::sleep_for(std::chrono::microseconds(200)); sum.fetch_add(job + 1); }, nullptr, 16);
        CHECK(sum.load() == 16 * 17 / 2);
    }
    CHECK(pool.jobsOnWorkers() > 0); // the workers did take part
}

TEST_CASE("render: output is bit-identical for 1, 2, 4 and 8 threads", "[engine][render]")
{
    for (bool sleepOn : { false, true })
        for (int block : { 64, 128, 37 })
        {
            DYNAMIC_SECTION("sleep " << sleepOn << ", block " << block)
            {
                const auto ref = renderRig(1, 24, block, sleepOn);
                REQUIRE(*std::max_element(ref.first.begin(), ref.first.end()) > 0.0f);
                for (int threads : { 2, 4, 8 })
                {
                    const auto got = renderRig(threads, 24, block, sleepOn);
                    CHECK(got.first == ref.first);
                    CHECK(got.second == ref.second);
                }
            }
        }
}

TEST_CASE("render: no allocation on any render thread", "[engine][render]")
{
    Rig rig;
    constexpr int count = 16;
    for (int i = 0; i < count; ++i)
    {
        REQUIRE(isOk(rig.load(tokenName(i))));
        REQUIRE(isOk(sched(rig, tokenName(i), R"([{"at":2000,"type":"noteOn","channel":1,"note":60,"velocity":100},{"at":9000,"type":"noteOff","channel":1,"note":60}])")));
    }
    rig.engine.renderThreadPool().setWorkerStartHook([](void*, int) { g_countsForAnyThread = true; }, nullptr);
    rig.engine.setRenderThreads(4);
    std::vector<float> l(64), r(64);
    float* ch[2] = { l.data(), r.data() };
    for (int i = 0; i < 8; ++i) rig.engine.process(ch, 2, 64); // warm-up
    g_allocAnyThread.store(0);
    g_trackAllThreads.store(true);
    {
        ScopedAllocTracking guard;
        for (int i = 0; i < 400; ++i)
            rig.engine.process(ch, 2, 64);
        CHECK(guard.count() == 0);
    }
    g_trackAllThreads.store(false);
    CHECK(g_allocAnyThread.load() == 0);
    CHECK(rig.engine.renderThreadPool().jobsOnWorkers() > 0);
}

TEST_CASE("engine.render.threads.set and engine.status.render", "[engine][render]")
{
    Rig rig;
    auto st = rig.send(R"({"id":1,"cmd":"engine.status"})")["render"];
    CHECK(static_cast<int>(st["threads"]) == 1);
    auto r = rig.send(R"({"id":1,"cmd":"engine.render.threads.set","threads":4})");
    REQUIRE(isOk(r));
    CHECK(static_cast<int>(r["threads"]) == 4);
    CHECK(static_cast<int>(rig.send(R"({"id":1,"cmd":"engine.status"})")["render"]["threads"]) == 4);
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"engine.render.threads.set"})")) == "missing_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"engine.render.threads.set","threads":0})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"engine.render.threads.set","threads":99})")) == "invalid_field");
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"engine.render.threads.set","threads":1})")));
}

TEST_CASE("engine.cost: position, block size and one cost per loaded instrument", "[engine][render]")
{
    Rig rig;
    auto c = rig.send(R"({"id":1,"cmd":"engine.cost"})");
    REQUIRE(isOk(c));
    CHECK(static_cast<int>(c["threads"]) == 1);
    CHECK(static_cast<int>(c["blockSize"]) > 0);
    CHECK(static_cast<double>(c["sampleRate"]) > 0.0);
    CHECK(c["instruments"].isArray());
    CHECK(static_cast<juce::int64>(c["position"]) >= 0);
}

TEST_CASE("engine.audio.restart: unavailable without a device, runs the restarter when there is one", "[engine][render]")
{
    Rig rig;
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"engine.audio.restart"})")) == "internal_error");
    int calls = 0;
    rig.controller.setDeviceRestarter([&] { ++calls; return true; });
    auto r = rig.send(R"({"id":1,"cmd":"engine.audio.restart"})");
    REQUIRE(isOk(r));
    CHECK(calls == 1);
    CHECK(r.hasProperty("workgroupWorkers"));
    rig.controller.setDeviceRestarter([] { return false; });
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"engine.audio.restart"})")) == "internal_error");
}
