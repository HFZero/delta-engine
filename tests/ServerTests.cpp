// End-to-end: real Unix socket, real server threads, no audio device.
#include "AllocCounter.h"
#include "Rig.h"
#include "core/RenderClock.h"
#include "core/SocketServer.h"
#include <atomic>
#include <chrono>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

using namespace dtest;

namespace
{
std::string shortSocketPath()
{
    // sun_path is short (104/108 bytes): keep it out of deep temp directories
    static std::atomic<int> counter { 0 };
    return "/tmp/dts-" + std::to_string(::getpid()) + "-" + std::to_string(counter++) + ".sock";
}

struct Client
{
    int fd = -1;
    std::string pending;

    explicit Client(const std::string& path, int rcvBuf = 0)
    {
        sockaddr_un addr {};
        addr.sun_family = AF_UNIX;
        std::copy(path.begin(), path.end(), addr.sun_path);
        fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        REQUIRE(fd >= 0);
        if (rcvBuf > 0) ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvBuf, sizeof(rcvBuf));
        REQUIRE(::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    }
    ~Client() { if (fd >= 0) ::close(fd); }

    void sendRaw(const std::string& s) { REQUIRE(::write(fd, s.data(), s.size()) == static_cast<ssize_t>(s.size())); }

    std::string readLine(int timeoutMs = 5000)
    {
        for (;;)
        {
            if (auto nl = pending.find('\n'); nl != std::string::npos)
            {
                auto line = pending.substr(0, nl);
                pending.erase(0, nl + 1);
                return line;
            }
            pollfd p { fd, POLLIN, 0 };
            if (::poll(&p, 1, timeoutMs) <= 0)
                return "<timeout>";
            char buf[4096];
            const auto n = ::read(fd, buf, sizeof(buf));
            if (n <= 0)
                return "<closed>";
            pending.append(buf, static_cast<size_t>(n));
        }
    }

    juce::var call(const juce::String& json)
    {
        sendRaw(json.toStdString() + "\n");
        return juce::JSON::parse(juce::String(readLine()));
    }
};

struct ServerRig
{
    Rig rig;
    std::string path = shortSocketPath();
    std::atomic<bool> shutdownSeen { false };
    delta::SocketServer server;

    explicit ServerRig(size_t eventBufferLimit = 1024 * 1024, int sendBuf = 0)
        : server(path, [this](const juce::String& l, const std::shared_ptr<delta::EventSink>& c) { return rig.dispatcher.handleLine(l, c); },
                 [this] { shutdownSeen = true; })
    {
        server.setEventBufferLimit(eventBufferLimit);
        server.setSendBufferSize(sendBuf);
        const auto err = server.start();
        REQUIRE(err.isEmpty());
    }
};
} // namespace

TEST_CASE("server: commands over a real socket", "[server]")
{
    ServerRig s;
    Client c(s.path);

    auto status = c.call(R"({"id":"s1","cmd":"engine.status"})");
    REQUIRE(isOk(status));
    CHECK(status["id"].toString() == "s1");
    CHECK(static_cast<int>(status["sampleRate"]) == 48000);

    auto load = c.call(R"({"id":2,"cmd":"instrument.load","token":"V_Vc1","plugin":{"format":"internal","fileOrIdentifier":"delta.test.sine"}})");
    REQUIRE(isOk(load));
    CHECK(load.hasProperty("loadMs"));

    auto sched = c.call(R"({"id":3,"cmd":"events.schedule","token":"V_Vc1","events":[{"at":"now","type":"noteOn","channel":1,"note":60}]})");
    REQUIRE(isOk(sched));
    CHECK(static_cast<int>(sched["accepted"]) == 1);

    // the event crossed the socket thread -> FIFO -> "audio thread" and plays at the right sample
    std::vector<float> L, R;
    s.rig.render(512, L, R);
    CHECK(firstNonZero(L) == 0);

    CHECK(errCode(c.call(R"({"id":4,"cmd":"bogus"})")) == "unknown_command");
    CHECK(errCode(c.call(R"({"id":5,"cmd":"instrument.unload","token":"bad token"})")) == "invalid_token");
    CHECK(errCode(c.call("this is not json")) == "parse_error");
    CHECK(isOk(c.call(R"({"id":6,"cmd":"instrument.unload","token":"V_Vc1"})")));
}

