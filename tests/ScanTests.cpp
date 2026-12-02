// Out-of-process scanning: real child processes (the real scanner and fake scanner scripts), no system plugins.
#include "Rig.h"
#include "core/SpawnedProcess.h"
#include "core/TestSineProcessor.h"
#include <csignal>
#include <regex>
#include <sstream>
#include <chrono>
#include <fstream>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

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

int lineCount(const juce::File& f)
{
    const auto text = f.existsAsFile() ? f.loadFileAsString().trim() : juce::String();
    return text.isEmpty() ? 0 : juce::StringArray::fromLines(text).size();
}

int invocations(const juce::File& log) { return lineCount(log); }                              // files examined
int spawns(const juce::File& log) { return lineCount(log.getSiblingFile(log.getFileName() + ".spawns")); } // processes started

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

// A fake long-lived scanner (`--serve`): one JSON request per stdin line, one result line per request, keyed on
// the file name. `exec` so that the kill reaches sleep. Every process start is counted in <log>.spawns.
juce::String fakeBody(const juce::File& log)
{
    return "echo start >> '" + log.getFullPathName() + ".spawns'\n"
           "emit_good() { echo \"plugin noise\"; printf '%s\\n' '{\"ok\":true,\"plugins\":[{\"format\":\"VST3\",\"fileOrIdentifier\":\"'\"$1\"'\",\"name\":\"Good\",\"manufacturer\":\"Acme\",\"uid\":\"u1\",\"xml\":\"<PLUGIN name=\\\"Good\\\"/>\"}]}'; }\n"
           "while IFS= read -r line; do\n"
           "  f=$(printf '%s' \"$line\" | sed 's/.*\"file\": *\"\\([^\"]*\\)\".*/\\1/')\n"
           "  echo \"$f\" >> '" + log.getFullPathName() + "'\n"
           R"(  case "$f" in
    *Slow*) exec sleep 30;;
    *Crash*) kill -SEGV $$;;
    *Exit3*) exit 3;;
    *Bye*) emit_good "$f"; exit 0;; # like an idle-timeout exit right after answering
    *Medium*) sleep 1; emit_good "$f";;
    *Good*) emit_good "$f";;
    *) echo '{"ok":false,"error":"nothing here"}';;
  esac
done)";
}
} // namespace

namespace
{
std::string readUntilEof(delta::SpawnedProcess& p, int timeoutMs)
{
    std::string out;
    const auto t0 = juce::Time::getMillisecondCounter();
    while (static_cast<int>(juce::Time::getMillisecondCounter() - t0) < timeoutMs)
        if (p.read(out, 100) == delta::SpawnedProcess::ReadResult::eof)
            break;
    return out;
}
} // namespace

TEST_CASE("scanner: one-shot mode: a non-plugin file yields error JSON and exits", "[scan]")
{
    Rig rig;
    const auto f = touch(rig.tmp.dir, "notes.vst3");
    std::string err;
    auto p = delta::SpawnedProcess::start({ DELTA_TEST_SCANNER, "--format", "VST3", "--file", f.getFullPathName().toStdString() }, err);
    REQUIRE(p != nullptr);
    const auto out = readUntilEof(*p, 10000);
    const auto st = p->wait(5000);
    REQUIRE(st.has_value());
    CHECK_FALSE(st->signaled);
    const auto json = juce::JSON::parse(juce::String(out).trim());
    REQUIRE(json.isObject());
    CHECK_FALSE(static_cast<bool>(json["ok"]));
    CHECK(json["error"].toString().isNotEmpty());

    auto bad = delta::SpawnedProcess::start({ DELTA_TEST_SCANNER, "--format", "VST9", "--file", "x" }, err);
    REQUIRE(bad != nullptr);
    CHECK_FALSE(static_cast<bool>(juce::JSON::parse(juce::String(readUntilEof(*bad, 10000)).trim())["ok"]));
}

