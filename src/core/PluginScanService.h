// Out-of-process plugin scanning. The engine never calls findAllTypesForFile: every candidate file is
// examined by a separate `delta-engine-scan` process with a timeout. A plugin that hangs or crashes the
// scanner is killed, recorded as "blocked" and skipped on later scans. Results are cached on disk.
#pragma once
#include "PluginLoader.h"
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace delta
{

inline constexpr int defaultScanTimeoutMs = 20000;

struct ScanOptions
{
    juce::StringArray formats;   // canonical names: "VST3", "AudioUnit"
    juce::StringArray paths;
    bool pathsGiven = false;
    int timeoutMs = defaultScanTimeoutMs; // per file
    bool rescanBlocked = false;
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
    juce::String reason;   // blocked: "timeout" | "crash" | "exit"
    int exitCode = 0;
    juce::String message;
    bool fromCache = false;
    bool cacheable = true;
};

class PluginScanService
{
public:
    PluginScanService(juce::File cacheFile, juce::File scannerExecutable);
    ~PluginScanService();

    /** `overridePath` if non-empty, else `delta-engine-scan` next to this executable (inside the .app
        bundle on macOS: Contents/MacOS), else the build artefacts directory. May return a missing file. */
    static juce::File locateScanner(const juce::String& overridePath);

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
                            bool rescanBlocked, const std::atomic<bool>* cancel = nullptr);

    static bool toDescription(const juce::String& xml, juce::PluginDescription& out);

private:
    struct CacheEntry
    {
        juce::int64 mtime = 0;
        FileScanResult result;
    };
    struct Scan;

    FileScanResult runScanner(const juce::String& format, const juce::String& file, int timeoutMs,
                              const std::atomic<bool>* cancel);
    void loadCache();
    void saveCacheLocked() const;
    void runScan(Scan& scan);
    juce::StringArray enumerate(const juce::String& format, const ScanOptions& options);

    juce::File cacheFile;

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
