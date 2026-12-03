// Per-instrument init events: instrument.init.set / get / clear / apply, automatic send after load, restore and
// template load, persistence across an engine restart, the "initApplied" event.
#include "AllocCounter.h"
#include "Rig.h"
#include "core/TestSineProcessor.h"
#include <chrono>
#include <thread>

using namespace dtest;

namespace
{
struct Sink final : delta::EventSink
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

    std::vector<juce::var> ofKind(const char* kind)
    {
        std::lock_guard<std::mutex> l(m);
        std::vector<juce::var> out;
        for (auto& e : events)
            if (e["event"].toString() == kind)
                out.push_back(e);
        return out;
    }
    /** Waits (hub thread is asynchronous) until `n` events of `kind` have arrived. */
    std::vector<juce::var> waitFor(const char* kind, size_t n)
    {
        for (int i = 0; i < 300; ++i)
        {
            auto v = ofKind(kind);
            if (v.size() >= n)
                return v;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return ofKind(kind);
    }
};

const char* cello = R"([{"type":"cc","channel":1,"controller":29,"value":0},{"type":"cc","channel":1,"controller":34,"value":0},
  {"type":"cc","channel":1,"controller":14,"value":0},{"type":"cc","channel":1,"controller":10,"value":64},
  {"type":"cc","channel":1,"controller":31,"value":64},{"type":"cc","channel":1,"controller":25,"value":127}])";

juce::var setInit(Rig& r, const juce::String& token, const juce::String& events, const juce::String& extra = {})
{
    return r.send(R"({"id":1,"cmd":"instrument.init.set","token":")" + token + R"(","events":)" + events + extra + "}");
}

float gainOf(Rig& rig, const juce::String& token)
{
    float g = -1.0f;
    rig.controller.withProcessor(token, [&](juce::AudioProcessor& p) { g = static_cast<delta::TestSineProcessor&>(p).getGain(); });
    return g;
}

void setGain(Rig& rig, const juce::String& token, float g)
{
    rig.controller.withProcessor(token, [&](juce::AudioProcessor& p) { static_cast<delta::TestSineProcessor&>(p).setGain(g); });
}

void renderBlocks(Rig& r, int blocks = 4)
{
    std::vector<float> l, rr;
    r.render(128 * blocks, l, rr);
}

std::vector<int> ccControllers(const std::vector<juce::var>& played)
{
    std::vector<int> out;
    for (auto& e : played)
        if (e["type"].toString() == "cc")
            out.push_back(static_cast<int>(e["controller"]));
    return out;
}
} // namespace