TEST_CASE("scanner: --serve answers several requests in one process and exits at EOF and when idle", "[scan]")
{
    Rig rig;
    const auto f = touch(rig.tmp.dir, "notes.vst3");
    const auto req = "{\"format\":\"VST3\",\"file\":\"" + f.getFullPathName().toStdString() + "\"}\n";
    std::string err;
    auto p = delta::SpawnedProcess::start({ DELTA_TEST_SCANNER, "--serve", "--priority", "normal" }, err);
    REQUIRE(p != nullptr);
    REQUIRE(p->write(req + req + "not json\n"));
    std::string out;
    for (int i = 0; i < 200 && std::count(out.begin(), out.end(), '\n') < 3; ++i)
        p->read(out, 50);
    const auto lines = juce::StringArray::fromLines(juce::String(out).trim());
    REQUIRE(lines.size() == 3);
    for (auto& l : lines)
        CHECK_FALSE(static_cast<bool>(juce::JSON::parse(l)["ok"]));
    CHECK(lines[2].contains("bad request"));
    CHECK(p->isRunning());
    p.reset(); // closing stdin / killing is fine; EOF exit is covered below

    auto idle = delta::SpawnedProcess::start({ DELTA_TEST_SCANNER, "--serve", "--idle-timeout-ms", "300" }, err);
    REQUIRE(idle != nullptr);
    const auto st = idle->wait(10000);
    REQUIRE(st.has_value());
    CHECK((!st->signaled && st->code == 0));
}

TEST_CASE("spawn: exit code and signal are reported apart; read times out; kill ends a child", "[scan]")
{
    std::string err;
    auto ex = delta::SpawnedProcess::start({ "/bin/sh", "-c", "exit 7" }, err);
    REQUIRE(ex != nullptr);
    auto st = ex->wait(5000);
    REQUIRE(st.has_value());
    CHECK((!st->signaled && st->code == 7));

    auto sg = delta::SpawnedProcess::start({ "/bin/sh", "-c", "kill -SEGV $$" }, err);
    REQUIRE(sg != nullptr);
    st = sg->wait(5000);
    REQUIRE(st.has_value());
    CHECK((st->signaled && st->signal == SIGSEGV));

    auto sl = delta::SpawnedProcess::start({ "/bin/sh", "-c", "exec sleep 30" }, err);
    REQUIRE(sl != nullptr);
    std::string out;
    CHECK(sl->read(out, 50) == delta::SpawnedProcess::ReadResult::timeout);
    sl->kill();
    st = sl->wait(5000);
    REQUIRE(st.has_value());
    CHECK((st->signaled && st->signal == SIGKILL));

    CHECK(delta::SpawnedProcess::start({ "/nonexistent/program" }, err) == nullptr);
    CHECK_FALSE(err.empty());
}

