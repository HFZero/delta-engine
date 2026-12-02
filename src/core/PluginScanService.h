// Out-of-process plugin scanning. The engine never calls findAllTypesForFile: candidate files are
// examined by a separate, long-lived `delta-engine-scan --serve` process (one request line per file) with a
// per-file timeout. A plugin that hangs or crashes the scanner: the scanner is killed, the file is recorded as
// "blocked" and skipped on later scans, and a fresh scanner continues. The scanner exits by itself when idle.
// Children are started with posix_spawn (SpawnedProcess), never fork(). Results are cached on disk.
#pragma once
#include "PluginLoader.h"
#include "SpawnedProcess.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace delta
{

inline constexpr int defaultScanTimeoutMs = 60000;
inline constexpr int defaultScanPauseMs = 50;
inline constexpr int defaultScannerIdleTimeoutMs = 30000;

/** Per-request timeout override: the first entry whose format (if set) and pathContains (if set) match wins. */
struct TimeoutOverride
{
    juce::String format;        // empty = any format
    juce::String pathContains;  // empty = any path
    int timeoutMs = defaultScanTimeoutMs;
};

int resolveScanTimeout(int defaultMs, const std::vector<TimeoutOverride>& overrides,
                       const juce::String& format, const juce::String& file);

struct ScanOptions
{
    juce::StringArray formats;   // canonical names: "VST3", "AudioUnit"
    juce::StringArray paths;
    bool pathsGiven = false;
    int timeoutMs = defaultScanTimeoutMs; // per file
    std::vector<TimeoutOverride> timeoutOverrides;
    bool rescanBlocked = false;
    int pauseMs = defaultScanPauseMs;     // pause after each file that needed a scanner process
    bool backgroundPriority = true;       // scanPriority "background" (default) | "normal"
};

struct ScannedPlugin
{
    juce::var ref;     // protocol description (format, fileOrIdentifier, name, manufacturer, uid)
    juce::String xml;  // juce::PluginDescription as XML, for instrument.load
};

struct FileScanResult
{
    enum class Status { ok, error, blocked };
    Status status = Status::error;
    std::vector<ScannedPlugin> plugins;
    juce::String reason;   // blocked: "timeout" | "crash" (killed by a signal) | "exit"
    int exitCode = 0;
    int signal = 0;        // crash: the signal number
    juce::String message;
    bool fromCache = false;
    bool cacheable = true;
};

class PluginScanService
{
public:
    PluginScanService(juce::File cacheFile, juce::File scannerExecutable);
    ~PluginScanService();

    /** True while a scanner process is alive (started, not yet exited or killed). */
    bool scannerAlive();

    /** Pid of the current scanner process (0 if none was started). For tests and diagnostics. */
    pid_t scannerPid();

    /** `overridePath` if non-empty, else `delta-engine-scan` next to this executable (inside the .app
        bundle on macOS: Contents/MacOS), else the build artefacts directory. May return a missing file. */
    static juce::File locateScanner(const juce::String& overridePath);

    /** Idle timeout the scanner process is started with (default 30 s). Takes effect at the next start. */
    void setScannerIdleTimeoutMs(int ms) { scannerIdleTimeoutMs = ms; }

    /** Reaps (waitpid) a scanner that exited by itself after its idle timeout, so it does not stay a zombie.
        Never waits for a running scan: if a request holds the scanner, it does nothing. Runs periodically on
        the service's own reaper thread; also called from the destructor's shutdown path. */
    void reapExitedScanner();

    /** Aborts running scans / scanner processes (shutdown). */
    void cancelAll() { shuttingDown = true; }

    void setScanner(juce::File scannerExecutable);
    juce::File scanner() const;

    /** Starts a background scan and returns its id immediately. */
    juce::String startScan(const ScanOptions& options);
    /** Progress and (so far / final) results. False for an unknown id. */
    bool status(const juce::String& scanId, juce::var& out) const;
    /** Blocks until the scan is done or the timeout passes. True if it is done. False for unknown id too. */
    bool wait(const juce::String& scanId, int timeoutMs) const;

    /** Examines one file or identifier (cache first, else a scanner process). Blocks the calling thread
        for at most ~timeoutMs; call it from a worker / socket thread, never the message thread. */
    FileScanResult scanFile(const juce::String& format, const juce::String& file, int timeoutMs,
                            bool rescanBlocked, const std::atomic<bool>* cancel = nullptr,
                            bool backgroundPriority = true);

    /** Source of the audio-callback overrun count (engine counter); sampled at scan start / end. */
    void setOverrunProbe(std::function<std::uint64_t()> probe);

    static bool toDescription(const juce::String& xml, juce::PluginDescription& out);

private:
    struct CacheEntry
    {
        juce::int64 mtime = 0;
        FileScanResult result;
    };
    struct Scan;

    FileScanResult runScanner(const juce::String& format, const juce::String& file, int timeoutMs,
                              const std::atomic<bool>* cancel, bool backgroundPriority);
    void refreshCacheIfChanged();
    void loadCache();
    void saveCacheLocked() const;
    void runScan(Scan& scan);
    juce::StringArray enumerate(const juce::String& format, const ScanOptions& options);

    juce::File cacheFile;
    mutable juce::int64 cacheFileMtime = 0;   // modification time of the cache file as last read / written (0 = absent)
    std::function<std::uint64_t()> overrunProbe;
    struct Session
    {
        std::unique_ptr<SpawnedProcess> proc;
        bool background = true;
        std::string buffer;  // output not yet split into lines
    };
    std::mutex scannerMutex;          // one scanner child at a time; guards session
    Session session;
    bool ensureSession(bool background, juce::String& error); // true if a live process is ready
    std::atomic<int> scannerIdleTimeoutMs { defaultScannerIdleTimeoutMs };
    void reaperLoop();
    std::thread reaper;                 // periodic reapExitedScanner(); joined in the destructor
    std::mutex reaperMutex;
    std::condition_variable reaperCv;
    bool reaperStop = false;            // guarded by reaperMutex

    mutable std::mutex cacheMutex;
    std::map<juce::String, CacheEntry> cache;
    juce::File scannerExe;

    mutable std::mutex scansMutex;
    std::map<juce::String, std::unique_ptr<Scan>> scans;
    int nextScanId = 1;
    std::atomic<bool> shuttingDown { false };

    std::mutex enumerateMutex;
    juce::AudioPluginFormatManager formats;
};

} // namespace delta
