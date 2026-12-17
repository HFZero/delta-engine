// Performer: technique routing, profile translation of composer controllers, keyswitches, mix group.
#include "Rig.h"
#include <catch2/catch_approx.hpp>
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
    std::vector<juce::var> played(const juce::String& token, size_t n)
    {
        for (int i = 0; i < 300; ++i)
        {
            std::vector<juce::var> out;
            {
                std::lock_guard<std::mutex> l(m);
                for (auto& e : events)
                    if (e["event"].toString() == "played" && e["token"].toString() == token)
                        out.push_back(e);
            }
            if (out.size() >= n)
                return out;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return {};
    }
};

// Modelled-like part A (always + controller technique) and sampler-like part B (keyswitches, CC11 -> CC1, no vibrato/mics).
const char* define = R"({"id":1,"cmd":"performer.define","name":"fl","leader":"A","parts":[
 {"token":"A","profile":{"profile_id":"a","expression":{"dynamics":{"translate":{"from_cc":11,"to_cc":11,"forward_original":true}},
    "vibrato":{"target":{"type":"cc","number":1}}},
   "mics":{"channels":[{"composer_cc":109,"native":{"type":"cc","number":109}},{"composer_cc":110,"native":null}]},
   "techniques":[{"id":"ord","path":"Ord","support":"native","select":{"method":"always"}},
                 {"id":"flz","path":"Flz","support":"native","select":{"method":"controller","target":{"type":"cc","number":15},"value":127,"reset":0}}]},"x":0},
 {"token":"B","profile":{"profile_id":"b","expression":{"dynamics":{"translate":{"from_cc":11,"to_cc":1,"forward_original":false}},
    "vibrato":{"target":null}},
   "techniques":[{"id":"stac","path":"Stac","support":"native","select":{"method":"keyswitch","note":38},"overlap":"global_state"},
                 {"id":"keyc","path":"KeyC","support":"native","select":{"method":"keyswitch","note":45},"overlap":"global_state"},
                 {"id":"ram","path":"TongueRam","support":"unsupported"}]}}
 ]})";

void two(Rig& r)
{
    REQUIRE(isOk(r.load("A")));
    REQUIRE(isOk(r.load("B")));
    auto d = r.send(define);
    REQUIRE(isOk(d));
}

void flush(Rig& r) { std::vector<float> l, rr; r.render(128 * 4, l, rr); }
juce::var sched(Rig& r, const juce::String& events)
{
    return r.send(R"({"id":2,"cmd":"performer.events.schedule","name":"fl","events":)" + events + "}");
}
} // namespace

TEST_CASE("performer: notes go to the part that holds the technique", "[performer]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played);
    two(r);
    auto reply = sched(r, R"([{"at":"now","type":"noteOn","note":60,"velocity":90},
        {"at":"now","type":"noteOn","note":62,"velocity":90,"technique":"Stac"},
        {"at":"now","type":"noteOff","note":60},{"at":"now","type":"noteOff","note":62}])");
    REQUIRE(isOk(reply));
    CHECK(reply["routed"][0]["part"].toString() == "A");
    CHECK(reply["routed"][1]["part"].toString() == "B");
    CHECK(static_cast<int>(reply["keyswitches"]) == 1);
    flush(r);
    const auto a = sink->played("A", 3); // CC15 reset (first note of the part), note on, note off
    const auto b = sink->played("B", 4); // KS on, KS off, note on, note off
    REQUIRE(a.size() == 3);
    REQUIRE(b.size() == 4);
    CHECK(static_cast<int>(b[0]["note"]) == 38);
    CHECK(b[0]["type"].toString() == "noteOn");
    CHECK(static_cast<int>(b[2]["note"]) == 62);
    CHECK(b[3]["type"].toString() == "noteOff"); // the noteOff followed its noteOn to part B
}