TEST_CASE("engine sources never call fork(); children start with posix_spawn", "[scan][policy]")
{
    const std::regex forbidden(R"((^|[^A-Za-z0-9_])(fork|vfork|popen|system|ChildProcess)\s*[(]|juce::ChildProcess)");
    int files = 0;
    for (const auto& f : juce::File(DELTA_SOURCE_DIR).getChildFile("src").findChildFiles(juce::File::findFiles, true, "*.cpp;*.h;*.mm"))
    {
        ++files;
        const auto lines = juce::StringArray::fromLines(f.loadFileAsString());
        for (const auto& line : lines)
        {
            if (line.trimStart().startsWith("//"))
                continue;
            INFO(f.getFullPathName() << ": " << line);
            CHECK_FALSE(std::regex_search(line.toStdString(), forbidden));
        }
    }
    CHECK(files > 10);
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
    for (int i = 0; i < 2; ++i)
        if (r["blocked"][i]["reason"].toString() == "crash")
            CHECK(static_cast<int>(r["blocked"][i]["signal"]) == SIGSEGV);
    CHECK(spawns(log) <= 3); // one scanner serves consecutive files; a restart only follows a kill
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

TEST_CASE("scan service: N files go through ONE scanner process", "[scan]")
{
    Rig rig;
    const auto dir = rig.tmp.dir.getChildFile("p");
    dir.createDirectory();
    const auto log = rig.tmp.dir.getChildFile("calls.log");
    for (int i = 0; i < 6; ++i)
        touch(dir, "Good" + juce::String(i) + ".vst3");
    rig.scanService.setScanner(writeScript(rig.tmp.dir, fakeBody(log)));
    CHECK_FALSE(rig.scanService.scannerAlive());

    auto r = rig.send(scanCmd(dir, R"("wait":true,"pauseMs":0)"));
    REQUIRE(isOk(r));
    CHECK(r["plugins"].size() == 7);
    CHECK(invocations(log) == 6);
    CHECK(spawns(log) == 1);
    CHECK(rig.scanService.scannerAlive());
}

TEST_CASE("scan service: a hanging file is blocked, the scanner restarted, the next files still scanned", "[scan]")
{
    Rig rig;
    const auto log = rig.tmp.dir.getChildFile("calls.log");
    rig.scanService.setScanner(writeScript(rig.tmp.dir, fakeBody(log)));
    auto scan = [&](const char* name, int timeoutMs) {
        return rig.scanService.scanFile("VST3", touch(rig.tmp.dir, name).getFullPathName(), timeoutMs, false);
    };

    CHECK(scan("Good1.vst3", 5000).status == delta::FileScanResult::Status::ok);
    CHECK(spawns(log) == 1);
    const auto slow = scan("Slow.vst3", 400);
    CHECK(slow.status == delta::FileScanResult::Status::blocked);
    CHECK(slow.reason == "timeout");
    CHECK_FALSE(rig.scanService.scannerAlive()); // killed
    CHECK(scan("Good2.vst3", 5000).status == delta::FileScanResult::Status::ok);
    CHECK(scan("Good3.vst3", 5000).status == delta::FileScanResult::Status::ok);
    CHECK(spawns(log) == 2); // exactly one restart
    CHECK(invocations(log) == 4);
}

TEST_CASE("scan service: a crash by signal reports the signal number; a plain exit is not a crash", "[scan]")
{
    Rig rig;
    const auto log = rig.tmp.dir.getChildFile("calls.log");
    rig.scanService.setScanner(writeScript(rig.tmp.dir, fakeBody(log)));
    auto scan = [&](const char* name) {
        return rig.scanService.scanFile("VST3", touch(rig.tmp.dir, name).getFullPathName(), 5000, false);
    };
    const auto crash = scan("Crash.vst3");
    CHECK(crash.status == delta::FileScanResult::Status::blocked);
    CHECK(crash.reason == "crash");
    CHECK(crash.signal == SIGSEGV);
    CHECK(crash.message.contains(juce::String(SIGSEGV)));

    const auto exit3 = scan("Exit3.vst3");
    CHECK(exit3.status == delta::FileScanResult::Status::blocked);
    CHECK(exit3.reason == "exit");
    CHECK(exit3.exitCode == 3);
    CHECK(exit3.signal == 0);

    CHECK(scan("Good.vst3").status == delta::FileScanResult::Status::ok);
    CHECK(spawns(log) == 3);

    // the signal survives the on-disk cache
    delta::PluginScanService other(rig.tmp.dir.getChildFile("state/plugin-cache.json"), rig.scanService.scanner());
    const auto cached = other.scanFile("VST3", rig.tmp.dir.getChildFile("Crash.vst3").getFullPathName(), 5000, false);
    CHECK(cached.fromCache);
    CHECK(cached.signal == SIGSEGV);
}

namespace
{
/** Linux /proc state of a process: its state letter ('Z' = zombie), or 0 if the process no longer exists. */
char procState(pid_t pid)
{
    std::ifstream in("/proc/" + std::to_string(pid) + "/stat");
    std::string line;
    if (!in || !std::getline(in, line))
        return 0;
    const auto close = line.rfind(')');
    return close == std::string::npos || close + 2 >= line.size() ? 0 : line[close + 2];
}

/** Scanner processes that are children of this test process (any state). */
std::vector<pid_t> scannerChildren()
{
    std::vector<pid_t> pids;
    for (auto& dir : juce::File("/proc").findChildFiles(juce::File::findDirectories, false))
    {
        const auto pid = static_cast<pid_t>(dir.getFileName().getIntValue());
        if (pid <= 0)
            continue;
        std::ifstream in("/proc/" + std::to_string(pid) + "/stat");
        std::string line;
        if (!in || !std::getline(in, line))
            continue;
        const auto open = line.find('('), close = line.rfind(')');
        if (open == std::string::npos || close == std::string::npos || close + 2 >= line.size())
            continue;
        const auto comm = line.substr(open + 1, close - open - 1);       // truncated to 15 chars by the kernel
        long ppid = 0;
        std::istringstream rest(line.substr(close + 2));
        std::string state;
        rest >> state >> ppid;
        if (ppid == getpid() && comm.rfind("delta-engine-sc", 0) == 0)
            pids.push_back(pid);
    }
    return pids;
}
} // namespace

TEST_CASE("scan service: an idle scanner that exited by itself is reaped, not left a zombie", "[scan]")
{
    Rig rig;
    rig.scanService.setScannerIdleTimeoutMs(300);
    const auto f = touch(rig.tmp.dir, "notes.vst3");
    rig.scanService.scanFile("VST3", f.getFullPathName(), 10000, true); // starts the real scanner, then leaves it idle

    const auto pids = scannerChildren();
    REQUIRE(pids.size() == 1);
    const pid_t pid = pids.front();

    // wait past the idle timeout until the scanner has exited (it stays a zombie until reaped)
    for (int i = 0; i < 200 && procState(pid) != 'Z' && procState(pid) != 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::this_thread::sleep_for(std::chrono::milliseconds(700)); // > idle timeout + reaper period

    rig.scanService.reapExitedScanner(); // the check: must not block, must reap the exited scanner
    CHECK(procState(pid) == 0);          // gone: reaped, not a zombie
    CHECK(scannerChildren().empty());
}

TEST_CASE("scan service: destroying the service kills and reaps a scanner that is still running", "[scan]")
{
    TempDir tmp;
    const auto f = touch(tmp.dir, "notes.vst3");
    pid_t pid = -1;
    {
        delta::PluginScanService svc(tmp.dir.getChildFile("cache.json"), juce::File(DELTA_TEST_SCANNER));
        svc.scanFile("VST3", f.getFullPathName(), 10000, true);
        const auto pids = scannerChildren();
        REQUIRE(pids.size() == 1);
        pid = pids.front();
        CHECK(procState(pid) != 0);
        CHECK(procState(pid) != 'Z');
    }
    CHECK(procState(pid) == 0); // killed and reaped by the destructor
}

TEST_CASE("describe reuses the scanner left running by an earlier call", "[scan]")
{
    Rig rig;
    const auto log = rig.tmp.dir.getChildFile("calls.log");
    rig.scanService.setScanner(writeScript(rig.tmp.dir, fakeBody(log)));
    auto describe = [&](const char* name) {
        return rig.send(R"({"id":1,"cmd":"plugins.describe","format":"VST3","fileOrIdentifier":")"
                        + touch(rig.tmp.dir, name).getFullPathName() + R"("})");
    };
    CHECK(isOk(describe("GoodA.vst3")));
    CHECK(rig.scanService.scannerAlive());
    CHECK(isOk(describe("GoodB.vst3")));
    CHECK(spawns(log) == 1);
    CHECK(invocations(log) == 2);

    // a scanner that exited by itself (idle timeout) is replaced without blocking the file
    CHECK(isOk(describe("GoodBye.vst3")));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK(isOk(describe("GoodC.vst3")));
    CHECK(spawns(log) == 2);
    CHECK(invocations(log) == 4);
}