TEST_CASE("init: set / get / clear, validation, backups", "[init]")
{
    Rig r;
    auto got = r.send(R"({"id":1,"cmd":"instrument.init.get","token":"SM_Vc_Solo"})");
    REQUIRE(isOk(got));
    CHECK(got["exists"] == juce::var(false));
    CHECK(got["events"].size() == 0);

    auto set = setInit(r, "SM_Vc_Solo", cello, R"(,"delayMs":250)");
    REQUIRE(isOk(set)); // the token need not be loaded
    CHECK(static_cast<int>(set["count"]) == 6);
    CHECK(set["previousBackup"].isVoid());
    CHECK(juce::File(set["path"].toString()).existsAsFile());

    got = r.send(R"({"id":1,"cmd":"instrument.init.get","token":"SM_Vc_Solo"})");
    CHECK(got["exists"] == juce::var(true));
    CHECK(static_cast<int>(got["delayMs"]) == 250);
    REQUIRE(got["events"].size() == 6);
    CHECK(static_cast<int>(got["events"][5]["controller"]) == 25);
    CHECK(static_cast<int>(got["events"][5]["value"]) == 127);

    auto again = setInit(r, "SM_Vc_Solo", R"([{"type":"pitchBend","channel":2,"value":8192},{"type":"param","id":"gain","value":0.5}])");
    REQUIRE(isOk(again));
    REQUIRE(again["previousBackup"].isString());
    CHECK(juce::File(again["previousBackup"].toString()).existsAsFile());
    got = r.send(R"({"id":1,"cmd":"instrument.init.get","token":"SM_Vc_Solo"})");
    CHECK(got["events"].size() == 2);
    CHECK(static_cast<int>(got["delayMs"]) == 0);

    auto cleared = r.send(R"({"id":1,"cmd":"instrument.init.clear","token":"SM_Vc_Solo"})");
    REQUIRE(isOk(cleared));
    CHECK(cleared["cleared"] == juce::var(true));
    CHECK(juce::File(cleared["previousBackup"].toString()).existsAsFile()); // never deleted
    CHECK(r.send(R"({"id":1,"cmd":"instrument.init.get","token":"SM_Vc_Solo"})")["exists"] == juce::var(false));
    CHECK(r.send(R"({"id":1,"cmd":"instrument.init.clear","token":"SM_Vc_Solo"})")["cleared"] == juce::var(false));

    // validation: all-or-nothing, notes and `at` are not init events
    CHECK(errCode(setInit(r, "T", R"([{"type":"noteOn","channel":1,"note":60}])")) == "invalid_field");
    CHECK(errCode(setInit(r, "T", R"([{"type":"cc","channel":1,"controller":1,"value":1,"at":5}])")) == "invalid_field");
    CHECK(errCode(setInit(r, "T", R"([{"type":"cc","channel":17,"controller":1,"value":1}])")) == "invalid_field");
    CHECK(errCode(setInit(r, "T", R"([{"type":"cc","channel":1,"controller":1,"value":128}])")) == "invalid_field");
    CHECK(errCode(setInit(r, "T", R"([{"type":"param","id":"gain","value":2}])")) == "invalid_field");
    CHECK(errCode(r.send(R"({"id":1,"cmd":"instrument.init.set","token":"T"})")) == "missing_field");
    CHECK(errCode(setInit(r, "bad token", "[]")) == "invalid_token");
    CHECK(errCode(setInit(r, "T", "[]", R"(,"delayMs":60001)")) == "invalid_field");
    CHECK_FALSE(r.store.initFileFor("T").existsAsFile());
}

TEST_CASE("init: events reach the plugin after instrument.load", "[init]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played | delta::topic::instruments);
    REQUIRE(isOk(setInit(r, "SM_Vc_Solo", cello)));

    auto loaded = r.load("SM_Vc_Solo");
    REQUIRE(isOk(loaded));
    CHECK(static_cast<int>(loaded["init"]["applied"]) == 6);
    CHECK(static_cast<int>(loaded["init"]["failed"]) == 0);
    renderBlocks(r);

    const auto played = sink->waitFor("played", 6);
    REQUIRE(played.size() == 6);
    CHECK(ccControllers(played) == std::vector<int> { 29, 34, 14, 10, 31, 25 }); // in the stored order
    for (auto& e : played)
    {
        CHECK(e["token"].toString() == "SM_Vc_Solo");
        CHECK(static_cast<int>(e["channel"]) == 1);
    }
    CHECK(static_cast<int>(played[3]["value"]) == 64);
    CHECK(static_cast<int>(played[5]["value"]) == 127);

    auto ev = sink->waitFor("initApplied", 1);
    REQUIRE(ev.size() == 1);
    CHECK(ev[0]["token"].toString() == "SM_Vc_Solo");
    CHECK(ev[0]["source"].toString() == "load");
    CHECK(static_cast<int>(ev[0]["applied"]) == 6);

    // a token without init events: no "init" in the reply, no event
    auto plain = r.load("Plain");
    REQUIRE(isOk(plain));
    CHECK_FALSE(plain.hasProperty("init"));
    CHECK(sink->ofKind("initApplied").size() == 1);
}