TEST_CASE("performer: the played stream names the technique and marks keyswitch notes", "[performer][played]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played);
    two(r);
    REQUIRE(isOk(sched(r, R"([{"at":"now","type":"noteOn","note":60,"velocity":90},
        {"at":"now","type":"noteOn","note":62,"velocity":90,"technique":"Stac"},
        {"at":"now","type":"noteOff","note":60},{"at":"now","type":"noteOff","note":62}])")));
    flush(r);
    const auto a = sink->played("A", 3);
    const auto b = sink->played("B", 4);
    REQUIRE(a.size() == 3);
    REQUIRE(b.size() == 4);
    // the keyswitch (38) is marked and carries no technique; the note (62) carries its technique and no ks flag
    const auto isOn = [](const juce::var& e, int note) { return e["type"].toString() == "noteOn" && static_cast<int>(e["note"]) == note; };
    const juce::var* ks = nullptr;
    const juce::var* nt = nullptr;
    for (auto& e : b)
    {
        if (isOn(e, 38)) ks = &e;
        if (isOn(e, 62)) nt = &e;
    }
    REQUIRE(ks != nullptr);
    REQUIRE(nt != nullptr);
    CHECK(ks->hasProperty("ks"));
    for (auto& e : b)
        if (e["type"].toString() == "noteOff" && static_cast<int>(e["note"]) == 38)
            CHECK(e.hasProperty("ks")); // the keyswitch's own noteOff is marked too
    CHECK(!ks->hasProperty("technique"));
    CHECK((*nt)["technique"].toString() == "stac");
    CHECK((*nt)["path"].toString() == "Stac");
    CHECK(!nt->hasProperty("ks"));
    CHECK(!nt->hasProperty("fallback"));
    CHECK(a[1]["technique"].toString() == "ord");             // default technique of A, exact route
    for (auto& e : b)
        if (e["type"].toString() == "noteOff")
            CHECK(!e.hasProperty("technique")); // noteOff carries none
    // a raw event (no technique) looks as before
    auto raw = r.send(R"({"id":3,"cmd":"events.schedule","token":"A","events":[{"at":"now","type":"noteOn","channel":1,"note":70,"velocity":80}]})");
    REQUIRE(isOk(raw));
    flush(r);
    const auto a2 = sink->played("A", 4);
    REQUIRE(a2.size() >= 4);
    CHECK(!a2.back().hasProperty("technique"));
    // client-supplied tags on a raw event; a bad value is rejected, nothing is queued
    auto tagged = r.send(R"({"id":4,"cmd":"events.schedule","token":"A","events":[{"at":"now","type":"noteOn","channel":1,"note":71,"velocity":80,"technique":"trem","fallback":true}]})");
    REQUIRE(isOk(tagged));
    flush(r);
    const auto a3 = sink->played("A", 5);
    REQUIRE(a3.size() >= 5);
    CHECK(a3.back()["technique"].toString() == "trem");
    CHECK(!a3.back().hasProperty("path"));
    CHECK(a3.back().hasProperty("fallback"));
    CHECK(!isOk(r.send(R"({"id":5,"cmd":"events.schedule","token":"A","events":[{"at":"now","type":"noteOn","channel":1,"note":72,"ks":"yes"}]})")));
    CHECK(!isOk(r.send(R"({"id":6,"cmd":"events.schedule","token":"A","events":[{"at":"now","type":"noteOn","channel":1,"note":72,"technique":""}]})")));
}

TEST_CASE("performer: keyswitch is sent only when the part's state changes", "[performer]")
{
    Rig r;
    two(r);
    auto first = sched(r, R"([{"at":"now","type":"noteOn","note":60,"technique":"Stac"},{"at":"now","type":"noteOff","note":60}])");
    CHECK(static_cast<int>(first["keyswitches"]) == 1);
    auto again = sched(r, R"([{"at":"now","type":"noteOn","note":61,"technique":"Stac"},{"at":"now","type":"noteOff","note":61}])");
    CHECK(static_cast<int>(again["keyswitches"]) == 0);
    auto other = sched(r, R"([{"at":"now","type":"noteOn","note":61,"technique":"KeyC"},{"at":"now","type":"noteOff","note":61}])");
    CHECK(static_cast<int>(other["keyswitches"]) == 1);
}

TEST_CASE("performer: composer CCs are translated per profile", "[performer]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played);
    two(r);
    REQUIRE(isOk(sched(r, R"([{"at":"now","type":"cc","controller":11,"value":80},{"at":"now","type":"cc","controller":1,"value":30},
        {"at":"now","type":"cc","controller":109,"value":100},{"at":"now","type":"cc","controller":110,"value":50}])")));
    flush(r);
    const auto a = sink->played("A", 3);
    REQUIRE(a.size() == 3); // CC11, CC1, CC109 (CC110 has no native control and is dropped)
    CHECK(static_cast<int>(a[0]["controller"]) == 11);
    CHECK(static_cast<int>(a[1]["controller"]) == 1);
    CHECK(static_cast<int>(a[2]["controller"]) == 109);
    const auto b = sink->played("B", 1); // only the translated dynamics: 11 -> 1, original not forwarded
    REQUIRE(b.size() == 1);
    CHECK(static_cast<int>(b[0]["controller"]) == 1);
    CHECK(static_cast<int>(b[0]["value"]) == 80);
}

TEST_CASE("performer: controller techniques set and reset", "[performer]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played);
    two(r);
    REQUIRE(isOk(sched(r, R"([{"at":"now","type":"noteOn","note":60,"technique":"Flz"},{"at":"now","type":"noteOff","note":60},
        {"at":"now","type":"noteOn","note":62},{"at":"now","type":"noteOff","note":62}])")));
    flush(r);
    const auto a = sink->played("A", 6);
    REQUIRE(a.size() == 6); // CC15=127, on, off, CC15=0, on, off
    CHECK(static_cast<int>(a[0]["controller"]) == 15);
    CHECK(static_cast<int>(a[0]["value"]) == 127);
    CHECK(static_cast<int>(a[3]["controller"]) == 15);
    CHECK(static_cast<int>(a[3]["value"]) == 0);
}

TEST_CASE("performer: an unavailable technique falls back to the default and says so", "[performer]")
{
    Rig r;
    two(r);
    auto reply = sched(r, R"([{"at":"now","type":"noteOn","note":60,"technique":"TongueRam"},{"at":"now","type":"noteOff","note":60}])");
    REQUIRE(isOk(reply));
    CHECK(static_cast<bool>(reply["routed"][0]["fallback"]));
    CHECK(reply["routed"][0]["part"].toString() == "A");
    CHECK(reply["warnings"].isArray());
    CHECK(errCode(r.send(R"({"id":1,"cmd":"performer.events.schedule","name":"nope","events":[]})")) == "invalid_field");
    CHECK(errCode(sched(r, R"([{"at":"now","type":"bogus"}])")) == "invalid_field");
}

TEST_CASE("performer: parts mix into the leader without losing or doubling signal", "[performer]")
{
    auto peak = [](bool grouped) {
        Rig r;
        REQUIRE(isOk(r.load("A")));
        REQUIRE(isOk(r.load("B")));
        if (grouped)
            REQUIRE(isOk(r.send(define)));
        for (auto* t : { "A", "B" })
            REQUIRE(isOk(r.send(juce::String(R"({"id":3,"cmd":"events.schedule","token":")") + t + R"(","events":[{"at":"now","type":"noteOn","channel":1,"note":69,"velocity":100}]})")));
        std::vector<float> l, rr;
        r.render(4800, l, rr);
        float p = 0;
        for (auto v : l) p = std::max(p, std::abs(v));
        return p;
    };
    const float plain = peak(false), grouped = peak(true);
    CHECK(plain > 0.0f);
    CHECK(std::abs(grouped - plain) <= 0.001f * plain);
}

TEST_CASE("performer: persisted definition reloads", "[performer]")
{
    Rig r;
    two(r);
    CHECK(r.store.directory().getChildFile("fl.performer.json").existsAsFile());
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"performer.remove","name":"fl"})")));
    auto loaded = r.send(R"({"id":1,"cmd":"performer.load","name":"fl"})");
    REQUIRE(isOk(loaded));
    CHECK(loaded["parts"].getArray()->size() == 2);
    CHECK(static_cast<int>(loaded["mixedIntoLeader"]) == 1);
}

TEST_CASE("performer: a keyswitch with select.before presses the reset keyswitch first, once per change", "[performer]")
{
    // Samplemodeling strings latch articulation keyswitches; C1 (36) resets the script before another articulation is pressed.
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played);
    REQUIRE(isOk(r.load("S")));
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"performer.define","name":"vn","leader":"S","parts":[
 {"token":"S","profile":{"profile_id":"s","techniques":[
   {"id":"ord","path":"Ord","select":{"method":"keyswitch","note":36,"velocity":127}},
   {"id":"pizz","path":"Pizz","select":{"method":"keyswitch","note":41,"velocity":127,"before":36}},
   {"id":"trem","path":"Trem","select":{"method":"keyswitch","note":40,"velocity":127,"before":36}}]}}]})")));
    auto reply = r.send(R"({"id":2,"cmd":"performer.events.schedule","name":"vn","events":[
        {"at":"now","type":"noteOn","note":60,"technique":"Pizz"},{"at":"now","type":"noteOff","note":60},
        {"at":"now","type":"noteOn","note":62,"technique":"Trem"},{"at":"now","type":"noteOff","note":62},
        {"at":"now","type":"noteOn","note":64,"technique":"Ord"},{"at":"now","type":"noteOff","note":64}]})");
    REQUIRE(isOk(reply));
    CHECK(static_cast<int>(reply["keyswitches"]) == 5); // 36+41, 36+40, 36
    flush(r);
    const auto s = sink->played("S", 16);
    REQUIRE(s.size() == 16);
    juce::Array<int> ons;
    for (auto& e : s)
        if (e["type"].toString() == "noteOn")
            ons.add(static_cast<int>(e["note"]));
    CHECK(ons == juce::Array<int>({ 36, 41, 60, 36, 40, 62, 36, 64 }));
    CHECK(static_cast<int>(s[0]["velocity"]) == 127);
}

