#include "Rig.h"

using namespace dtest;
using delta::protocol::Request;

TEST_CASE("parseRequest accepts a valid request and keeps the id", "[protocol]")
{
    Request r;
    REQUIRE_FALSE(delta::protocol::parseRequest(R"({"id":"abc","cmd":"engine.status"})", r));
    CHECK(r.cmd == "engine.status");
    CHECK(r.id.toString() == "abc");

    Request r2;
    REQUIRE_FALSE(delta::protocol::parseRequest(R"({"id":42,"cmd":"x","extra":[1,2]})", r2));
    CHECK(static_cast<int>(r2.id) == 42);
}

TEST_CASE("parseRequest rejects malformed input", "[protocol]")
{
    Request r;
    auto e = delta::protocol::parseRequest("not json", r);
    REQUIRE(e);
    CHECK(e->code == "parse_error");

    e = delta::protocol::parseRequest("[1,2,3]", r);
    REQUIRE(e);
    CHECK(e->code == "parse_error");

    e = delta::protocol::parseRequest(R"({"id":1})", r);
    REQUIRE(e);
    CHECK(e->code == "invalid_request");

    e = delta::protocol::parseRequest(R"({"id":1,"cmd":5})", r);
    REQUIRE(e);
    CHECK(e->code == "invalid_request");
}

TEST_CASE("token grammar", "[protocol]")
{
    using delta::protocol::isValidToken;
    CHECK(isValidToken("V_Vc1"));
    CHECK(isValidToken("SM_Vc_Solo"));
    CHECK(isValidToken(juce::String::repeatedString("a", 64)));
    CHECK_FALSE(isValidToken(juce::String::repeatedString("a", 65)));
    CHECK_FALSE(isValidToken(""));
    CHECK_FALSE(isValidToken("has space"));
    CHECK_FALSE(isValidToken("../etc"));
    CHECK_FALSE(isValidToken("dot.token"));
    CHECK_FALSE(isValidToken(juce::String::fromUTF8("za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87")));
}

TEST_CASE("replies echo the id and use the ok / error envelope", "[protocol]")
{
    Rig rig;
    auto ok = rig.send(R"({"id":"req-7","cmd":"engine.status"})");
    CHECK(isOk(ok));
    CHECK(ok["id"].toString() == "req-7");

    auto bad = rig.send(R"({"id":{"nested":true},"cmd":"nope"})");
    CHECK_FALSE(isOk(bad));
    CHECK(errCode(bad) == "unknown_command");
    CHECK(bad["id"]["nested"] == juce::var(true));
    CHECK(bad["error"]["message"].toString().isNotEmpty());

    auto garbage = rig.send("{{{");
    CHECK_FALSE(isOk(garbage));
    CHECK(errCode(garbage) == "parse_error");
    CHECK(garbage["id"].isVoid());
}

TEST_CASE("replies are a single line", "[protocol]")
{
    Rig rig;
    const auto line = rig.dispatcher.handleLine(R"({"id":"a\nb","cmd":"engine.status"})").replyLine;
    CHECK_FALSE(line.containsChar('\n'));
    CHECK_FALSE(line.containsChar('\r'));
}

TEST_CASE("validation: tokens and missing fields", "[protocol]")
{
    Rig rig;
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.unload","token":"bad token"})")) == "invalid_token");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.unload"})")) == "missing_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.unload","token":5})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.unload","token":"Nope"})")) == "not_loaded");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.load","token":"A"})")) == "missing_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.load","token":"A","plugin":{"format":"internal"}})"))
          == "missing_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.load","token":"../x","plugin":{"format":"internal","fileOrIdentifier":"delta.test.sine"}})"))
          == "invalid_token");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.load","token":"A","plugin":{"format":"internal","fileOrIdentifier":"nope"}})"))
          == "load_failed");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.load","token":"A","plugin":{"format":"VST3","fileOrIdentifier":"/does/not/exist.vst3"}})"))
          == "load_failed");
}