TEST_CASE("init: param events and apply after restore; apply command and delay", "[init]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played | delta::topic::instruments);
    REQUIRE(isOk(r.load("T")));
    setGain(r, "T", 0.9f);
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"instrument.state.save","token":"T"})")));

    REQUIRE(isOk(setInit(r, "T", R"([{"type":"param","id":"gain","value":0.25},{"type":"cc","channel":3,"controller":7,"value":99}])")));
    auto restored = r.send(R"({"id":1,"cmd":"instrument.state.restore","token":"T"})");
    REQUIRE(isOk(restored));
    CHECK(static_cast<int>(restored["init"]["applied"]) == 2);
    renderBlocks(r);
    CHECK(gainOf(r, "T") == 0.25f); // init came after the restored state (which had 0.9)
    auto played = sink->waitFor("played", 1);
    REQUIRE(played.size() == 1);
    CHECK(static_cast<int>(played[0]["channel"]) == 3);
    CHECK(sink->waitFor("initApplied", 1)[0]["source"].toString() == "restore");

    // explicit re-send, with a delay: scheduled at a future engine position
    setGain(r, "T", 0.7f);
    const auto now = r.engine.position();
    auto applied = r.send(R"({"id":1,"cmd":"instrument.init.apply","token":"T","delayMs":100})");
    REQUIRE(isOk(applied));
    CHECK(static_cast<int>(applied["applied"]) == 2);
    CHECK(static_cast<int>(applied["delayMs"]) == 100);
    renderBlocks(r, 8); // 1024 samples = 21 ms: not due yet
    CHECK(gainOf(r, "T") == 0.7f);
    renderBlocks(r, 60); // past 100 ms (4800 samples)
    CHECK(gainOf(r, "T") == 0.25f);
    played = sink->waitFor("played", 2);
    REQUIRE(played.size() == 2);
    CHECK(static_cast<juce::int64>(played[1]["at"]) >= now + 4800);
    CHECK(sink->waitFor("initApplied", 2)[1]["source"].toString() == "apply");

    // unknown parameter ids fail per event, the rest still goes out
    REQUIRE(isOk(setInit(r, "T", R"([{"type":"param","id":"nope","value":0.5},{"type":"cc","channel":1,"controller":1,"value":1}])")));
    auto partial = r.send(R"({"id":1,"cmd":"instrument.init.apply","token":"T"})");
    REQUIRE(isOk(partial));
    CHECK(static_cast<int>(partial["applied"]) == 1);
    CHECK(static_cast<int>(partial["failed"]) == 1);
    CHECK(partial["errors"].size() == 1);

    CHECK(errCode(r.send(R"({"id":1,"cmd":"instrument.init.apply","token":"NotLoaded"})")) == "not_loaded");
    // nothing stored: nothing sent
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"instrument.init.clear","token":"T"})")));
    auto none = r.send(R"({"id":1,"cmd":"instrument.init.apply","token":"T"})");
    REQUIRE(isOk(none));
    CHECK(none["exists"] == juce::var(false));
    CHECK(static_cast<int>(none["applied"]) == 0);
}