TEST_CASE("scan: timeoutOverrides raise the limit for matching paths only, with no special-casing", "[scan]")
{
    CHECK(delta::resolveScanTimeout(60000, {}, "VST3", "/a/Vienna Instruments.vst3") == 60000);
    const std::vector<delta::TimeoutOverride> o { { "", "Vienna", 120000 }, { "AudioUnit", "", 9000 } };
    CHECK(delta::resolveScanTimeout(60000, o, "VST3", "/a/Vienna Instruments.vst3") == 120000);
    CHECK(delta::resolveScanTimeout(60000, o, "VST3", "/a/Other.vst3") == 60000);
    CHECK(delta::resolveScanTimeout(60000, o, "AudioUnit", "x") == 9000);

    Rig rig;
    const auto dir = rig.tmp.dir.getChildFile("p");
    dir.createDirectory();
    const auto log = rig.tmp.dir.getChildFile("calls.log");
    touch(dir, "Medium.vst3"); // answers after 1 s
    rig.scanService.setScanner(writeScript(rig.tmp.dir, fakeBody(log)));
    auto without = rig.send(scanCmd(dir, R"("wait":true,"timeoutMs":300)"));
    REQUIRE(isOk(without));
    CHECK(without["blocked"].size() == 1);

    rig.tmp.dir.getChildFile("state/plugin-cache.json").deleteFile();
    auto with = rig.send(scanCmd(dir, R"("wait":true,"timeoutMs":300,"timeoutOverrides":[{"pathContains":"Medium","timeoutMs":5000}])"));
    REQUIRE(isOk(with));
    CHECK(with["blocked"].size() == 0);
    CHECK(with["plugins"].size() == 2);

    CHECK(errCode(rig.send(scanCmd(dir, R"("timeoutOverrides":[{"pathContains":"x"}])"))) == "invalid_field");
    CHECK(errCode(rig.send(scanCmd(dir, R"("timeoutOverrides":"x")"))) == "invalid_field");
}