TEST_CASE("performer: up to 32 parts", "[performer]")
{
    Rig r;
    auto def = [](int n) {
        juce::String p;
        for (int i = 0; i < n; ++i)
            p << (i ? "," : "") << R"({"token":"P)" << i << R"(","profile":{"profile_id":"p","techniques":[{"id":"t)" << i << R"(","path":"Ord"}]}})";
        return juce::String(R"({"id":1,"cmd":"performer.define","name":"big","leader":"P0","parts":[)") + p + "]}";
    };
    for (int i = 0; i < 33; ++i)
        REQUIRE(isOk(r.load("P" + juce::String(i))));
    CHECK(isOk(r.send(def(32))));
    CHECK(errCode(r.send(def(33))) == "invalid_field");
}

TEST_CASE("performer: a technique whose part is not loaded plays on a loaded part and names the missing part", "[performer]")
{
    Rig r;
    REQUIRE(isOk(r.load("A"))); // B (Stac, KeyC) is not loaded: the engine's instrument limit
    REQUIRE(isOk(r.send(define)));
    auto reply = sched(r, R"([{"at":"now","type":"noteOn","note":60,"technique":"Stac"},{"at":"now","type":"noteOff","note":60}])");
    REQUIRE(isOk(reply));
    CHECK(reply["routed"][0]["part"].toString() == "A");
    CHECK(static_cast<bool>(reply["routed"][0]["fallback"]));
    CHECK(reply["routed"][0]["unloaded"].toString() == "B");
    CHECK_FALSE(reply.hasProperty("errors"));
    CHECK(reply["warnings"].isArray());

    // A technique held by a loaded part is not marked.
    auto ok = sched(r, R"([{"at":"now","type":"noteOn","note":61,"technique":"Flz"},{"at":"now","type":"noteOff","note":61}])");
    CHECK(ok["routed"][0]["part"].toString() == "A");
    CHECK_FALSE(ok["routed"][0].hasProperty("unloaded"));
}

