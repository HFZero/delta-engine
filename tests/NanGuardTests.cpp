// NaN / inf protection: master sanitizer (always on), plugin output check, acoustics output check, counters in the status.
#include "Rig.h"
#include "core/TestSineProcessor.h"
#include <cmath>
#include <limits>

using namespace dtest;

namespace
{
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

bool allFinite(const std::vector<float>& v)
{
    for (float x : v)
        if (!std::isfinite(x))
            return false;
    return true;
}

struct PoisonGuard
{
    explicit PoisonGuard(int mode) { delta::TestSineProcessor::poisonMode().store(mode); }
    ~PoisonGuard() { delta::TestSineProcessor::poisonMode().store(0); }
};

struct NanSink final : delta::AcousticsSink
{
    void process(const float* const*, const float* const*, int, float* outL, float* outR, int frames) noexcept override
    {
        for (int i = 0; i < frames; ++i) { outL[i] = 0.1f; outR[i] = 0.1f; }
        outL[0] = kNaN;
    }
};
} // namespace

TEST_CASE("nan guard: the master sanitizer works with the limiter off and counts the samples", "[nan][master]")
{
    delta::MasterBus bus;
    bus.setLimiter(false, -0.3f);
    std::vector<float> l(64, 0.2f), r(64, 0.2f);
    l[3] = kNaN;
    r[5] = std::numeric_limits<float>::infinity();
    r[6] = 1.0e9f;
    float* p[2] = { l.data(), r.data() };
    bus.process(p, 2, 0, 64);
    CHECK(allFinite(l));
    CHECK(allFinite(r));
    CHECK(l[3] == 0.0f);
    CHECK(r[5] == 0.0f);
    CHECK(r[6] == 0.0f);
    CHECK(l[4] == 0.2f);
    CHECK(bus.nonFiniteSampleCount() == 3);
}

TEST_CASE("nan guard: a plugin that outputs NaN is silenced and counted, other output stays finite", "[nan][engine]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.limiter.set","enabled":false})")));
    const auto at = rig.engine.position() + 128;
    REQUIRE(isOk(rig.send(juce::String(R"({"id":1,"cmd":"events.schedule","token":"A","events":[{"at":)") + juce::String(at)
                          + R"(,"type":"noteOn","channel":1,"note":69,"velocity":127}]})")));
    std::vector<float> L, R;
    {
        PoisonGuard poison(1);
        rig.render(2048, L, R);
    }
    CHECK(allFinite(L));
    CHECK(allFinite(R));
    float peak = 0;
    for (float x : L) peak = std::max(peak, std::fabs(x));
    CHECK(peak == 0.0f); // the whole block of the faulty plugin is muted
    CHECK(rig.engine.nonFiniteInstrumentBlockCount() > 0);
    CHECK(rig.engine.master().nonFiniteSampleCount() == 0); // it never got as far as the master
    const auto st = rig.send(R"({"id":1,"cmd":"engine.status"})");
    CHECK(static_cast<juce::int64>(st["counters"]["nonFiniteInstrumentBlocks"]) > 0);

    // The instrument recovers once the plugin behaves again.
    L.clear(); R.clear();
    rig.render(2048, L, R);
    CHECK(allFinite(L));
}

TEST_CASE("nan guard: NaN from the acoustics sink is silenced and counted", "[nan][engine][acoustics]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"master.limiter.set","enabled":false})")));
    NanSink sink;
    REQUIRE(rig.engine.setAcousticsSink(&sink));
    rig.engine.setAcousticsRoute(0, 0);
    std::vector<float> L, R;
    rig.render(1024, L, R);
    CHECK(allFinite(L));
    CHECK(allFinite(R));
    CHECK(rig.engine.nonFiniteAcousticsBlockCount() > 0);
    CHECK(rig.engine.master().nonFiniteSampleCount() == 0);
    rig.engine.setAcousticsSink(nullptr);
}
