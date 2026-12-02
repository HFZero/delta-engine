// Templates (save / list / load / status / events), window events, --template startup path.
#include "Rig.h"
#include "core/ProcessMemory.h"
#include <chrono>
#include <thread>

using namespace dtest;

namespace
{
struct LineSink final : delta::EventSink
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
    std::vector<juce::var> take()
    {
        std::lock_guard<std::mutex> l(m);
        return std::exchange(events, {});
    }
};

juce::var waitDone(Rig& r, const juce::String& jobId)
{
    for (int i = 0; i < 500; ++i)
    {
        auto s = r.send(R"({"id":1,"cmd":"template.status","jobId":")" + jobId + R"("})");
        REQUIRE(isOk(s));
        if (s["state"].toString() == "done")
            return s;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    FAIL("template job did not finish");
    return {};
}

juce::String startJob(Rig& r, const juce::String& name)
{
    auto reply = r.send(R"({"id":1,"cmd":"template.load","name":")" + name + R"("})");
    REQUIRE(isOk(reply));
    return reply["jobId"].toString();
}

void writeTemplate(Rig& r, const juce::String& name, const juce::String& instrumentsJson)
{
    auto dir = r.tmp.dir.getChildFile("state").getChildFile("templates");
    dir.createDirectory();
    REQUIRE(dir.getChildFile(name + ".template.json")
                .replaceWithText(R"({"format":"delta-engine-template","version":1,"name":")" + name
                                 + R"(","instruments":)" + instrumentsJson + "}"));
}

const char* internalPlugin = R"({"format":"internal","fileOrIdentifier":"delta.test.sine"})";
juce::String entry(const char* token, const juce::String& extra = {}, const char* plugin = internalPlugin)
{
    return R"({"token":")" + juce::String(token) + R"(","plugin":)" + plugin + extra + "}";
}
} // namespace

TEST_CASE("template: save, list, overwrite protection and backup", "[template]")
{
    Rig r;
    REQUIRE(isOk(r.load("A")));
    REQUIRE(isOk(r.load("B")));
    CHECK(errCode(r.send(R"({"id":1,"cmd":"template.save","name":"bad name"})")) == "invalid_field");
    CHECK(errCode(r.send(R"({"id":1,"cmd":"template.save","name":"t","tokens":["Nope"]})")) == "not_loaded");

    auto saved = r.send(R"({"id":1,"cmd":"template.save","name":"t1"})");
    REQUIRE(isOk(saved));
    CHECK(static_cast<int>(saved["instruments"]) == 2);
    CHECK(saved["previousBackup"].isVoid());

    // only one token, from the loaded instrument's plugin; a saved state file is referenced
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"instrument.state.save","token":"B"})")));
    CHECK(errCode(r.send(R"({"id":1,"cmd":"template.save","name":"t1"})")) == "template_exists");
    auto again = r.send(R"({"id":1,"cmd":"template.save","name":"t1","tokens":["B"],"overwrite":true})");
    REQUIRE(isOk(again));
    REQUIRE(again["previousBackup"].isString());
    CHECK(juce::File(again["previousBackup"].toString()).existsAsFile());

    auto doc = juce::JSON::parse(juce::File(again["path"].toString()));
    CHECK(doc["format"].toString() == "delta-engine-template");
    CHECK(static_cast<int>(doc["version"]) == 1);
    REQUIRE(doc["instruments"].size() == 1);
    CHECK(doc["instruments"][0]["token"].toString() == "B");
    CHECK(doc["instruments"][0]["state"].toString() == "B");
    CHECK(doc["instruments"][0]["plugin"]["format"].toString() == "internal");

    auto list = r.send(R"({"id":1,"cmd":"template.list"})");
    REQUIRE(isOk(list));
    REQUIRE(list["templates"].size() == 1); // the backup is not a template
    CHECK(list["templates"][0]["name"].toString() == "t1");
    CHECK(static_cast<int>(list["templates"][0]["instruments"]) == 1);
}