TEST_CASE("performer: a technique with a note range does not play outside it", "[performer]")
{
    Rig r;
    REQUIRE(isOk(r.load("A")));
    REQUIRE(isOk(r.load("B")));
    // KeyC sounds only on notes 40..50 (like a slap that exists only in the low register); outside the range the default plays.
    juce::String d = define;
    d = d.replace(R"("id":"keyc","path":"KeyC")", R"("id":"keyc","range":{"low":40,"high":50},"path":"KeyC")");
    REQUIRE(isOk(r.send(d)));
    auto in = sched(r, R"([{"at":"now","type":"noteOn","note":45,"technique":"KeyC"},{"at":"now","type":"noteOff","note":45}])");
    CHECK(in["routed"][0]["part"].toString() == "B");
    CHECK_FALSE(in["routed"][0].hasProperty("out_of_range"));
    auto out = sched(r, R"([{"at":"now","type":"noteOn","note":60,"technique":"KeyC"},{"at":"now","type":"noteOff","note":60}])");
    CHECK(out["routed"][0]["part"].toString() == "A");
    CHECK(static_cast<bool>(out["routed"][0]["fallback"]));
    CHECK(out["routed"][0]["out_of_range"].toString() == "keyc");
    CHECK(out["warnings"].isArray());
    auto bad = r.send(d.replace(R"("low":40,"high":50)", R"("low":60,"high":50)"));
    CHECK(errCode(bad) == "invalid_field");
}