TEST_CASE("server: pipelined requests, split writes, blank lines, CRLF", "[server]")
{
    ServerRig s;
    Client c(s.path);

    c.sendRaw("{\"id\":1,\"cmd\":\"engine.status\"}\n\n{\"id\":2,\"cmd\":\"instrument.list\"}\r\n");
    CHECK(juce::JSON::parse(juce::String(c.readLine()))["id"] == juce::var(1));
    CHECK(juce::JSON::parse(juce::String(c.readLine()))["id"] == juce::var(2));

    c.sendRaw("{\"id\":3,\"cmd\":\"eng");
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    c.sendRaw("ine.status\"}\n");
    CHECK(juce::JSON::parse(juce::String(c.readLine()))["id"] == juce::var(3));
}

TEST_CASE("server: several clients at once", "[server]")
{
    ServerRig s;
    REQUIRE(isOk(s.rig.load("T")));

    std::atomic<int> okCount { 0 };
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([&, t] {
            Client c(s.path);
            for (int i = 0; i < 25; ++i)
            {
                auto r = c.call(R"({"id":)" + juce::String(t * 100 + i)
                                + R"(,"cmd":"events.schedule","token":"T","events":[{"at":"now","type":"cc","channel":1,"controller":1,"value":5}]})");
                if (isOk(r) && static_cast<int>(r["id"]) == t * 100 + i)
                    ++okCount;
            }
        });
    for (auto& th : threads) th.join();
    CHECK(okCount == 100);
}

