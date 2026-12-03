#include "SocketServer.h"
#include "Engine.h"
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <poll.h>
#include <mutex>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
 #define MSG_NOSIGNAL 0
#endif

namespace delta
{

namespace
{
constexpr size_t maxLineBytes = 1024 * 1024;

/**
 * One client connection's outgoing side. Replies and events both go through `out` under `m`, always as
 * whole lines, so they cannot interleave mid-line. The fd is only written with MSG_DONTWAIT: the hub thread
 * never blocks on a slow client; only the connection's own thread waits (for its replies).
 */
class Connection final : public EventSink
{
public:
    Connection(int fdIn, size_t cap, const std::atomic<bool>& stopFlag) : fd(fdIn), eventCap(cap), stopping(stopFlag) {}

    bool offerEvent(const std::string& line) override
    {
        std::lock_guard<std::mutex> lock(m);
        if (closed || broken || out.size() - outPos + line.size() + 1 > eventCap)
            return false;
        out += line;
        out += '\n';
        flushLocked();
        return true;
    }

    void pump() override
    {
        std::lock_guard<std::mutex> lock(m);
        if (!closed && !broken)
            flushLocked();
    }

    bool alive() const override
    {
        std::lock_guard<std::mutex> lock(m);
        return !closed && !broken;
    }

    /** Connection thread only. Waits until the reply has been handed to the kernel. */
    bool sendReply(const std::string& line)
    {
        {
            std::lock_guard<std::mutex> lock(m);
            if (closed || broken)
                return false;
            out += line;
            out += '\n';
        }
        for (;;)
        {
            {
                std::lock_guard<std::mutex> lock(m);
                if (closed || broken)
                    return false;
                flushLocked();
                if (broken)
                    return false;
                if (outPos == out.size())
                    return true;
            }
            if (stopping.load())
                return false;
            pollfd p { fd, POLLOUT, 0 }; // only this thread closes fd, so it stays valid here
            ::poll(&p, 1, 100);
        }
    }

    void close()
    {
        std::lock_guard<std::mutex> lock(m);
        if (!closed)
        {
            closed = true;
            ::close(fd);
        }
        out.clear();
        outPos = 0;
    }

private:
    void flushLocked()
    {
        while (outPos < out.size())
        {
            const auto n = ::send(fd, out.data() + outPos, out.size() - outPos, MSG_NOSIGNAL | MSG_DONTWAIT);
            if (n < 0)
            {
                if (errno == EINTR) continue;
                // macOS may report a full Unix socket buffer as ENOBUFS instead of EAGAIN: both mean "not now"
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOBUFS) return;
                broken = true; // broken peer: the connection thread notices on its next read
                ::shutdown(fd, SHUT_RDWR);
                out.clear();
                outPos = 0;
                return;
            }
            outPos += static_cast<size_t>(n);
        }
        out.clear();
        outPos = 0;
    }

    int fd;
    const size_t eventCap;
    const std::atomic<bool>& stopping;
    mutable std::mutex m;
    std::string out;
    size_t outPos = 0;
    bool closed = false;
    bool broken = false;
};

void setNoSigPipe([[maybe_unused]] int fd)
{
#ifdef SO_NOSIGPIPE
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
}
} // namespace

SocketServer::SocketServer(std::string path, Handler h, std::function<void()> shutdownCb)
    : socketPath(std::move(path)), handler(std::move(h)), onShutdown(std::move(shutdownCb))
{
}

SocketServer::~SocketServer()
{
    stop();
}

juce::String SocketServer::start()
{
    sockaddr_un addr {};
    if (socketPath.size() >= sizeof(addr.sun_path))
        return "socket path too long (max " + juce::String(sizeof(addr.sun_path) - 1) + " bytes): " + socketPath;

    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(socketPath).parent_path(), ec);

    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, socketPath.c_str(), sizeof(addr.sun_path) - 1);

    // Stale socket file? Only remove it if nobody is listening.
    if (std::filesystem::exists(socketPath, ec))
    {
        const int probe = ::socket(AF_UNIX, SOCK_STREAM, 0);
        const bool alive = probe >= 0 && ::connect(probe, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
        if (probe >= 0) ::close(probe);
        if (alive)
            return "another engine is already listening on " + juce::String(socketPath);
        ::unlink(socketPath.c_str());
    }

    ::signal(SIGPIPE, SIG_IGN);

    listenFd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (listenFd < 0)
        return "socket() failed: " + juce::String(std::strerror(errno));

    const auto oldMask = ::umask(0177); // socket file is owner-only
    const int rc = ::bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    ::umask(oldMask);
    if (rc != 0 || ::listen(listenFd, 16) != 0)
    {
        const auto msg = juce::String(std::strerror(errno));
        ::close(listenFd);
        listenFd = -1;
        return "cannot listen on " + juce::String(socketPath) + ": " + msg;
    }

    int fds[2];
    if (::pipe(fds) != 0)
        return "pipe() failed";
    wakeRead = fds[0];
    wakeWrite = fds[1];

    stopping = false;
    started = true;
    acceptThread = std::thread([this] { acceptLoop(); });
    return {};
}