TEST_CASE("timbre: CC90-93 of a part are dropped unless they come from the timbre writer", "[performer][timbre]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played);
    REQUIRE(isOk(r.load("A")));
    REQUIRE(isOk(r.send(R"({"id":3,"cmd":"instrument.cc.drop.set","token":"A","controllers":[90,91,92,93]})")));
    // Direct events.schedule: foreign CC91 is dropped, the timbre writer's CC91 and any other CC pass.
    auto reply = r.send(R"({"id":4,"cmd":"events.schedule","token":"A","events":[
        {"at":"now","type":"cc","channel":1,"controller":91,"value":10},
        {"at":"now","type":"cc","channel":1,"controller":91,"value":20,"source":"timbre"},
        {"at":"now","type":"cc","channel":1,"controller":11,"value":30}]})");
    REQUIRE(isOk(reply));
    flush(r);
    const auto a = sink->played("A", 2);
    REQUIRE(a.size() == 2);
    CHECK(static_cast<int>(a[0]["controller"]) == 91);
    CHECK(static_cast<int>(a[0]["value"]) == 20);
    CHECK(static_cast<int>(a[1]["controller"]) == 11);
    // Clearing the list lets everything through again.
    REQUIRE(isOk(r.send(R"({"id":5,"cmd":"instrument.cc.drop.set","token":"A","controllers":[]})")));
}

TEST_CASE("performer: dynamics range maps composer CC11 onto the part's useful CC range", "[performer][output]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played);
    REQUIRE(isOk(r.load("T")));
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"performer.define","name":"tx","leader":"T","parts":[
      {"token":"T","profile":{"profile_id":"t","expression":{"dynamics":{"translate":{"from_cc":11,"to_cc":1,"forward_original":false}},"vibrato":null},
       "mix":{"dynamics_cc1_range":[40,127]},
       "techniques":[{"id":"ord","path":"Ord","support":"native","select":{"method":"always"}}]}}]})")));
    REQUIRE(isOk(r.send(R"({"id":2,"cmd":"performer.events.schedule","name":"tx","events":[
      {"at":"now","type":"cc","controller":11,"value":0},{"at":"now","type":"cc","controller":11,"value":64},{"at":"now","type":"cc","controller":11,"value":127}]})")));
    flush(r);
    const auto t = sink->played("T", 3);
    REQUIRE(t.size() == 3);
    CHECK(static_cast<int>(t[0]["controller"]) == 1);
    CHECK(static_cast<int>(t[0]["value"]) == 40);
    CHECK(static_cast<int>(t[1]["value"]) == 84);  // 40 + round(64 * 87 / 127)
    CHECK(static_cast<int>(t[2]["value"]) == 127);
}