TEST_CASE("scanner app: requests run on the message thread while its message loop is running", "[scan]")
{
    Rig rig;
    std::string err;
    auto p = delta::SpawnedProcess::start({ DELTA_TEST_SCANNER, "--serve", "--priority", "normal" }, err);
    REQUIRE(p != nullptr);
    // Each request is handed to MessageManager::callAsync; two pings and a bad request all complete.
    REQUIRE(p->write(std::string("{\"ping\":true}\n{\"ping\":true}\nnot json\n")));
    std::string out;
    for (int i = 0; i < 200 && std::count(out.begin(), out.end(), '\n') < 3; ++i)
        p->read(out, 50);
    const auto lines = juce::StringArray::fromLines(juce::String(out).trim());
    REQUIRE(lines.size() == 3);
    for (int i = 0; i < 2; ++i)
    {
        const auto r = juce::JSON::parse(lines[i]);
        CHECK(static_cast<bool>(r["pong"]));
        CHECK(static_cast<bool>(r["messageThread"]));
    }
    CHECK(lines[2].contains("bad request"));
}

namespace
{
// Test seams for the in-process describe: no real plugin binary is involved.
void installFakeInProcess(Rig& rig, int& describeCalls)
{
    delta::PluginLoader::TestHooks hooks;
    hooks.describe = [&describeCalls](const juce::String& format, const juce::String& file,
                                      std::vector<juce::PluginDescription>& out, juce::String&) {
        ++describeCalls;
        juce::PluginDescription d;
        d.pluginFormatName = format;
        d.fileOrIdentifier = file;
        d.name = "InProcess";
        d.manufacturerName = "Acme";
        d.uniqueId = 7;
        d.isInstrument = true;
        out.push_back(d);
        return true;
    };
    hooks.createInstance = [](const juce::PluginDescription&) -> std::unique_ptr<juce::AudioProcessor> {
        return std::make_unique<delta::TestSineProcessor>();
    };
    rig.loader.setTestHooks(std::move(hooks));
}

juce::String loadJson(const juce::File& f, const juce::String& extra)
{
    return R"({"id":1,"cmd":"instrument.load","token":"V_X","scanTimeoutMs":300,)" + extra
           + R"("plugin":{"format":"VST3","fileOrIdentifier":")" + f.getFullPathName() + R"("}})";
}
} // namespace