TEST_CASE("init: template.save stores init events, template.load applies them once", "[init][template]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played | delta::topic::instruments);
    REQUIRE(isOk(r.load("A")));
    REQUIRE(isOk(r.load("B")));
    REQUIRE(isOk(setInit(r, "A", R"([{"type":"cc","channel":1,"controller":29,"value":0},{"type":"cc","channel":1,"controller":34,"value":0}])", R"(,"delayMs":10)")));

    auto saved = r.send(R"({"id":1,"cmd":"template.save","name":"film"})");
    REQUIRE(isOk(saved));
    auto doc = juce::JSON::parse(juce::File(saved["path"].toString()));
    CHECK(doc["instruments"][0]["init"]["events"].size() == 2);
    CHECK(static_cast<int>(doc["instruments"][0]["init"]["delayMs"]) == 10);
    CHECK_FALSE(doc["instruments"][1].hasProperty("init"));

    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"instrument.unload","token":"A"})")));
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"instrument.unload","token":"B"})")));
    // the stored init file is gone from play: the template's copy must still be applied
    bool had = false;
    REQUIRE(r.store.clearInit("A", had).isEmpty());

    auto job = r.send(R"({"id":1,"cmd":"template.load","name":"film"})");
    REQUIRE(isOk(job));
    juce::var status;
    for (int i = 0; i < 500; ++i)
    {
        status = r.send(R"({"id":1,"cmd":"template.status","jobId":")" + job["jobId"].toString() + R"("})");
        if (status["state"].toString() == "done")
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE(status["state"].toString() == "done");
    CHECK(status["failed"].size() == 0);
    CHECK(status["instruments"][0]["init"].toString() == "applied");
    CHECK(status["instruments"][1]["init"].toString() == "none");
    renderBlocks(r, 8);

    const auto played = sink->waitFor("played", 2);
    CHECK(played.size() == 2); // exactly once: load itself did not send them a second time
    CHECK(ccControllers(played) == std::vector<int> { 29, 34 });
    const auto ev = sink->waitFor("initApplied", 1);
    REQUIRE(ev.size() == 1);
    CHECK(ev[0]["source"].toString() == "template");
    CHECK(ev[0]["token"].toString() == "A");

    // a template without its own init falls back to the token's stored init events
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"instrument.unload","token":"A"})")));
    REQUIRE(isOk(setInit(r, "A", R"([{"type":"cc","channel":1,"controller":1,"value":5}])")));
    auto doc2 = juce::JSON::parse(juce::File(saved["path"].toString()));
    auto* inst = doc2["instruments"][0].getDynamicObject();
    inst->removeProperty("init");
    REQUIRE(juce::File(saved["path"].toString()).replaceWithText(juce::JSON::toString(doc2, false)));
    auto job2 = r.send(R"({"id":1,"cmd":"template.load","name":"film"})");
    REQUIRE(isOk(job2));
    for (int i = 0; i < 500; ++i)
    {
        status = r.send(R"({"id":1,"cmd":"template.status","jobId":")" + job2["jobId"].toString() + R"("})");
        if (status["state"].toString() == "done")
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    renderBlocks(r, 4);
    CHECK(sink->waitFor("played", 3).size() == 3);
}

TEST_CASE("init: survives an engine restart", "[init]")
{
    Rig first;
    REQUIRE(isOk(setInit(first, "SM_Vc_Solo", cello, R"(,"delayMs":20)")));
    const auto stateDir = first.store.directory();

    Rig second(48000.0, 128, nullptr, stateDir); // a new engine on the same state directory
    auto got = second.send(R"({"id":1,"cmd":"instrument.init.get","token":"SM_Vc_Solo"})");
    CHECK(got["exists"] == juce::var(true));
    CHECK(got["events"].size() == 6);
    CHECK(static_cast<int>(got["delayMs"]) == 20);

    auto sink = std::make_shared<Sink>();
    second.hub.subscribe(sink, delta::topic::played);
    auto loaded = second.load("SM_Vc_Solo");
    REQUIRE(isOk(loaded));
    CHECK(static_cast<int>(loaded["init"]["applied"]) == 6);
    renderBlocks(second, 16);
    CHECK(sink->waitFor("played", 6).size() == 6);
}

TEST_CASE("init: sending init events keeps the render path allocation free", "[init][realtime]")
{
    Rig r;
    REQUIRE(isOk(setInit(r, "T", R"([{"type":"param","id":"gain","value":0.25},{"type":"cc","channel":1,"controller":7,"value":99},{"type":"pitchBend","channel":1,"value":9000}])")));
    REQUIRE(isOk(r.load("T")));
    renderBlocks(r, 4); // table / first-use setup
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"instrument.init.apply","token":"T"})")));
    std::vector<float> l(128), rr(128);
    float* ch[2] = { l.data(), rr.data() };
    ScopedAllocTracking guard;
    for (int i = 0; i < 40; ++i)
        r.engine.process(ch, 2, 128);
    CHECK(guard.count() == 0);
}