TEST_CASE("performer: init applies the part's level offset; output pair without aux outputs falls back to main", "[performer][output]")
{
    auto peakOf = [](bool withOffset) {
        Rig r;
        REQUIRE(isOk(r.load("T")));
        const juce::String level = withOffset ? R"("level_offset_db":-6,"mix":{"native":{"output_pair":2},"width":0.5},)" : "";
        REQUIRE(isOk(r.send(R"({"id":1,"cmd":"performer.define","name":"lv","leader":"T","parts":[{"token":"T","profile":{"profile_id":"t",)" + level
                            + R"("expression":{"dynamics":{"translate":{"from_cc":11,"to_cc":11,"forward_original":false}},"vibrato":null},
          "techniques":[{"id":"ord","path":"Ord","support":"native","select":{"method":"always"}}]}}]})")));
        const auto init = r.send(R"({"id":2,"cmd":"performer.init","name":"lv"})");
        REQUIRE(isOk(init));
        if (withOffset) // the test engine has no aux outputs: the pair request is reported, not silently ignored
            CHECK(init["warnings"].size() == 1);
        REQUIRE(isOk(r.send(R"({"id":3,"cmd":"events.schedule","token":"T","events":[{"at":"now","type":"noteOn","channel":1,"note":69,"velocity":100}]})")));
        std::vector<float> l, rr;
        r.render(9600, l, rr);
        float p = 0;
        for (size_t i = 8000; i < l.size(); ++i) p = std::max(p, std::abs(l[i]));
        return p;
    };
    const float plain = peakOf(false), offset = peakOf(true);
    REQUIRE(plain > 0.1f);
    CHECK(offset / plain == Catch::Approx(0.5012f).margin(0.02f)); // -6 dB; width 0.5 leaves identical L / R unchanged
}

TEST_CASE("instrument.output.set is validated and reports the active pair", "[engine][output]")
{
    Rig r;
    REQUIRE(isOk(r.load("T")));
    const auto ok = r.send(R"({"id":1,"cmd":"instrument.output.set","token":"T","pair":3,"width":0.65})");
    REQUIRE(isOk(ok));
    CHECK(static_cast<int>(ok["pair"]) == 3);
    CHECK(static_cast<int>(ok["active"]) == 1); // no auxiliary outputs in this engine
    CHECK(static_cast<double>(ok["width"]) == Catch::Approx(0.65));
    CHECK_FALSE(isOk(r.send(R"({"id":2,"cmd":"instrument.output.set","token":"T"})")));
    CHECK_FALSE(isOk(r.send(R"({"id":3,"cmd":"instrument.output.set","token":"T","width":3})")));
    CHECK_FALSE(isOk(r.send(R"({"id":4,"cmd":"instrument.output.set","token":"T","pair":0})")));
    CHECK_FALSE(isOk(r.send(R"({"id":5,"cmd":"instrument.output.set","token":"nope","pair":2})")));
}

TEST_CASE("performer: a technique only an extension performer holds goes there, with its noteOff", "[performer][extensions]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played);
    REQUIRE(isOk(r.load("S")));
    REQUIRE(isOk(r.load("X")));
    const char* prof = R"("profile":{"profile_id":"p","expression":{"dynamics":{"translate":{"from_cc":11,"to_cc":11,"forward_original":false}},"vibrato":null},
      "techniques":[{"id":"%s","path":"%s","support":"native","select":{"method":"always"}}]})";
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"performer.define","name":"tex","leader":"X","parts":[{"token":"X",)" + juce::String::formatted(prof, "ct", "CLeg_Trtt") + "}]}")));
    REQUIRE(isOk(r.send(R"({"id":2,"cmd":"performer.define","name":"sec","leader":"S","default":"Ord","extensions":["tex"],"parts":[{"token":"S",)" + juce::String::formatted(prof, "ord", "Ord") + "}]}")));
    const auto reply = r.send(R"({"id":3,"cmd":"performer.events.schedule","name":"sec","events":[
      {"at":"now","type":"cc","controller":11,"value":70},
      {"at":"now","type":"noteOn","note":60,"velocity":90},
      {"at":"now","type":"noteOn","note":62,"velocity":90,"technique":"CLeg_Trtt"},
      {"at":"now","type":"noteOff","note":60},{"at":"now","type":"noteOff","note":62}]})");
    REQUIRE(isOk(reply));
    CHECK(reply["routed"].size() == 1);
    CHECK(reply["routed"][0]["part"].toString() == "S");
    REQUIRE(reply["extended"].size() == 1);
    CHECK(reply["extended"][0]["performer"].toString() == "tex");
    flush(r);
    const auto x = sink->played("X", 3); // CC11 reached the extension, then its noteOn and noteOff
    REQUIRE(x.size() == 3);
    CHECK(x[1]["type"].toString() == "noteOn");
    CHECK(static_cast<int>(x[1]["note"]) == 62);
    CHECK(x[2]["type"].toString() == "noteOff");
    const auto s = sink->played("S", 3);
    REQUIRE(s.size() == 3);
    for (auto& e : s) CHECK(static_cast<int>(e.hasProperty("note") ? static_cast<int>(e["note"]) : 60) == 60);
}