TEST_CASE("template: load runs in the background, restores state, reports timing and memory", "[template]")
{
    Rig r;
    REQUIRE(isOk(r.load("A")));
    REQUIRE(isOk(r.load("B")));
    r.controller.withProcessor("B", [](juce::AudioProcessor& p) {
        const std::uint8_t st[8] = { 'D', 'T', 'S', '1', 0, 0, 0, 0x3f }; // gain 0.5f
        p.setStateInformation(st, 8);
    });
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"instrument.state.save","token":"B"})")));
    juce::MemoryBlock saved;
    r.controller.withProcessor("B", [&](juce::AudioProcessor& p) { p.getStateInformation(saved); });

    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"template.save","name":"two"})")));
    r.controller.unloadAll();
    REQUIRE(r.send(R"({"id":1,"cmd":"instrument.list"})")["instruments"].size() == 0);

    auto id = startJob(r, "two");
    auto s = waitDone(r, id);
    CHECK(static_cast<int>(s["done"]) == 2);
    CHECK(static_cast<int>(s["total"]) == 2);
    CHECK(s["failed"].size() == 0);
    CHECK(s["current"].isVoid());
    CHECK(static_cast<double>(s["elapsedMs"]) >= 0.0);
    REQUIRE(s["instruments"].size() == 2);
    const juce::var per = s["instruments"];
    for (auto& it : *per.getArray())
    {
        CHECK(it["status"].toString() == "loaded");
        CHECK(it.hasProperty("loadMs"));
        if (delta::processRssBytes() > 0)
            CHECK(static_cast<juce::int64>(it["rssBytes"]) > 0);
    }
    CHECK(s["instruments"][0]["state"].toString() == "none"); // A never had a state file
    CHECK(s["instruments"][1]["state"].toString() == "applied");
    CHECK(r.send(R"({"id":1,"cmd":"instrument.list"})")["instruments"].size() == 2);

    juce::MemoryBlock now;
    r.controller.withProcessor("B", [&](juce::AudioProcessor& p) { p.getStateInformation(now); });
    CHECK(now == saved);

    CHECK(errCode(r.send(R"({"id":1,"cmd":"template.status","jobId":"nope"})")) == "invalid_field");
    CHECK(errCode(r.send(R"({"id":1,"cmd":"template.load","name":"missing"})")) == "template_error");
    CHECK(errCode(r.send(R"({"id":1,"cmd":"template.load","name":"../x"})")) == "invalid_field");
}

TEST_CASE("template: already loaded identical tokens are skipped", "[template]")
{
    Rig r;
    REQUIRE(isOk(r.load("A")));
    const auto before = r.send(R"({"id":1,"cmd":"instrument.list"})")["instruments"][0]["loadedAt"].toString();
    writeTemplate(r, "skip", "[" + entry("A") + "," + entry("B") + "]");
    auto s = waitDone(r, startJob(r, "skip"));
    CHECK(s["instruments"][0]["status"].toString() == "skipped");
    CHECK(s["instruments"][1]["status"].toString() == "loaded");
    CHECK(s["failed"].size() == 0);
    CHECK(static_cast<int>(s["done"]) == 2);
    auto list = r.send(R"({"id":1,"cmd":"instrument.list"})")["instruments"];
    REQUIRE(list.size() == 2);
    CHECK(list[0]["loadedAt"].toString() == before); // A was not reloaded
}

TEST_CASE("template: a failed entry is reported and the others continue", "[template]")
{
    Rig r;
    REQUIRE(isOk(r.load("C")));
    writeTemplate(r, "mixed", "[" + entry("A") + ","
                                  + entry("Bad", {}, R"({"format":"internal","fileOrIdentifier":"no.such.plugin"})") + ","
                                  + entry("C", {}, R"({"format":"VST3","fileOrIdentifier":"/other.vst3"})") + ","
                                  + entry("D") + "]");
    auto s = waitDone(r, startJob(r, "mixed"));
    CHECK(static_cast<int>(s["done"]) == 4);
    REQUIRE(s["failed"].size() == 2);
    CHECK(s["failed"][0]["token"].toString() == "Bad");
    CHECK(s["failed"][0]["reason"].toString().contains("no.such.plugin"));
    CHECK(s["failed"][1]["token"].toString() == "C");
    CHECK(s["failed"][1]["reason"].toString().contains("different plugin"));
    CHECK(s["instruments"][0]["status"].toString() == "loaded");
    CHECK(s["instruments"][3]["status"].toString() == "loaded");
    CHECK(r.send(R"({"id":1,"cmd":"instrument.list"})")["instruments"].size() == 3); // A, C, D
}

TEST_CASE("template: invalid files are rejected with template_error", "[template]")
{
    Rig r;
    auto dir = r.tmp.dir.getChildFile("state").getChildFile("templates");
    dir.createDirectory();
    dir.getChildFile("junk.template.json").replaceWithText("{nope");
    dir.getChildFile("v2.template.json").replaceWithText(R"({"format":"delta-engine-template","version":2,"instruments":[]})");
    writeTemplate(r, "badtoken", "[" + entry("bad token") + "]");
    CHECK(errCode(r.send(R"({"id":1,"cmd":"template.load","name":"junk"})")) == "template_error");
    CHECK(errCode(r.send(R"({"id":1,"cmd":"template.load","name":"v2"})")) == "template_error");
    CHECK(errCode(r.send(R"({"id":1,"cmd":"template.load","name":"badtoken"})")) == "template_error");
}

