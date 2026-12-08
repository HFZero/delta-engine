// Instrument capacity: the slot table holds EngineConfig::maxInstruments (1024) instruments; the audio thread walks only
// the occupied range and still does not allocate with hundreds of instruments loaded.
#include "AllocCounter.h"
#include "Rig.h"

using namespace dtest;

TEST_CASE("capacity: hundreds of instruments load, play and stay allocation free", "[engine][capacity]")
{
    static_assert(delta::EngineConfig::maxInstruments >= 1024, "the Cubase template needs hundreds of slots");
    static_assert(delta::AcousticsSink::maxSources >= delta::EngineConfig::maxInstruments, "acoustics must cover every slot");
    Rig rig;
    constexpr int count = 300;
    for (int i = 0; i < count; ++i)
        REQUIRE(isOk(rig.load("I" + juce::String(i))));
    CHECK(rig.engine.liveCount() == count);
    CHECK(rig.engine.slotHighWater() == count);

    // A note on a slot above the old 64 and above 255 (slot ids are 16-bit now) reaches its own instrument.
    for (auto* tok : { "I70", "I299" })
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":")" + juce::String(tok)
                              + R"(","events":[{"at":0,"type":"noteOn","channel":1,"note":60,"velocity":100}]})")));
    std::vector<float> l(128), r(128);
    float* ch[2] = { l.data(), r.data() };
    for (int i = 0; i < 4; ++i) rig.engine.process(ch, 2, 128);
    {
        ScopedAllocTracking guard;
        for (int i = 0; i < 20; ++i)
            rig.engine.process(ch, 2, 128);
        CHECK(guard.count() == 0);
    }
    CHECK(firstNonZero(l) != -1);
}

TEST_CASE("capacity: the table is exhausted at the limit and a freed slot is reused", "[engine][capacity]")
{
    Rig rig;
    for (int i = 0; i < delta::EngineConfig::maxInstruments; ++i)
        REQUIRE(isOk(rig.load("I" + juce::String(i))));
    CHECK(errCode(rig.load("over")) == "too_many_instruments");
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"instrument.unload","token":"I500"})")));
    CHECK(isOk(rig.load("again")));
    CHECK(rig.engine.slotHighWater() == delta::EngineConfig::maxInstruments);
    // Unloading the top slots shrinks the audio range again.
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"instrument.unload","token":"I1023"})")));
    CHECK(rig.engine.slotHighWater() == delta::EngineConfig::maxInstruments - 1);
}