TEST_CASE("performer: init sends a part's init_cc raw, to that part only", "[performer][output]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played);
    two(r);
    // `two` defined performer fl without init_cc; redefine with it on B only
    REQUIRE(isOk(r.send(R"({"id":5,"cmd":"performer.define","name":"ic","leader":"B","parts":[
      {"token":"B","init_cc":[{"controller":11,"value":127}],"profile":{"profile_id":"b","expression":{"dynamics":{"translate":{"from_cc":11,"to_cc":1,"forward_original":false}},"vibrato":null},
       "techniques":[{"id":"ord","path":"Ord","support":"native","select":{"method":"always"}}]}}]})")));
    REQUIRE(isOk(r.send(R"({"id":6,"cmd":"performer.init","name":"ic"})")));
    flush(r);
    const auto b = sink->played("B", 1);
    REQUIRE(b.size() == 1);
    CHECK(static_cast<int>(b[0]["controller"]) == 11);
    CHECK(static_cast<int>(b[0]["value"]) == 127);
}


TEST_CASE("performer: a string section routes Ensemble and Chamber layers by section token", "[performer]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played);
    REQUIRE(isOk(r.load("SM_En_Vln1")));
    for (const char* tok : { "SM_Ch_A_Vln1", "SM_Ch_B_Vln1", "SM_Ch_C_Vln1" })
        REQUIRE(isOk(r.load(tok)));
    const auto path = juce::File(DELTA_SOURCE_DIR).getChildFile("performers/section_vln1.performer.json").getFullPathName();
    auto loaded = r.send(R"({"id":1,"cmd":"performer.load","name":"section_vln1","path":")" + path.replace("\\", "\\\\") + R"("})");
    REQUIRE(isOk(loaded));
    CHECK(loaded["parts"].getArray()->size() == 4);
    auto reply = r.send(R"({"id":2,"cmd":"performer.events.schedule","name":"section_vln1","events":[
        {"at":"now","type":"noteOn","note":67,"velocity":90},
        {"at":"now","type":"noteOn","note":69,"velocity":90,"technique":["Ch","Ord"]},
        {"at":"now","type":"noteOn","note":71,"velocity":90,"technique":["SecB","Trem"]},
        {"at":"now","type":"noteOn","note":72,"velocity":90,"technique":["Ens","Pizz"]},
        {"at":"now","type":"noteOn","note":74,"velocity":90,"technique":["Trem"]},
        {"at":"now","type":"noteOn","note":76,"velocity":90,"technique":["SecC","Pizz"]}]})");
    REQUIRE(isOk(reply));
    CHECK(reply["routed"][0]["part"].toString() == "SM_En_Vln1"); // no section token: the Ensemble (leader)
    CHECK(reply["routed"][1]["part"].toString() == "SM_Ch_A_Vln1"); // plain Ch = lane A
    CHECK(reply["routed"][2]["part"].toString() == "SM_Ch_B_Vln1"); // each divisi lane is its own instance
    CHECK(reply["routed"][2]["technique"].toString() == "secb_tremolo");
    CHECK(reply["routed"][3]["part"].toString() == "SM_En_Vln1");
    CHECK(reply["routed"][4]["part"].toString() == "SM_En_Vln1"); // plain Trem: Ensemble
    CHECK(reply["routed"][5]["part"].toString() == "SM_Ch_C_Vln1");
    for (int i = 0; i < 6; ++i)
        CHECK(reply["routed"][i]["exact"].operator bool());
}

