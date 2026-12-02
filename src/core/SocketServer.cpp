#include "SocketServer.h"
#include <cerrno>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <poll.h>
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

bool sendAll(int fd, const std::string& data)
{
    size_t off = 0;
    while (off < data.size())
    {
        const auto n = ::send(fd, data.data() + off, data.size() - off, MSG_NOSIGNAL);
        if (n < 0)
        {
            if (errno == EINTR) continue;
            return false;
        }
        off += static_cast<size_t>(n);
    }
    return true;
}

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

            const auto result = handler(juce::String::fromUTF8(line.c_str(), static_cast<int>(line.size())));
            if (!sendAll(fd, result.replyLine.toStdString() + "\n"))
            {
                open = false;
                break;
            }
            if (result.shutdownRequested && onShutdown)
                onShutdown();
        }

        if (buffer.size() > maxLineBytes)
        {
            sendAll(fd, "{\"id\":null,\"ok\":false,\"error\":{\"code\":\"parse_error\",\"message\":\"line too long\"}}\n");
            break;
        }
    }

    ::close(fd);
    self->done = true;
}

} // namespace delta