TEST_CASE("load / list / unload lifecycle", "[protocol]")
{
    Rig rig;
    auto r = rig.load("V_Vc1");
    REQUIRE(isOk(r));
    CHECK(static_cast<double>(r["loadMs"]) >= 0.0);
    CHECK(r["plugin"]["name"].toString() == "Delta Test Sine");

    CHECK(errCode(rig.load("V_Vc1")) == "already_loaded");

    auto list = rig.send(R"({"id":2,"cmd":"instrument.list"})");
    REQUIRE(isOk(list));
    REQUIRE(list["instruments"].size() == 1);
    CHECK(list["instruments"][0]["token"].toString() == "V_Vc1");

    auto status = rig.send(R"({"id":3,"cmd":"engine.status"})");
    CHECK(status["tokens"].size() == 1);

    CHECK(isOk(rig.send(R"({"id":4,"cmd":"instrument.unload","token":"V_Vc1"})")));
    CHECK(rig.send(R"({"id":5,"cmd":"instrument.list"})")["instruments"].size() == 0);
    CHECK(isOk(rig.load("V_Vc1"))); // token can be reused
}

TEST_CASE("engine.status fields", "[protocol]")
{
    Rig rig(44100.0, 256);
    auto s = rig.send(R"({"id":1,"cmd":"engine.status"})");
    REQUIRE(isOk(s));
    CHECK(static_cast<double>(s["sampleRate"]) == 44100.0);
    CHECK(static_cast<int>(s["blockSize"]) == 256);
    CHECK(s.hasProperty("deviceName"));
    CHECK(s.hasProperty("cpuLoad"));
    REQUIRE(s["anchor"].isObject());
    CHECK(s["anchor"].hasProperty("host_ns"));
    CHECK(static_cast<int>(s["anchor"]["position"]) == 0);
    CHECK(static_cast<double>(s["anchor"]["sample_rate"]) == 44100.0);
    CHECK(static_cast<double>(s["anchor"]["speed"]) == 0.0); // no device / clock running
    CHECK(s["tokens"].isArray());
}

// None of these tests may touch system plugin folders or system AudioUnits (that took minutes on a Mac):
// every scan below passes `paths` that point into a temp dir, or has no real format at all.
TEST_CASE("plugins.scan always lists the internal test instrument", "[protocol]")
{
    Rig rig;
    auto r = rig.send(R"({"id":1,"cmd":"plugins.scan","wait":true,"paths":["/nonexistent/dir"]})");
    REQUIRE(isOk(r));
    REQUIRE(r["plugins"].size() == 1); // default format VST3, nothing at that path
    CHECK(r["plugins"][0]["fileOrIdentifier"].toString() == "delta.test.sine");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"plugins.scan","paths":"x"})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"plugins.scan","formats":"VST3"})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"plugins.scan","formats":["VST2"],"paths":[]})")) == "invalid_field");
}

TEST_CASE("plugins.scan scans only the given paths, and AudioUnit only when asked for", "[protocol]")
{
    Rig rig;
    const auto dir = rig.tmp.dir.getChildFile("plugins");
    dir.createDirectory();
    dir.getChildFile("Fake.vst3").createDirectory(); // not a loadable plugin: must simply yield nothing

    auto scan = [&](const juce::String& formats) {
        return rig.send(R"({"id":1,"cmd":"plugins.scan","wait":true,)" + formats + R"("paths":[")"
                        + dir.getFullPathName().replace("\\", "/") + R"("]})");
    };
    CHECK(scan("").hasProperty("plugins"));
    auto both = scan(R"("formats":["VST3","AU"],)"); // AU + paths: only bundles in the folder, never the system
    REQUIRE(isOk(both));
    CHECK(both["plugins"].size() == 1);
    auto empty = rig.send(R"({"id":1,"cmd":"plugins.scan","wait":true,"formats":[],"paths":[]})");
    REQUIRE(isOk(empty));
    CHECK(empty["plugins"].size() == 1);
}

TEST_CASE("plugins.describe describes exactly one file", "[protocol]")
{
    Rig rig;
    auto ok = rig.send(R"({"id":1,"cmd":"plugins.describe","format":"internal","fileOrIdentifier":"delta.test.sine"})");
    REQUIRE(isOk(ok));
    REQUIRE(ok["plugins"].size() == 1);
    CHECK(ok["plugins"][0]["name"].toString() == "Delta Test Sine");

    CHECK(errCode(rig.send(R"({"id":1,"cmd":"plugins.describe","format":"VST3","fileOrIdentifier":"/nonexistent/X.vst3"})")) == "load_failed");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"plugins.describe","format":"internal","fileOrIdentifier":"nope"})")) == "load_failed");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"plugins.describe","fileOrIdentifier":"x"})")) == "missing_field");
}