TEST_CASE("performer: a part's velocity_curve maps note-on velocity but not the keyswitches", "[performer]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played);
    REQUIRE(isOk(r.load("T")));
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"performer.define","name":"vc","leader":"T","parts":[
      {"token":"T","velocity_curve":[[20,1],[90,60],[127,127]],"profile":{"profile_id":"t","expression":{"dynamics":{"translate":{"from_cc":11,"to_cc":11,"forward_original":true}}},
       "techniques":[{"id":"ord","path":"Ord","support":"native","select":{"method":"keyswitch","note":5,"velocity":100},"overlap":"global_state"}]}}]})")));
    REQUIRE(isOk(r.send(R"({"id":2,"cmd":"performer.events.schedule","name":"vc","events":[
      {"at":"now","type":"noteOn","note":40,"velocity":10},{"at":"now","type":"noteOff","note":40},
      {"at":"now","type":"noteOn","note":41,"velocity":55},{"at":"now","type":"noteOff","note":41},
      {"at":"now","type":"noteOn","note":42,"velocity":127},{"at":"now","type":"noteOff","note":42}]})")));
    flush(r);
    const auto t = sink->played("T", 8);
    std::map<int, int> on;
    for (const auto& e : t)
        if (e["type"].toString() == "noteOn")
            on[static_cast<int>(e["note"])] = static_cast<int>(e["velocity"]);
    CHECK(on[5] == 100);  // keyswitch velocity unchanged
    CHECK(on[40] == 1);   // below the first point: held flat
    CHECK(on[41] == 31);  // 1 + 59 * 35 / 70 = 30.5 -> 31
    CHECK(on[42] == 127);
    // invalid curves are refused
    CHECK(!isOk(r.send(R"({"id":3,"cmd":"performer.define","name":"bad","leader":"T","parts":[{"token":"T","velocity_curve":[[90,60],[40,20]],
      "profile":{"profile_id":"t","techniques":[{"id":"ord","path":"Ord","support":"native","select":{"method":"always"}}]}}]})")));
    CHECK(!isOk(r.send(R"({"id":4,"cmd":"performer.define","name":"bad","leader":"T","parts":[{"token":"T","velocity_curve":[[90,0],[127,127]],
      "profile":{"profile_id":"t","techniques":[{"id":"ord","path":"Ord","support":"native","select":{"method":"always"}}]}}]})")));
}

TEST_CASE("performer: a part's transpose shifts its notes (on and off) but not the keyswitches", "[performer]")
{
    Rig r;
    auto sink = std::make_shared<Sink>();
    r.hub.subscribe(sink, delta::topic::played);
    REQUIRE(isOk(r.load("T")));
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"performer.define","name":"tp","leader":"T","parts":[
      {"token":"T","transpose":12,"profile":{"profile_id":"t","expression":{"dynamics":{"translate":{"from_cc":11,"to_cc":11,"forward_original":true}}},
       "techniques":[{"id":"ord","path":"Ord","support":"native","select":{"method":"keyswitch","note":5},"overlap":"global_state"}]}}]})")));
    auto reply = r.send(R"({"id":2,"cmd":"performer.events.schedule","name":"tp","events":[
      {"at":"now","type":"noteOn","note":40,"velocity":90},{"at":"now","type":"noteOff","note":40}]})");
    REQUIRE(isOk(reply));
    flush(r);
    const auto t = sink->played("T", 4); // KS on/off and note on/off; the KS release may land after the note
    REQUIRE(t.size() == 4);
    int ks = 0, notes = 0;
    for (const auto& e : t)
    {
        const int n = static_cast<int>(e["note"]);
        if (n == 5) ++ks;          // keyswitch not transposed
        else if (n == 52) ++notes; // note +12, on and off
    }
    CHECK(ks == 2);
    CHECK(notes == 2);
    CHECK(static_cast<int>(t[0]["note"]) == 5); // the keyswitch still comes first
    auto bad = r.send(R"({"id":3,"cmd":"performer.events.schedule","name":"tp","events":[{"at":"now","type":"noteOn","note":120,"velocity":90}]})");
    CHECK(!isOk(bad)); // 132 is outside 0..127
}