TEST_CASE("template: progress events on the template topic", "[template][events]")
{
    Rig r;
    auto sink = std::make_shared<LineSink>();
    r.hub.subscribe(sink, delta::topic::templates);
    writeTemplate(r, "ev", "[" + entry("A") + "," + entry("B") + "]");
    waitDone(r, startJob(r, "ev"));

    const auto ev = sink->take();
    REQUIRE(ev.size() == 3); // start, after A, after B
    for (auto& e : ev)
    {
        CHECK(e["event"].toString() == "template");
        CHECK(static_cast<int>(e["total"]) == 2);
    }
    CHECK(ev[0]["state"].toString() == "running");
    CHECK(static_cast<int>(ev[0]["done"]) == 0);
    CHECK(ev[0]["current"].toString() == "A");
    CHECK(static_cast<int>(ev[1]["done"]) == 1);
    CHECK(ev[1]["state"].toString() == "running");
    CHECK(ev[1]["current"].toString() == "B");
    CHECK(ev[2]["state"].toString() == "done");
    CHECK(static_cast<int>(ev[2]["done"]) == 2);
    CHECK(ev[2]["current"].isVoid());
    CHECK(ev[2]["failed"].size() == 0);
    CHECK(ev[0]["jobId"].toString() == ev[2]["jobId"].toString());
}

TEST_CASE("template: startup path (--template)", "[template]")
{
    Rig r;
    writeTemplate(r, "boot", "[" + entry("A") + "]");
    juce::String jobId;
    CHECK(r.templates.startAtLaunch("boot", &jobId).isEmpty());
    auto s = waitDone(r, jobId);
    CHECK(static_cast<int>(s["done"]) == 1);
    CHECK(r.send(R"({"id":1,"cmd":"instrument.list"})")["instruments"].size() == 1);
    CHECK(r.templates.startAtLaunch("missing").isNotEmpty());
}

TEST_CASE("windows: events on show, move, hide and user close, with frame and screen", "[windows][events]")
{
    FakeWindows host;
    Rig r(48000.0, 128, &host);
    auto sink = std::make_shared<LineSink>();
    r.hub.subscribe(sink, delta::topic::windows);
    REQUIRE(isOk(r.load("K")));

    auto shown = r.send(R"({"id":1,"cmd":"instrument.show","token":"K","onTop":true,"x":100,"y":50})");
    REQUIRE(isOk(shown));
    CHECK(static_cast<int>(shown["x"]) == 100);
    CHECK(static_cast<int>(shown["width"]) == 1010);
    CHECK(static_cast<int>(shown["height"]) == 700);
    CHECK(static_cast<int>(shown["screen"]["width"]) == 1920);
    CHECK(static_cast<int>(shown["screen"]["height"]) == 1055);
    CHECK(static_cast<int>(shown["screen"]["x"]) == 0);

    host.simulateUserMove("K", 300, 200);
    host.simulateUserClose("K");

    const auto ev = sink->take();
    REQUIRE(ev.size() == 3);
    CHECK(ev[0]["event"].toString() == "window");
    CHECK(ev[0]["token"].toString() == "K");
    CHECK(static_cast<bool>(ev[0]["visible"]));
    CHECK(static_cast<bool>(ev[0]["onTop"]));
    CHECK(static_cast<int>(ev[0]["x"]) == 100);
    CHECK(static_cast<int>(ev[0]["y"]) == 50);
    CHECK(static_cast<int>(ev[0]["width"]) == 1010);
    CHECK(static_cast<int>(ev[0]["height"]) == 700);
    CHECK(static_cast<int>(ev[0]["screen"]["width"]) == 1920);
    CHECK(static_cast<bool>(ev[1]["visible"]));
    CHECK(static_cast<int>(ev[1]["x"]) == 300);
    CHECK(static_cast<int>(ev[1]["y"]) == 200);
    CHECK_FALSE(static_cast<bool>(ev[2]["visible"]));
    CHECK(static_cast<int>(ev[2]["x"]) == 300);

    // hide via the command reports too
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"instrument.show","token":"K"})")));
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"instrument.hide","token":"K"})")));
    const auto ev2 = sink->take();
    REQUIRE(ev2.size() == 2);
    CHECK_FALSE(static_cast<bool>(ev2[1]["visible"]));
}