void SocketServer::stop()
{
    if (!started)
        return;
    started = false;
    stopping = true;
    const char b = 1;
    if (::write(wakeWrite, &b, 1) < 0) { /* pipe full: already readable */ } // never drained: wakes every poller from now on

    if (acceptThread.joinable())
        acceptThread.join();

    std::list<std::unique_ptr<Client>> toJoin;
    {
        std::lock_guard<std::mutex> lock(clientsMutex);
        toJoin.swap(clients);
    }
    for (auto& c : toJoin)
        if (c->thread.joinable() && c->thread.get_id() != std::this_thread::get_id())
            c->thread.join();
        else if (c->thread.joinable())
            c->thread.detach(); // stop() called from within that client's own handler

    ::close(listenFd);
    ::close(wakeRead);
    ::close(wakeWrite);
    listenFd = wakeRead = wakeWrite = -1;
    ::unlink(socketPath.c_str());
}

void SocketServer::reapFinished()
{
    std::lock_guard<std::mutex> lock(clientsMutex);
    for (auto it = clients.begin(); it != clients.end();)
    {
        if ((*it)->done.load())
        {
            (*it)->thread.join();
            it = clients.erase(it);
        }
        else
            ++it;
    }
}

void SocketServer::acceptLoop()
{
    while (!stopping)
    {
        pollfd fds[2] = { { listenFd, POLLIN, 0 }, { wakeRead, POLLIN, 0 } };
        if (::poll(fds, 2, -1) < 0)
        {
            if (errno == EINTR) continue;
            break;
        }
        if (fds[1].revents != 0)
            break;
        if ((fds[0].revents & POLLIN) == 0)
            continue;

        const int fd = ::accept(listenFd, nullptr, nullptr);
        if (fd < 0)
            continue;
        setNoSigPipe(fd);

        reapFinished();
        auto client = std::make_unique<Client>();
        auto* raw = client.get();
        std::lock_guard<std::mutex> lock(clientsMutex);
        client->thread = std::thread([this, fd, raw] { clientLoop(fd, raw); });
        clients.push_back(std::move(client));
    }
}

void SocketServer::clientLoop(int fd, Client* self)
{
    std::string buffer;
    char chunk[4096];
    bool open = true;
    // Every write path relies on the socket never blocking (the hub must not stall on a slow client), and
    // MSG_DONTWAIT is not honoured everywhere (observed on macOS): make the socket itself non-blocking.
    // The connection thread only ever recv()s after poll() says readable, so this does not affect reads.
    if (const int fl = ::fcntl(fd, F_GETFL, 0); fl >= 0)
        ::fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    // macOS gives a Unix stream socket an 8 KB send buffer, Linux ~200 KB. Ask for room (a request, not a promise).
    {
        const int sndbuf = sendBufferOverride > 0
            ? sendBufferOverride
            : static_cast<int>(std::max<size_t>(256 * 1024, std::min<size_t>(eventBufferLimit, 1024 * 1024)));
        ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));
    }
    auto conn = std::make_shared<Connection>(fd, eventBufferLimit, stopping);

    while (open && !stopping)
    {
        pollfd fds[2] = { { fd, POLLIN, 0 }, { wakeRead, POLLIN, 0 } };
        if (::poll(fds, 2, -1) < 0)
        {
            if (errno == EINTR) continue;
            break;
        }
        if (fds[1].revents != 0)
            break;
        if ((fds[0].revents & (POLLIN | POLLHUP | POLLERR)) == 0)
            continue;

        const auto n = ::recv(fd, chunk, sizeof(chunk), 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        LatencyProbe::markReceive(Engine::hostNowNs()); // latency probe: receipt time of the lines in this chunk
        buffer.append(chunk, static_cast<size_t>(n));

        size_t nl;
        while (open && (nl = buffer.find('\n')) != std::string::npos)
        {
            std::string line = buffer.substr(0, nl);
            buffer.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.find_first_not_of(" \t") == std::string::npos)
                continue;

            const auto result = handler(juce::String::fromUTF8(line.c_str(), static_cast<int>(line.size())), conn);
            if (!conn->sendReply(result.replyLine.toStdString()))
            {
                open = false;
                break;
            }
            if (result.afterReply)
                result.afterReply();
            if (result.shutdownRequested && onShutdown)
                onShutdown();
        }

        if (buffer.size() > maxLineBytes)
        {
            conn->sendReply(R"({"id":null,"ok":false,"error":{"code":"parse_error","message":"line too long"}})");
            break;
        }
    }

    conn->close();
    self->done = true;
}

} // namespace delta