TEST_CASE("server: engine.shutdown replies, then signals", "[server]")
{
    ServerRig s;
    Client c(s.path);
    auto r = c.call(R"({"id":1,"cmd":"engine.shutdown"})");
    CHECK(isOk(r));
    for (int i = 0; i < 100 && !s.shutdownSeen; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(s.shutdownSeen);
}

TEST_CASE("server: socket file lifecycle", "[server]")
{
    const auto path = shortSocketPath();
    Rig rig;
    auto handler = [&](const juce::String& l, const std::shared_ptr<delta::EventSink>& c) { return rig.dispatcher.handleLine(l, c); };

    {
        delta::SocketServer a(path, handler);
        REQUIRE(a.start().isEmpty());
        CHECK(juce::File(path).exists());

        delta::SocketServer b(path, handler); // second engine on the same socket
        CHECK(b.start().containsIgnoreCase("already"));
        CHECK(juce::File(path).exists());     // first one is not disturbed
        Client c(path);
        CHECK(isOk(c.call(R"({"id":1,"cmd":"engine.status"})")));
    }
    CHECK_FALSE(juce::File(path).exists()); // removed on stop

    // a stale file (crashed engine) is replaced
    {
        sockaddr_un addr {};
        addr.sun_family = AF_UNIX;
        std::copy(path.begin(), path.end(), addr.sun_path);
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        REQUIRE(::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        ::close(fd); // file remains, nobody listens
        REQUIRE(juce::File(path).exists());

        delta::SocketServer d(path, handler);
        CHECK(d.start().isEmpty());
    }

    delta::SocketServer tooLong(std::string(200, 'x'), handler);
    CHECK(tooLong.start().containsIgnoreCase("too long"));
}

TEST_CASE("server + render clock: end-to-end without an audio device", "[server][clock]")
{
    ServerRig s;
    delta::RenderClock clock(s.rig.engine, 128);
    clock.start();
    Client c(s.path);

    REQUIRE(isOk(c.call(R"({"id":1,"cmd":"instrument.load","token":"V_Vc1","plugin":{"format":"internal","fileOrIdentifier":"delta.test.sine"}})")));
    auto st = c.call(R"({"id":2,"cmd":"engine.status"})");
    REQUIRE(isOk(st));
    CHECK(static_cast<double>(st["anchor"]["speed"]) == 1.0);
    const auto p0 = static_cast<juce::int64>(st["anchor"]["position"]);

    // schedule 100 ms ahead (4800 samples) and one in the past
    const auto at = p0 + 4800 + 9600;
    auto r = c.call(R"({"id":3,"cmd":"events.schedule","token":"V_Vc1","events":[{"at":)" + juce::String(at)
                    + R"(,"type":"noteOn","channel":1,"note":60},{"at":0,"type":"noteOff","channel":1,"note":61}]})");
    REQUIRE(isOk(r));
    CHECK_FALSE(r["results"][0].hasProperty("lateBySamples"));
    CHECK(static_cast<juce::int64>(r["results"][1]["lateBySamples"]) > 0);

    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    auto st2 = c.call(R"({"id":4,"cmd":"engine.status"})");
    CHECK(static_cast<juce::int64>(st2["anchor"]["position"]) > p0);
    CHECK(static_cast<juce::int64>(st2["counters"]["lateEvents"]) >= 1);
    clock.stop();
}

// ---- event stream (engine.subscribe) ---------------------------------------------------------------
namespace
{
juce::var readEvent(Client& c, int timeoutMs = 5000) { return juce::JSON::parse(juce::String(c.readLine(timeoutMs))); }

juce::String noteOnAtJson(const char* token, int at, int note)
{
    return R"({"id":9,"cmd":"events.schedule","token":")" + juce::String(token) + R"(","events":[{"at":)" + juce::String(at)
           + R"(,"type":"noteOn","channel":1,"note":)" + juce::String(note) + R"(,"velocity":60}]})";
}
} // namespace

TEST_CASE("events: subscribe, played with exact sample, instruments, unsubscribe", "[server][events]")
{
    ServerRig s;
    Client watcher(s.path), driver(s.path);

    auto sub = watcher.call(R"({"id":"a","cmd":"engine.subscribe","topics":["played","instruments"]})");
    REQUIRE(isOk(sub));
    CHECK(sub["id"].toString() == "a");
    REQUIRE(sub["topics"].size() == 2);
    auto first = readEvent(watcher);
    CHECK(first["event"].toString() == "instruments");
    CHECK(first["tokens"].size() == 0);
    CHECK_FALSE(first.hasProperty("id"));

    // load -> instruments event
    REQUIRE(isOk(driver.call(R"({"id":1,"cmd":"instrument.load","token":"SM_Vc_Solo","plugin":{"format":"internal","fileOrIdentifier":"delta.test.sine"}})")));
    auto inst = readEvent(watcher);
    CHECK(inst["event"].toString() == "instruments");
    REQUIRE(inst["tokens"].size() == 1);
    CHECK(inst["tokens"][0]["token"].toString() == "SM_Vc_Solo");
    CHECK(inst["tokens"][0]["name"].toString() == "Delta Test Sine");
    CHECK(inst["tokens"][0]["format"].toString() == "internal");

    // events scheduled by ANOTHER client are reported to the subscriber, at the exact sample
    REQUIRE(isOk(driver.call(R"({"id":2,"cmd":"events.schedule","token":"SM_Vc_Solo","events":[{"at":1000,"type":"noteOn","channel":1,"note":48,"velocity":60},{"at":1200,"type":"cc","channel":2,"controller":7,"value":64},{"at":1300,"type":"pitchBend","channel":1,"value":9000},{"at":1537,"type":"noteOff","channel":1,"note":48}]})")));
    std::vector<float> L, R;
    s.rig.render(4096, L, R);

    auto e = readEvent(watcher);
    CHECK(e["event"].toString() == "played");
    CHECK(e["token"].toString() == "SM_Vc_Solo");
    CHECK(static_cast<juce::int64>(e["at"]) == 1000);
    CHECK(e["type"].toString() == "noteOn");
    CHECK(static_cast<int>(e["channel"]) == 1);
    CHECK(static_cast<int>(e["note"]) == 48);
    CHECK(static_cast<int>(e["velocity"]) == 60);
    e = readEvent(watcher);
    CHECK(static_cast<juce::int64>(e["at"]) == 1200);
    CHECK(e["type"].toString() == "cc");
    CHECK(static_cast<int>(e["channel"]) == 2);
    CHECK(static_cast<int>(e["controller"]) == 7);
    CHECK(static_cast<int>(e["value"]) == 64);
    e = readEvent(watcher);
    CHECK(static_cast<juce::int64>(e["at"]) == 1300);
    CHECK(e["type"].toString() == "pitchBend");
    CHECK(static_cast<int>(e["value"]) == 9000);
    e = readEvent(watcher);
    CHECK(static_cast<juce::int64>(e["at"]) == 1537);
    CHECK(e["type"].toString() == "noteOff");

    // a reply to a request is never mixed into the stream and stays on its own connection
    CHECK(isOk(driver.call(R"({"id":3,"cmd":"engine.status"})")));

    // unload -> instruments event with an empty list
    REQUIRE(isOk(driver.call(R"({"id":4,"cmd":"instrument.unload","token":"SM_Vc_Solo"})")));
    inst = readEvent(watcher);
    CHECK(inst["event"].toString() == "instruments");
    CHECK(inst["tokens"].size() == 0);

    // unsubscribe from played: no more played lines, instruments continue
    REQUIRE(isOk(driver.call(R"({"id":5,"cmd":"instrument.load","token":"T2","plugin":{"format":"internal","fileOrIdentifier":"delta.test.sine"}})")));
    CHECK(readEvent(watcher)["event"].toString() == "instruments");
    auto un = watcher.call(R"({"id":"u","cmd":"engine.unsubscribe","topics":["played"]})");
    REQUIRE(isOk(un));
    REQUIRE(un["topics"].size() == 1);
    CHECK(un["topics"][0].toString() == "instruments");
    REQUIRE(isOk(driver.call(noteOnAtJson("T2", 9000, 50))));
    s.rig.render(2048, L, R);
    CHECK(watcher.readLine(300) == "<timeout>");
}

TEST_CASE("events: bad subscribe requests", "[server][events]")
{
    ServerRig s;
    Client c(s.path);
    CHECK(errCode(c.call(R"({"id":1,"cmd":"engine.subscribe"})")) == "missing_field");
    CHECK(errCode(c.call(R"({"id":1,"cmd":"engine.subscribe","topics":"played"})")) == "invalid_field");
    CHECK(errCode(c.call(R"({"id":1,"cmd":"engine.subscribe","topics":["nope"]})")) == "invalid_field");
    // without a socket (unit-test rig) there is nothing to subscribe
    CHECK(errCode(s.rig.send(R"({"id":1,"cmd":"engine.subscribe","topics":["played"]})")) == "invalid_request");
}

namespace
{
void slowClientContract(int sendBuf, int clientRcvBuf)
{
    // Contract, not buffer sizes: kernel buffering differs per OS (Linux ~200 KB, macOS 8 KB and peer-dependent).
    //  - a client that never reads never stalls the hub, other clients or commands;
    //  - every event is accounted for per client: delivered ("played") or counted ("dropped");
    //  - the unread client sees dropped > 0 (the stream is far larger than any socket buffer plus the
    //    per-connection cap), unless the server disconnected it, which the contract also allows.
    ServerRig s(256 * 1024, sendBuf);
    REQUIRE(isOk(s.rig.load("T")));
    Client slow(s.path, clientRcvBuf), fast(s.path, clientRcvBuf), driver(s.path), probe(s.path);
    REQUIRE(isOk(slow.call(R"({"id":1,"cmd":"engine.subscribe","topics":["played"]})")));
    REQUIRE(isOk(fast.call(R"({"id":1,"cmd":"engine.subscribe","topics":["played"]})")));

    constexpr int total = 20000, chunk = 1000;
    constexpr int readTimeoutMs = 15000; // generous: CI and macOS are slow
    std::atomic<int> fastPlayed { 0 }, fastDropped { 0 };
    std::atomic<bool> fastStalled { false };
    std::thread reader([&] {
        while (fastPlayed + fastDropped < total)
        {
            const auto line = fast.readLine(readTimeoutMs);
            if (line.rfind("<", 0) == 0)
            {
                fastStalled = true;
                break;
            }
            const auto v = juce::JSON::parse(juce::String(line));
            if (v["event"].toString() == "played") ++fastPlayed;
            else if (v["event"].toString() == "dropped") fastDropped += static_cast<int>(v["count"]);
        }
    });

    std::vector<float> L, R;
    for (int c = 0; c < total / chunk; ++c)
    {
        juce::String events = "[";
        for (int i = 0; i < chunk; ++i)
            events << (i ? "," : "") << R"({"at":)" << juce::String(c * 1024 + i) << R"(,"type":"cc","channel":1,"controller":1,"value":5})";
        events << "]";
        REQUIRE(isOk(driver.call(R"({"id":1,"cmd":"events.schedule","token":"T","events":)" + events + "}")));
        s.rig.render(1024, L, R);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        // commands from other clients are still answered while the slow client is stuck
        REQUIRE(isOk(probe.call(R"({"id":"p","cmd":"engine.status"})")));
    }
    reader.join();
    CHECK_FALSE(fastStalled);                       // the hub kept serving the fast client (no deadlock)
    CHECK(fastPlayed > 0);
    CHECK(fastPlayed + fastDropped == total);       // nothing lost silently (drops, if any, are counted)

    // the slow client now reads: delivered + counted must again cover every event (or it was disconnected)
    int played = 0, dropped = 0;
    bool disconnected = false;
    while (played + dropped < total)
    {
        const auto line = slow.readLine(readTimeoutMs);
        if (line == "<closed>") { disconnected = true; break; }
        if (line.rfind("<", 0) == 0)
            break; // timeout: reported by the accounting check below
        const auto v = juce::JSON::parse(juce::String(line));
        if (v["event"].toString() == "played") ++played;
        else if (v["event"].toString() == "dropped") dropped += static_cast<int>(v["count"]);
    }
    if (!disconnected)
    {
        CHECK(dropped > 0);
        CHECK(played + dropped == total);
        CHECK(isOk(slow.call(R"({"id":"after","cmd":"engine.status"})")));
    }
    CHECK(isOk(probe.call(R"({"id":"end","cmd":"engine.status"})")));
}

} // namespace

TEST_CASE("events: a client that never reads does not block others and gets a dropped count", "[server][events]")
{
    slowClientContract(0, 0);
}

TEST_CASE("events: slow-client contract with tiny socket buffers on both ends (macOS-like)", "[server][events]")
{
    slowClientContract(4096, 4096);
}

TEST_CASE("events: the render path still does not allocate with subscribers", "[server][events][realtime]")
{
    ServerRig s;
    REQUIRE(isOk(s.rig.load("A")));
    Client watcher(s.path);
    REQUIRE(isOk(watcher.call(R"({"id":1,"cmd":"engine.subscribe","topics":["played"]})")));

    std::vector<float> l(128), r(128);
    float* ch[2] = { l.data(), r.data() };
    for (int i = 0; i < 4; ++i) s.rig.engine.process(ch, 2, 128);

    juce::String events = "[";
    for (int i = 0; i < 100; ++i)
        events << (i ? "," : "") << R"({"at":)" << juce::String(512 + i * 3) << R"(,"type":"noteOn","channel":1,"note":)"
               << juce::String(40 + (i % 40)) << R"(,"velocity":90})";
    events << "]";
    REQUIRE(isOk(s.rig.send(R"({"id":1,"cmd":"events.schedule","token":"A","events":)" + events + "}")));
    {
        ScopedAllocTracking guard;
        for (int i = 0; i < 16; ++i)
            s.rig.engine.process(ch, 2, 128);
        CHECK(guard.count() == 0);
    }
    for (int i = 0; i < 100; ++i)
    {
        auto e = readEvent(watcher);
        REQUIRE(e["event"].toString() == "played");
        CHECK(static_cast<juce::int64>(e["at"]) == 512 + i * 3);
    }
}

TEST_CASE("events: template and windows topics over the socket; template.load does not block other clients", "[server][events][template]")
{
    ServerRig s;
    Client watcher(s.path), other(s.path);
    auto sub = watcher.call(R"({"id":1,"cmd":"engine.subscribe","topics":["template","windows"]})");
    REQUIRE(isOk(sub));
    REQUIRE(sub["topics"].size() == 2);
    CHECK(sub["topics"][0].toString() == "template");
    CHECK(sub["topics"][1].toString() == "windows");

    auto dir = s.rig.tmp.dir.getChildFile("state").getChildFile("templates");
    dir.createDirectory();
    dir.getChildFile("n.template.json").replaceWithText(
        R"({"format":"delta-engine-template","version":1,"name":"n","instruments":[{"token":"A","plugin":{"format":"internal","fileOrIdentifier":"delta.test.sine"}}]})");
    auto job = other.call(R"({"id":2,"cmd":"template.load","name":"n"})");
    REQUIRE(isOk(job));
    CHECK(isOk(other.call(R"({"id":3,"cmd":"engine.status"})")));
    auto e = readEvent(watcher);
    CHECK(e["event"].toString() == "template");
    CHECK(e["jobId"].toString() == job["jobId"].toString());
    juce::var last = e;
    while (last["state"].toString() != "done")
        last = readEvent(watcher);
    CHECK(static_cast<int>(last["done"]) == 1);
}
