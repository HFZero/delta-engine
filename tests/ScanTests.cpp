// Out-of-process scanning: real child processes (the real scanner and fake scanner scripts), no system plugins.
#include "Rig.h"
#include <chrono>
#include <fstream>
#include <sys/stat.h>
#include <thread>

using namespace dtest;

namespace
{
juce::File writeScript(const juce::File& dir, const juce::String& body)
{
    auto f = dir.getChildFile("fake-scan.sh");
    f.replaceWithText("#!/bin/sh\n" + body + "\n", false, false, "\n"); // JUCE defaults to CRLF
    ::chmod(f.getFullPathName().toRawUTF8(), 0755);
    return f;
}

int invocations(const juce::File& log)
{
    return log.existsAsFile() ? log.loadFileAsString().trim().isEmpty() ? 0 : juce::StringArray::fromLines(log.loadFileAsString().trim()).size() : 0;
}

juce::File touch(const juce::File& dir, const juce::String& name)
{
    auto f = dir.getChildFile(name);
    f.replaceWithText("x");
    return f;
}

juce::String scanCmd(const juce::File& dir, const juce::String& extra)
{
    return R"({"id":1,"cmd":"plugins.scan","paths":[")" + dir.getFullPathName() + R"("],)" + extra + "}";
}

// A fake scanner keyed on the file name ($4 is the --file argument). `exec` so that the kill reaches sleep.
juce::String fakeBody(const juce::File& log)
{
    return "echo \"$4\" >> '" + log.getFullPathName() + "'\n"
           R"(case "$4" in
  *Slow*) exec sleep 30;;
  *Crash*) exit 139;;
  *Good*) echo "plugin noise on stdout"
          echo '{"ok":true,"plugins":[{"format":"VST3","fileOrIdentifier":"'"$4"'","name":"Good","manufacturer":"Acme","uid":"u1","xml":"<PLUGIN name=\"Good\"/>"}]}';;
  *) echo '{"ok":false,"error":"nothing here"}';;
esac)";
}
} // namespace

TEST_CASE("scanner: a non-plugin file yields error JSON and exits", "[scan]")
{
    Rig rig;
    const auto f = touch(rig.tmp.dir, "notes.vst3");
    juce::ChildProcess p;
    REQUIRE(p.start(juce::StringArray { DELTA_TEST_SCANNER, "--format", "VST3", "--file", f.getFullPathName() },
                    juce::ChildProcess::wantStdOut));
    const auto out = p.readAllProcessOutput();
    CHECK(p.waitForProcessToFinish(5000));
    const auto json = juce::JSON::parse(out.trim());
    REQUIRE(json.isObject());
    CHECK_FALSE(static_cast<bool>(json["ok"]));
    CHECK(json["error"].toString().isNotEmpty());

    juce::ChildProcess bad;
    REQUIRE(bad.start(juce::StringArray { DELTA_TEST_SCANNER, "--format", "VST9", "--file", "x" }, juce::ChildProcess::wantStdOut));
    CHECK_FALSE(static_cast<bool>(juce::JSON::parse(bad.readAllProcessOutput().trim())["ok"]));
}

TEST_CASE("scan: real scanner on a non-plugin file reports an error, not a hang", "[scan]")
{
    Rig rig;
    const auto dir = rig.tmp.dir.getChildFile("p");
    dir.createDirectory();
    touch(dir, "NotAPlugin.vst3");
    auto r = rig.send(scanCmd(dir, R"("wait":true)"));
    REQUIRE(isOk(r));
    CHECK(r["state"].toString() == "done");
    CHECK(r["blocked"].size() == 0);
    CHECK(r["errors"].size() == 1);
    CHECK(r["plugins"].size() == 1); // internal instrument only
}

