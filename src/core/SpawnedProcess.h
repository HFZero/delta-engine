// Child processes for the engine. The engine never calls fork(): fork()ing a large multi-threaded process
// (an engine with plugins loaded is ~800 MB) stalls the parent, audio thread included. Children start with
// posix_spawn; only stdin/stdout pipes are inherited (stderr goes to /dev/null).
#pragma once
#include <memory>
#include <optional>
#include <string>
#include <sys/types.h>
#include <vector>

namespace delta
{

class SpawnedProcess
{
public:
    struct ExitStatus
    {
        bool signaled = false; // killed by a signal (crash, or our SIGKILL)
        int signal = 0;        // valid if signaled
        int code = 0;          // exit code, valid if !signaled
    };
    enum class ReadResult { data, timeout, eof };

    /** Starts `args[0]` with the given arguments. Null on failure (`error` says why). */
    static std::unique_ptr<SpawnedProcess> start(const std::vector<std::string>& args, std::string& error);
    ~SpawnedProcess(); // SIGKILLs a still-running child and reaps it

    SpawnedProcess(const SpawnedProcess&) = delete;
    SpawnedProcess& operator=(const SpawnedProcess&) = delete;

    /** Writes everything to the child's stdin (blocking). False if the child's stdin is closed. */
    bool write(const std::string& data);
    /** Waits up to timeoutMs for output; appends what arrives to `out`. */
    ReadResult read(std::string& out, int timeoutMs);
    /** True until the child has been reaped (non-blocking check). */
    bool isRunning();
    void kill();
    pid_t processId() const { return pid; }
    /** Reaps the child, waiting up to timeoutMs. Nullopt if it is still running. */
    std::optional<ExitStatus> wait(int timeoutMs);

private:
    SpawnedProcess() = default;
    pid_t pid = -1;
    int inFd = -1, outFd = -1;
    std::optional<ExitStatus> status;
};

} // namespace delta
