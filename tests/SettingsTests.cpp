#include "Rig.h"
#include "core/EngineSettings.h"

using namespace dtest;

TEST_CASE("engine settings file: round trip, bad values dropped, missing file is empty", "[settings]")
{
    TempDir tmp;
    const auto f = tmp.dir.getChildFile("engine-settings.json");
    CHECK(!delta::EngineSettings::load(f).bufferSize);
    delta::EngineSettings s;
    s.bufferSize = 256;
    s.renderThreads = 6;
    REQUIRE(s.save(f).isEmpty());
    const auto l = delta::EngineSettings::load(f);
    CHECK(l.bufferSize == 256);
    CHECK(l.renderThreads == 6);
    f.replaceWithText(R"({"bufferSize":3,"renderThreads":99})");
    const auto bad = delta::EngineSettings::load(f);
    CHECK(!bad.bufferSize);
    CHECK(!bad.renderThreads);
    f.replaceWithText("not json");
    juce::String err;
    delta::EngineSettings::load(f, &err);
    CHECK(err.isNotEmpty());
}

TEST_CASE("engine.settings.get / set: applies, validates and persists", "[settings]")
{
    Rig rig;
    TempDir tmp;
    const auto f = tmp.dir.getChildFile("engine-settings.json");
    int applied = 0;
    rig.controller.setSettingsHooks({ f,
                                      [&](int size) { applied = size; return juce::String(); },
                                      [] { return std::vector<int> { 64, 128, 256, 512 }; } });
    auto g = rig.send(R"({"id":1,"cmd":"engine.settings.get"})");
    REQUIRE(isOk(g));
    CHECK(static_cast<int>(g["renderThreads"]) == 1);
    CHECK(g["availableBufferSizes"].size() == 4);

    CHECK(errCode(rig.send(R"({"id":1,"cmd":"engine.settings.set"})")) == "missing_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"engine.settings.set","bufferSize":300})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"engine.settings.set","renderThreads":99})")) == "invalid_field");
    CHECK(applied == 0);

    auto r = rig.send(R"({"id":1,"cmd":"engine.settings.set","bufferSize":256,"renderThreads":6})");
    REQUIRE(isOk(r));
    CHECK(applied == 0); // not applied live by default: saved, effective at the next start
    CHECK(static_cast<bool>(r["restartRequired"]));
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"engine.settings.set","bufferSize":256,"live":true})")));
    CHECK(applied == 256);
    CHECK(static_cast<int>(r["renderThreads"]) == 6);
    CHECK(static_cast<int>(r["saved"]["bufferSize"]) == 256);
    const auto onDisk = delta::EngineSettings::load(f);
    CHECK(onDisk.bufferSize == 256);
    CHECK(onDisk.renderThreads == 6);

    // a later partial set keeps the other saved field
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"engine.settings.set","renderThreads":4})")));
    const auto again = delta::EngineSettings::load(f);
    CHECK(again.bufferSize == 256);
    CHECK(again.renderThreads == 4);
}

TEST_CASE("engine.settings.set reports a device that refuses the buffer and saves nothing", "[settings]")
{
    Rig rig;
    TempDir tmp;
    const auto f = tmp.dir.getChildFile("engine-settings.json");
    rig.controller.setSettingsHooks({ f, [](int) { return juce::String("device busy"); }, nullptr });
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"engine.settings.set","bufferSize":512,"live":true})")) == "internal_error");
    CHECK(!f.existsAsFile());
}