TEST_CASE("scan: timeout and crash are blocked, cached and skipped; good plugin is found and cached", "[scan]")
{
    Rig rig;
    const auto dir = rig.tmp.dir.getChildFile("p");
    dir.createDirectory();
    const auto log = rig.tmp.dir.getChildFile("calls.log");
    touch(dir, "Slow.vst3");
    touch(dir, "Crash.vst3");
    touch(dir, "Good.vst3");
    rig.scanService.setScanner(writeScript(rig.tmp.dir, fakeBody(log)));

    const auto t0 = juce::Time::getMillisecondCounter();
    auto r = rig.send(scanCmd(dir, R"("wait":true,"timeoutMs":600)"));
    const auto elapsed = juce::Time::getMillisecondCounter() - t0;
    REQUIRE(isOk(r));
    CHECK(elapsed < 10000);
    CHECK(r["state"].toString() == "done");
    CHECK(static_cast<int>(r["progress"]["done"]) == 3);
    CHECK(static_cast<int>(r["progress"]["total"]) == 3);
    REQUIRE(r["blocked"].size() == 2);
    juce::StringArray reasons;
    for (int i = 0; i < 2; ++i)
        reasons.add(r["blocked"][i]["file"].toString().fromLastOccurrenceOf("/", false, false) + ":" + r["blocked"][i]["reason"].toString());
    CHECK(reasons.contains("Slow.vst3:timeout"));
    CHECK(reasons.contains("Crash.vst3:crash"));
    CHECK(static_cast<int>(r["blocked"][0]["exitCode"]) >= 0);
    REQUIRE(r["plugins"].size() == 2); // internal + Good
    CHECK(r["plugins"][1]["name"].toString() == "Good");
    CHECK(r["plugins"][1]["manufacturer"].toString() == "Acme");
    CHECK_FALSE(r["plugins"][1].hasProperty("xml"));
    CHECK(invocations(log) == 3);
    CHECK(rig.tmp.dir.getChildFile("state/plugin-cache.json").existsAsFile());

    // second scan: everything is answered from the cache, no scanner process at all
    auto again = rig.send(scanCmd(dir, R"("wait":true,"timeoutMs":600)"));
    REQUIRE(isOk(again));
    CHECK(invocations(log) == 3);
    CHECK(again["blocked"].size() == 2);
    CHECK(static_cast<bool>(again["blocked"][0]["cached"]));
    CHECK(again["plugins"].size() == 2);

    // overrun counter is reported in scan status and engine.status
    CHECK(again.hasProperty("callbackOverruns"));
    CHECK(rig.send(R"({"id":2,"cmd":"engine.status"})")["counters"].hasProperty("callbackOverruns"));

    // deleting the cache file while running forces a rescan (Good + Slow + Crash run again)
    rig.tmp.dir.getChildFile("state/plugin-cache.json").deleteFile();
    auto afterDelete = rig.send(scanCmd(dir, R"("wait":true,"timeoutMs":600,"pauseMs":0,"scanPriority":"normal")"));
    REQUIRE(isOk(afterDelete));
    CHECK(invocations(log) == 6);
    CHECK(rig.tmp.dir.getChildFile("state/plugin-cache.json").existsAsFile());

    // a fresh service on the same cache file still skips them (the cache is on disk)
    {
        delta::PluginScanService other(rig.tmp.dir.getChildFile("state/plugin-cache.json"), rig.scanService.scanner());
        const auto res = other.scanFile("VST3", dir.getChildFile("Slow.vst3").getFullPathName(), 600, false);
        CHECK(res.status == delta::FileScanResult::Status::blocked);
        CHECK(res.fromCache);
        CHECK(invocations(log) == 6);
    }

    // rescanBlocked retries only the blocked files
    auto retry = rig.send(scanCmd(dir, R"("wait":true,"timeoutMs":600,"rescanBlocked":true)"));
    REQUIRE(isOk(retry));
    CHECK(invocations(log) == 8);
    CHECK(retry["blocked"].size() == 2);
}

TEST_CASE("scan: engine.status and other commands are answered while a scan is running", "[scan]")
{
    Rig rig;
    const auto dir = rig.tmp.dir.getChildFile("p");
    dir.createDirectory();
    touch(dir, "Slow.vst3");
    rig.scanService.setScanner(writeScript(rig.tmp.dir, fakeBody(rig.tmp.dir.getChildFile("calls.log"))));

    auto started = rig.send(scanCmd(dir, R"("timeoutMs":1500)"));
    REQUIRE(isOk(started));
    const auto id = started["scanId"].toString();
    REQUIRE(id.isNotEmpty());

    const auto t0 = juce::Time::getMillisecondCounter();
    CHECK(isOk(rig.send(R"({"id":2,"cmd":"engine.status"})")));
    CHECK(juce::Time::getMillisecondCounter() - t0 < 500);

    auto mid = rig.send(R"({"id":3,"cmd":"plugins.scan.status","scanId":")" + id + R"("})");
    REQUIRE(isOk(mid));
    CHECK(mid["state"].toString() == "running");

    for (int i = 0; i < 100 && mid["state"].toString() != "done"; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        mid = rig.send(R"({"id":3,"cmd":"plugins.scan.status","scanId":")" + id + R"("})");
    }
    CHECK(mid["state"].toString() == "done");
    CHECK(mid["blocked"].size() == 1);
    CHECK(mid["blocked"][0]["reason"].toString() == "timeout");
    CHECK(errCode(rig.send(R"({"id":4,"cmd":"plugins.scan.status","scanId":"nope"})")) == "invalid_field");
}

TEST_CASE("describe and instrument.load use the scanner and report blocked files", "[scan]")
{
    Rig rig;
    const auto log = rig.tmp.dir.getChildFile("calls.log");
    rig.scanService.setScanner(writeScript(rig.tmp.dir, fakeBody(log)));
    const auto good = touch(rig.tmp.dir, "Good.vst3");
    const auto crash = touch(rig.tmp.dir, "Crash.vst3");

    auto d = rig.send(R"({"id":1,"cmd":"plugins.describe","format":"VST3","fileOrIdentifier":")" + good.getFullPathName() + R"("})");
    REQUIRE(isOk(d));
    CHECK(d["plugins"][0]["name"].toString() == "Good");
    CHECK(invocations(log) == 1);
    CHECK(isOk(rig.send(R"({"id":1,"cmd":"plugins.describe","format":"VST3","fileOrIdentifier":")" + good.getFullPathName() + R"("})")));
    CHECK(invocations(log) == 1); // cached

    auto c = rig.send(R"({"id":2,"cmd":"plugins.describe","format":"VST3","fileOrIdentifier":")" + crash.getFullPathName() + R"("})");
    CHECK(errCode(c) == "load_failed");
    CHECK(c["error"]["message"].toString().contains("blocked"));

    // no scanner at all: a clear error, never a hang
    rig.scanService.setScanner(rig.tmp.dir.getChildFile("missing"));
    auto m = rig.send(R"({"id":3,"cmd":"plugins.describe","format":"VST3","fileOrIdentifier":")" + touch(rig.tmp.dir, "Other.vst3").getFullPathName() + R"("})");
    CHECK(errCode(m) == "load_failed");
    CHECK(m["error"]["message"].toString().contains("scanner"));
}
