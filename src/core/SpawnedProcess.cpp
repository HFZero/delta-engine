#include "SpawnedProcess.h"
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#if defined(__APPLE__)
 #include <crt_externs.h>
#endif

#if !defined(__APPLE__)
extern char** environ;
#endif

namespace delta
{
namespace
{
char** currentEnviron()
{
#if defined(__APPLE__)
    return *_NSGetEnviron();
#else
    return environ;
#endif
}

int cloexecPipe(int fds[2])
{
#if defined(__linux__)
    return ::pipe2(fds, O_CLOEXEC);
#else
    if (::pipe(fds) != 0)
        return -1;
    ::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    return 0;
#endif
}

/** Moves fd above the stdio range so that the dup2 file actions below cannot clobber it. */
int moveAboveStdio(int fd)
{
    if (fd > 2)
        return fd;
    const int n = ::fcntl(fd, F_DUPFD_CLOEXEC, 3);
    ::close(fd);
    return n;
}

void closeFd(int& fd)
{
    if (fd >= 0)
        ::close(fd);
    fd = -1;
}

} // namespace

std::unique_ptr<SpawnedProcess> SpawnedProcess::start(const std::vector<std::string>& args, std::string& error)
{
    if (args.empty())
    {
        error = "no program given";
        return nullptr;
    }
    static const bool sigpipeIgnored = [] { return ::signal(SIGPIPE, SIG_IGN) != SIG_ERR; }();
    (void) sigpipeIgnored; // a dead child must not kill the engine on write

    int toChild[2], fromChild[2];
    if (cloexecPipe(toChild) != 0)
    {
        error = std::string("pipe: ") + std::strerror(errno);
        return nullptr;
    }
    if (cloexecPipe(fromChild) != 0)
    {
        error = std::string("pipe: ") + std::strerror(errno);
        ::close(toChild[0]);
        ::close(toChild[1]);
        return nullptr;
    }
    toChild[0] = moveAboveStdio(toChild[0]);
    fromChild[1] = moveAboveStdio(fromChild[1]);

    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attr;
    posix_spawn_file_actions_init(&actions);
    posix_spawnattr_init(&attr);
    posix_spawn_file_actions_adddup2(&actions, toChild[0], 0);
    posix_spawn_file_actions_adddup2(&actions, fromChild[1], 1);
    posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
#if defined(__APPLE__)
    // Close every descriptor that the actions above do not set up explicitly.
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
#endif
    // elsewhere: every descriptor we create is close-on-exec, and dup2 clears the flag on 0 and 1.

    std::vector<char*> argv;
    for (auto& a : args)
        argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);

    pid_t pid = -1;
    const int rc = ::posix_spawn(&pid, args[0].c_str(), &actions, &attr, argv.data(), currentEnviron());
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    ::close(toChild[0]);
    ::close(fromChild[1]);
    if (rc != 0)
    {
        error = std::string("posix_spawn ") + args[0] + ": " + std::strerror(rc);
        ::close(toChild[1]);
        ::close(fromChild[0]);
        return nullptr;
    }

    std::unique_ptr<SpawnedProcess> p(new SpawnedProcess());
    p->pid = pid;
    p->inFd = toChild[1];
    p->outFd = fromChild[0];
    return p;
}

SpawnedProcess::~SpawnedProcess()
{
    closeFd(inFd);
    closeFd(outFd);
    if (!status)
    {
        kill();
        wait(2000);
    }
}

bool SpawnedProcess::write(const std::string& data)
{
    size_t done = 0;
    while (done < data.size())
    {
        const auto n = ::write(inFd, data.data() + done, data.size() - done);
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            return false;
        }
        done += static_cast<size_t>(n);
    }
    return true;
}

SpawnedProcess::ReadResult SpawnedProcess::read(std::string& out, int timeoutMs)
{
    if (outFd < 0)
        return ReadResult::eof;
    pollfd pfd { outFd, POLLIN, 0 };
    const int pr = ::poll(&pfd, 1, timeoutMs < 0 ? 0 : timeoutMs);
    if (pr < 0)
        return errno == EINTR ? ReadResult::timeout : ReadResult::eof;
    if (pr == 0)
        return ReadResult::timeout;
    char buf[8192];
    const auto n = ::read(outFd, buf, sizeof(buf));
    if (n > 0)
    {
        out.append(buf, static_cast<size_t>(n));
        return ReadResult::data;
    }
    if (n < 0 && (errno == EINTR || errno == EAGAIN))
        return ReadResult::timeout;
    return ReadResult::eof;
}

std::optional<SpawnedProcess::ExitStatus> SpawnedProcess::wait(int timeoutMs)
{
    if (status)
        return status;
    const auto t0 = std::chrono::steady_clock::now();
    for (;;)
    {
        int st = 0;
        const pid_t r = ::waitpid(pid, &st, WNOHANG);
        if (r == pid || (r < 0 && errno != EINTR))
        {
            ExitStatus es;
            if (r == pid && WIFSIGNALED(st))
            {
                es.signaled = true;
                es.signal = WTERMSIG(st);
            }
            else if (r == pid && WIFEXITED(st))
                es.code = WEXITSTATUS(st);
            status = es;
            return status;
        }
        if (std::chrono::steady_clock::now() - t0 >= std::chrono::milliseconds(timeoutMs))
            return std::nullopt;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

bool SpawnedProcess::isRunning()
{
    return !wait(0).has_value();
}

void SpawnedProcess::kill()
{
    if (!status && pid > 0)
        ::kill(pid, SIGKILL);
}

} // namespace delta