TEST_CASE("instrument.load: allowInProcessDescribe loads a plugin the scanner times out on; without it: refused", "[scan]")
{
    Rig rig;
    const auto log = rig.tmp.dir.getChildFile("calls.log");
    rig.scanService.setScanner(writeScript(rig.tmp.dir, fakeBody(log))); // *Slow*: never answers
    const auto slow = touch(rig.tmp.dir, "Slow.vst3");
    int describeCalls = 0;
    installFakeInProcess(rig, describeCalls);

    auto refused = rig.send(loadJson(slow, ""));
    CHECK(errCode(refused) == "load_failed");
    CHECK(refused["error"]["message"].toString().contains("blocked"));
    CHECK(describeCalls == 0);

    auto refused2 = rig.send(loadJson(slow, R"("allowInProcessDescribe":false,)"));
    CHECK(errCode(refused2) == "load_failed");
    CHECK(describeCalls == 0);

    auto ok = rig.send(loadJson(slow, R"("allowInProcessDescribe":true,)"));
    REQUIRE(isOk(ok));
    CHECK(describeCalls == 1);
    CHECK(static_cast<bool>(ok["describedInProcess"]));
    CHECK(ok["plugin"]["name"].toString() == "InProcess");
    CHECK(rig.send(R"({"id":2,"cmd":"instrument.list"})")["instruments"].size() == 1);
}

TEST_CASE("instrument.load: a scanner that works is preferred even with allowInProcessDescribe", "[scan]")
{
    Rig rig;
    rig.scanService.setScanner(writeScript(rig.tmp.dir, fakeBody(rig.tmp.dir.getChildFile("calls.log"))));
    int describeCalls = 0;
    installFakeInProcess(rig, describeCalls);
    // The fake scanner answers with a description whose XML is not loadable by our fake create; only check
    // that the in-process path was not taken.
    auto r = rig.send(loadJson(touch(rig.tmp.dir, "Good.vst3"), R"("allowInProcessDescribe":true,)"));
    CHECK(describeCalls == 0);
    CHECK_FALSE(r["describedInProcess"].isBool());
}

TEST_CASE("instrument.state.restore: allowInProcessDescribe loads a blocked plugin from the state file", "[scan][state]")
{
    Rig rig;
    rig.scanService.setScanner(writeScript(rig.tmp.dir, fakeBody(rig.tmp.dir.getChildFile("calls.log"))));
    const auto slow = touch(rig.tmp.dir, "Slow.vst3");
    int describeCalls = 0;
    installFakeInProcess(rig, describeCalls);

    // Save a state for the internal instrument, then rewrite its plugin reference to the blocked file.
    REQUIRE(isOk(rig.load("V_X")));
    REQUIRE(isOk(rig.send(R"({"id":2,"cmd":"instrument.state.save","token":"V_X"})")));
    REQUIRE(isOk(rig.send(R"({"id":3,"cmd":"instrument.unload","token":"V_X"})")));
    const auto stateFile = rig.tmp.dir.getChildFile("state").getChildFile("V_X.state.json");
    auto doc = juce::JSON::parse(stateFile);
    REQUIRE(doc.isObject());
    auto* plugin = doc["plugin"].getDynamicObject();
    REQUIRE(plugin != nullptr);
    plugin->setProperty("format", "VST3");
    plugin->setProperty("fileOrIdentifier", slow.getFullPathName());
    stateFile.replaceWithText(juce::JSON::toString(doc));

    auto refused = rig.send(R"({"id":4,"cmd":"instrument.state.restore","token":"V_X"})");
    CHECK(errCode(refused) == "load_failed");
    CHECK(describeCalls == 0);

    auto ok = rig.send(R"({"id":5,"cmd":"instrument.state.restore","token":"V_X","allowInProcessDescribe":true})");
    REQUIRE(isOk(ok));
    CHECK(describeCalls == 1);
    CHECK(static_cast<bool>(ok["loaded"]));
    CHECK(static_cast<bool>(ok["describedInProcess"]));
}
