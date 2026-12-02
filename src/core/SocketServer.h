// Unix domain socket server: newline-delimited requests, one thread per connection.
#pragma once
#include "Dispatcher.h"
#include <atomic>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace delta
{

class SocketServer
{
public:
    using Handler = std::function<HandlerResult(const juce::String& line)>;

    /** `onShutdownRequested` is invoked (on a connection thread) after the reply has been sent. */
    SocketServer(std::string socketPath, Handler handler, std::function<void()> onShutdownRequested = {});
    ~SocketServer();

    /** Returns an error message, or an empty string on success. */
    juce::String start();
    void stop();

    const std::string& path() const { return socketPath; }

private:
    struct Client
    {
        std::thread thread;
        std::atomic<bool> done { false };
    };

    void acceptLoop();
    void clientLoop(int fd, Client* self);
    void reapFinished();

    std::string socketPath;
    Handler handler;
    std::function<void()> onShutdown;

    int listenFd = -1;
    int wakeRead = -1, wakeWrite = -1;
    std::atomic<bool> stopping { false };
    std::thread acceptThread;
    std::mutex clientsMutex;
    std::list<std::unique_ptr<Client>> clients;
    bool started = false;
};

} // namespace delta
