// delta-engine-ctl: send one command line to the engine socket, print the reply line.
//   delta-engine-ctl [--socket PATH] '<json command>'
//   delta-engine-ctl [--socket PATH] play <token> <note> <velocity> <durationMs>
#include "common/SocketPath.h"
#include <cmath>
#include <iostream>
#include <juce_core/juce_core.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int connectTo(const std::string& path)
{
    sockaddr_un addr {};
    if (path.size() >= sizeof(addr.sun_path))
    {
        std::cerr << "socket path too long\n";
        return -1;
    }
    addr.sun_family = AF_UNIX;
    std::copy(path.begin(), path.end(), addr.sun_path);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0 || ::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0)
    {
        std::cerr << "delta-engine-ctl: cannot connect to " << path << " (is delta-engine running?)\n";
        if (fd >= 0) ::close(fd);
        return -1;
    }
    return fd;
}

static bool request(int fd, const std::string& line, std::string& reply)
{
    const std::string out = line + "\n";
    if (::write(fd, out.data(), out.size()) != static_cast<ssize_t>(out.size()))
        return false;
    reply.clear();
    char c;
    while (::read(fd, &c, 1) == 1)
    {
        if (c == '\n') return true;
        reply.push_back(c);
    }
    return false;
}

int main(int argc, char** argv)
{
    std::string socketPath = delta::defaultSocketPath();
    int i = 1;
    if (i + 1 < argc && std::string(argv[i]) == "--socket")
    {
        socketPath = argv[i + 1];
        i += 2;
    }
    if (i >= argc)
    {
        std::cerr << "usage: delta-engine-ctl [--socket PATH] '<json>' | play <token> <note> <velocity> <durationMs>\n";
        return 64;
    }

    const int fd = connectTo(socketPath);
    if (fd < 0)
        return 1;

    std::string reply;
    const std::string first = argv[i];

    if (first == "play")
    {
        if (argc - i != 5)
        {
            std::cerr << "usage: delta-engine-ctl play <token> <note> <velocity> <durationMs>\n";
            return 64;
        }
        const std::string token = argv[i + 1];
        const int note = std::stoi(argv[i + 2]);
        const int velocity = std::stoi(argv[i + 3]);
        const double durationMs = std::stod(argv[i + 4]);

        if (!request(fd, R"({"id":"s","cmd":"engine.status"})", reply))
            return 1;
        const auto status = juce::JSON::parse(juce::String(reply));
        const auto anchor = status["anchor"];
        if (!anchor.isObject())
        {
            std::cerr << reply << "\n";
            return 1;
        }
        // Current position = anchor extrapolated to "now" on the engine's host clock.
        const double sr = anchor["sample_rate"];
        const double elapsedNs = static_cast<double>(static_cast<juce::int64>(status["hostNowNs"]))
                                 - static_cast<double>(static_cast<juce::int64>(anchor["host_ns"]));
        const auto nowPos = static_cast<juce::int64>(anchor["position"])
                            + static_cast<juce::int64>(std::llround(elapsedNs * 1e-9 * sr * static_cast<double>(anchor["speed"])));
        const auto offPos = nowPos + static_cast<juce::int64>(std::llround(durationMs * 1e-3 * sr));

        const std::string cmd = R"({"id":"play","cmd":"events.schedule","token":")" + token
            + R"(","events":[{"at":"now","type":"noteOn","channel":1,"note":)" + std::to_string(note)
            + R"(,"velocity":)" + std::to_string(velocity)
            + R"(},{"at":)" + std::to_string(offPos) + R"(,"type":"noteOff","channel":1,"note":)" + std::to_string(note) + "}]}";
        if (!request(fd, cmd, reply))
            return 1;
    }
    else if (!request(fd, first, reply))
    {
        std::cerr << "delta-engine-ctl: connection closed without a reply\n";
        return 1;
    }

    std::cout << reply << "\n";
    ::close(fd);
    const auto parsed = juce::JSON::parse(juce::String(reply));
    return parsed.isObject() && static_cast<bool>(parsed["ok"]) ? 0 : 1; // exit status mirrors "ok"
}