TEST_CASE("instrument.load works from a file path without a prior scan", "[protocol]")
{
    Rig rig;
    // No scan happened; a missing bundle fails in the loader (not with "unknown plugin"), a present one would load.
    auto r = rig.send(R"({"id":1,"cmd":"instrument.load","token":"A","plugin":{"format":"VST3","fileOrIdentifier":"/nonexistent/X.vst3"}})");
    CHECK(errCode(r) == "load_failed");
    CHECK(r["error"]["message"].toString().contains("/nonexistent/X.vst3"));
}

TEST_CASE("instrument.show without a window host reports no_gui", "[protocol]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.show","token":"A","onTop":true})")) == "no_gui");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.show","token":"A","x":10})")) == "invalid_field");
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"instrument.show","token":"A","onTop":"yes"})")) == "invalid_field");
}

TEST_CASE("events.schedule validation", "[protocol]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    auto sched = [&](const juce::String& events) {
        return rig.send(R"({"id":1,"cmd":"events.schedule","token":"A","events":)" + events + "}");
    };

    CHECK(errCode(rig.send(R"({"id":1,"cmd":"events.schedule","token":"A"})")) == "missing_field");
    CHECK(errCode(sched("5")) == "invalid_field");
    CHECK(errCode(sched(R"([{"at":0,"type":"noteOn","channel":0,"note":60}])")) == "invalid_field");
    CHECK(errCode(sched(R"([{"at":0,"type":"noteOn","channel":17,"note":60}])")) == "invalid_field");
    CHECK(errCode(sched(R"([{"at":0,"type":"noteOn","channel":1}])")) == "missing_field");
    CHECK(errCode(sched(R"([{"at":0,"type":"noteOn","channel":1,"note":128}])")) == "invalid_field");
    CHECK(errCode(sched(R"([{"at":0,"type":"noteOn","channel":1,"note":60,"velocity":200}])")) == "invalid_field");
    CHECK(errCode(sched(R"([{"at":-5,"type":"noteOn","channel":1,"note":60}])")) == "invalid_field");
    CHECK(errCode(sched(R"([{"at":1.5,"type":"noteOn","channel":1,"note":60}])")) == "invalid_field");
    CHECK(errCode(sched(R"([{"at":"later","type":"noteOn","channel":1,"note":60}])")) == "invalid_field");
    CHECK(errCode(sched(R"([{"type":"noteOn","channel":1,"note":60}])")) == "missing_field");
    CHECK(errCode(sched(R"([{"at":0,"type":"sysex","channel":1}])")) == "invalid_field");
    CHECK(errCode(sched(R"([{"at":0,"type":"cc","channel":1,"controller":1}])")) == "missing_field");
    CHECK(errCode(sched(R"([{"at":0,"type":"pitchBend","channel":1,"value":16384}])")) == "invalid_field");

    // a single bad event rejects the whole call (nothing is queued)
    auto mixed = sched(R"([{"at":0,"type":"noteOn","channel":1,"note":60},{"at":0,"type":"bogus","channel":1}])");
    CHECK(errCode(mixed) == "invalid_field");
    CHECK(mixed["error"]["message"].toString().contains("events[1]"));
    std::vector<float> L, R;
    rig.render(256, L, R);
    CHECK(firstNonZero(L) == -1);

    auto ok = sched(R"([{"at":"now","type":"noteOn","channel":1,"note":60},{"at":10,"type":"cc","channel":2,"controller":7,"value":100},{"at":20,"type":"pitchBend","channel":1,"value":8192}])");
    REQUIRE(isOk(ok));
    CHECK(static_cast<int>(ok["accepted"]) == 3);
    CHECK(sched("[]")["accepted"] == juce::var(0));
    CHECK(errCode(rig.send(R"({"id":1,"cmd":"events.schedule","token":"Missing","events":[]})")) == "not_loaded");
}
