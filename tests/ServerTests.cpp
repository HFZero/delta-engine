// End-to-end: real Unix socket, real server threads, no audio device.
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

    explicit Client(const std::string& path)
    {
        sockaddr_un addr {};
        addr.sun_family = AF_UNIX;
        std::copy(path.begin(), path.end(), addr.sun_path);
        fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        REQUIRE(fd >= 0);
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

    ServerRig()
        : server(path, [this](const juce::String& l) { return rig.dispatcher.handleLine(l); },
                 [this] { shutdownSeen = true; })
    {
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
    auto handler = [&](const juce::String& l) { return rig.dispatcher.handleLine(l); };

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
