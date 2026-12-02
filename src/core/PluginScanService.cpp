#include "PluginScanService.h"
#include "Protocol.h"
#include <algorithm>
#include <chrono>

namespace delta
{

using juce::String;
using juce::var;

namespace
{
constexpr size_t maxScannerOutput = 4 * 1024 * 1024;
constexpr int maxKeptScans = 16;

juce::int64 modTimeOf(const String& path)
{
    const juce::File f(path);
    return f.exists() ? f.getLastModificationTime().toMilliseconds() : 0;
}

var toVar(const FileScanResult& r, const String& format, const String& file)
{
    return protocol::makeObject({ { "format", format }, { "file", file }, { "reason", r.reason },
                                  { "exitCode", r.exitCode }, { "signal", r.signal }, { "message", r.message },
                                  { "cached", r.fromCache } });
}

/** A JSON object line with an "ok" field (nothing else a plugin may print is one). */
var parseResultLine(const std::string& line)
{
    const auto text = String::fromUTF8(line.c_str(), static_cast<int>(line.size())).trim();
    if (!text.startsWithChar('{'))
        return {};
    const var parsed = juce::JSON::parse(text);
    return parsed.isObject() && parsed.hasProperty("ok") ? parsed : var();
}

constexpr int reaperPeriodMs = 500;
} // namespace

struct PluginScanService::Scan
{
    String id;
    ScanOptions options;
    std::thread worker;
    mutable std::mutex m;
    String state = "running"; // running | done
    int done = 0, total = 0;
    String current;
    juce::Array<var> plugins, blocked, errors;
    juce::int64 startedMs = 0, finishedMs = 0;
    std::uint64_t overrunsAtStart = 0, overrunsAtEnd = 0;
};

PluginScanService::PluginScanService(juce::File cache, juce::File scanner)
    : cacheFile(std::move(cache)), scannerExe(std::move(scanner))
{
    juce::addDefaultFormatsToManager(formats);
    loadCache();
    reaper = std::thread([this] { reaperLoop(); });
}

PluginScanService::~PluginScanService()
{
    shuttingDown = true;
    {
        std::lock_guard<std::mutex> lock(reaperMutex);
        reaperStop = true;
    }
    reaperCv.notify_all();
    if (reaper.joinable())
        reaper.join();

    std::map<String, std::unique_ptr<Scan>> toJoin;
    {
        std::lock_guard<std::mutex> lock(scansMutex);
        toJoin.swap(scans);
    }
    for (auto& [id, s] : toJoin)
        if (s->worker.joinable())
            s->worker.join();

    std::lock_guard<std::mutex> serial(scannerMutex);
    session = {}; // SIGKILLs a scanner that is still running, and reaps it
}

void PluginScanService::reaperLoop()
{
    std::unique_lock<std::mutex> lock(reaperMutex);
    while (!reaperCv.wait_for(lock, std::chrono::milliseconds(reaperPeriodMs), [this] { return reaperStop; }))
    {
        lock.unlock();
        reapExitedScanner();
        lock.lock();
    }
}

void PluginScanService::reapExitedScanner()
{
    std::unique_lock<std::mutex> serial(scannerMutex, std::try_to_lock);
    if (!serial.owns_lock() || session.proc == nullptr)
        return; // a request is using the scanner; it reaps the process itself
    if (!session.proc->isRunning()) // waitpid(WNOHANG) reaps it; still running = left alone
        session = {};
}

juce::File PluginScanService::locateScanner(const String& overridePath)
{
    if (overridePath.isNotEmpty())
        return juce::File::getCurrentWorkingDirectory().getChildFile(overridePath);

    const auto exe = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    const auto next = exe.getSiblingFile("delta-engine-scan");
    if (next.existsAsFile())
        return next;
    // build tree: <build>/delta-engine_artefacts/<cfg>/delta-engine -> <build>/delta-engine-scan_artefacts/<cfg>/
    const auto artefact = exe.getParentDirectory().getParentDirectory().getParentDirectory()
                              .getChildFile("delta-engine-scan_artefacts")
                              .getChildFile(exe.getParentDirectory().getFileName())
                              .getChildFile("delta-engine-scan");
    return artefact.existsAsFile() ? artefact : next;
}

void PluginScanService::setScanner(juce::File f)
{
    std::lock_guard<std::mutex> lock(cacheMutex);
    scannerExe = std::move(f);
}

juce::File PluginScanService::scanner() const
{
    std::lock_guard<std::mutex> lock(cacheMutex);
    return scannerExe;
}

bool PluginScanService::toDescription(const String& xml, juce::PluginDescription& out)
{
    if (auto doc = juce::XmlDocument::parse(xml))
        return out.loadFromXml(*doc);
    return false;
}

// ---- cache -----------------------------------------------------------------------------
void PluginScanService::loadCache()
{
    std::lock_guard<std::mutex> lock(cacheMutex);
    cache.clear();
    cacheFileMtime = cacheFile.existsAsFile() ? cacheFile.getLastModificationTime().toMilliseconds() : 0;
    if (!cacheFile.existsAsFile())
        return;
    const var root = juce::JSON::parse(cacheFile.loadFileAsString());
    const var entries = root["entries"];
    auto* obj = entries.getDynamicObject();
    if (obj == nullptr)
        return;
    for (auto& nv : obj->getProperties())
    {
        const var& e = nv.value;
        CacheEntry ce;
        ce.mtime = static_cast<juce::int64>(e["mtime"]);
        const auto status = e["status"].toString();
        auto& r = ce.result;
        r.status = status == "ok" ? FileScanResult::Status::ok
                 : status == "blocked" ? FileScanResult::Status::blocked : FileScanResult::Status::error;
        r.reason = e["reason"].toString();
        r.exitCode = static_cast<int>(e["exitCode"]);
        r.signal = static_cast<int>(e["signal"]);
        r.message = e["message"].toString();
        if (auto* arr = e["plugins"].getArray())
            for (auto& p : *arr)
                r.plugins.push_back({ p["ref"], p["xml"].toString() });
        cache[nv.name.toString()] = std::move(ce);
    }
}

void PluginScanService::saveCacheLocked() const
{
    auto* entries = new juce::DynamicObject();
    for (auto& [key, ce] : cache)
    {
        const auto& r = ce.result;
        juce::Array<var> plugins;
        for (auto& p : r.plugins)
            plugins.add(protocol::makeObject({ { "ref", p.ref }, { "xml", p.xml } }));
        entries->setProperty(juce::Identifier(key),
            protocol::makeObject({ { "mtime", ce.mtime },
                                   { "status", r.status == FileScanResult::Status::ok ? "ok"
                                             : r.status == FileScanResult::Status::blocked ? "blocked" : "error" },
                                   { "reason", r.reason }, { "exitCode", r.exitCode }, { "signal", r.signal }, { "message", r.message },
                                   { "plugins", var(plugins) } }));
    }
    const auto text = juce::JSON::toString(protocol::makeObject({ { "version", 1 }, { "entries", var(entries) } }));
    cacheFile.getParentDirectory().createDirectory();
    juce::TemporaryFile tmp(cacheFile);
    if (tmp.getFile().replaceWithText(text, false, false, "\n"))
        tmp.overwriteTargetFileWithTemporary();
    cacheFileMtime = cacheFile.existsAsFile() ? cacheFile.getLastModificationTime().toMilliseconds() : 0;
}

void PluginScanService::refreshCacheIfChanged()
{
    const auto now = cacheFile.existsAsFile() ? cacheFile.getLastModificationTime().toMilliseconds() : 0;
    bool changed;
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        changed = now != cacheFileMtime;
    }
    if (changed)
        loadCache(); // missing file => empty cache
}

void PluginScanService::setOverrunProbe(std::function<std::uint64_t()> probe)
{
    std::lock_guard<std::mutex> lock(cacheMutex);
    overrunProbe = std::move(probe);
}

// ---- one file ----------------------------------------------------------------------------
FileScanResult PluginScanService::scanFile(const String& format, const String& file, int timeoutMs,
                                           bool rescanBlocked, const std::atomic<bool>* cancel,
                                           bool backgroundPriority)
{
    refreshCacheIfChanged();
    if (format == "VST3" && !juce::File(file).exists())
    {
        FileScanResult r;
        r.message = "no plugin found at '" + file + "' (" + format + ")";
        r.cacheable = false;
        return r;
    }

    const auto key = format + "|" + file;
    const auto mtime = modTimeOf(file);
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        auto it = cache.find(key);
        if (it != cache.end() && it->second.mtime == mtime
            && !(rescanBlocked && it->second.result.status == FileScanResult::Status::blocked))
        {
            auto r = it->second.result;
            r.fromCache = true;
            return r;
        }
    }

    auto r = runScanner(format, file, timeoutMs, cancel, backgroundPriority);
    if (r.cacheable)
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        cache[key] = { mtime, r };
        saveCacheLocked();
    }
    return r;
}

bool PluginScanService::scannerAlive()
{
    std::lock_guard<std::mutex> serial(scannerMutex);
    return session.proc != nullptr && session.proc->isRunning();
}

pid_t PluginScanService::scannerPid()
{
    std::lock_guard<std::mutex> serial(scannerMutex);
    return session.proc != nullptr ? session.proc->processId() : 0;
}

bool PluginScanService::ensureSession(bool background, String& error)
{
    if (session.proc != nullptr && (session.background != background || !session.proc->isRunning()))
        session = {}; // the destructor kills and reaps what is left
    if (session.proc != nullptr)
        return true;
    const auto exe = scanner();
    std::string err;
    session.proc = SpawnedProcess::start({ exe.getFullPathName().toStdString(), "--serve", "--priority",
                                           background ? "background" : "normal", "--idle-timeout-ms",
                                           std::to_string(scannerIdleTimeoutMs.load()) }, err);
    session.background = background;
    session.buffer.clear();
    if (session.proc == nullptr)
        error = "cannot start scanner " + exe.getFullPathName() + ": " + String(err);
    return session.proc != nullptr;
}

int resolveScanTimeout(int defaultMs, const std::vector<TimeoutOverride>& overrides, const String& format,
                       const String& file)
{
    for (auto& o : overrides)
        if ((o.format.isEmpty() || o.format.equalsIgnoreCase(format))
            && (o.pathContains.isEmpty() || file.contains(o.pathContains)))
            return o.timeoutMs;
    return defaultMs;
}

FileScanResult PluginScanService::runScanner(const String& format, const String& file, int timeoutMs,
                                             const std::atomic<bool>* cancel, bool backgroundPriority)
{
    std::lock_guard<std::mutex> serial(scannerMutex); // never more than one scanner child at a time
    FileScanResult r;
    r.cacheable = false; // only conclusive outcomes are cached

    const auto exe = scanner();
    if (!exe.existsAsFile())
    {
        r.message = "scanner executable not found: " + exe.getFullPathName() + " (see --scanner)";
        return r;
    }

    const auto request = juce::JSON::toString(protocol::makeObject({ { "format", format }, { "file", file } }), true)
                             .toStdString() + "\n";

    for (int attempt = 0; attempt < 2; ++attempt)
    {
        // A scanner that was already running may have exited by itself (idle timeout) just before this request;
        // that single case is retried once on a fresh process and is not a crash of this file.
        const bool reused = session.proc != nullptr && session.proc->isRunning() && session.background == backgroundPriority;
        if (!ensureSession(backgroundPriority, r.message))
            return r;
        session.buffer.clear();

        if (!session.proc->write(request))
        {
            session = {};
            if (reused && attempt == 0)
                continue;
            r.message = "cannot send a request to the scanner";
            return r;
        }

        const auto t0 = juce::Time::getMillisecondCounter();
        var parsed;
        bool eof = false;
        std::string chunk;
        while (!parsed.isObject() && !eof)
        {
            if ((cancel != nullptr && cancel->load()) || shuttingDown.load())
            {
                session = {};
                r.message = "scan cancelled";
                return r;
            }
            const int elapsed = static_cast<int>(juce::Time::getMillisecondCounter() - t0);
            if (elapsed >= timeoutMs)
            {
                session = {}; // SIGKILL + reap; the next file gets a fresh scanner
                r.cacheable = true;
                r.status = FileScanResult::Status::blocked;
                r.reason = "timeout";
                r.message = "scanner did not finish within " + String(timeoutMs) + " ms and was killed";
                return r;
            }
            chunk.clear();
            const auto rr = session.proc->read(chunk, std::min(50, timeoutMs - elapsed));
            if (rr == SpawnedProcess::ReadResult::eof)
                eof = true;
            if (rr == SpawnedProcess::ReadResult::data && session.buffer.size() < maxScannerOutput)
                session.buffer += chunk;
            for (auto nl = session.buffer.find('\n'); nl != std::string::npos && !parsed.isObject();
                 nl = session.buffer.find('\n'))
            {
                parsed = parseResultLine(session.buffer.substr(0, nl));
                session.buffer.erase(0, nl + 1);
            }
        }

        if (parsed.isObject())
        {
            r.cacheable = true;
            if (static_cast<bool>(parsed["ok"]))
            {
                r.status = FileScanResult::Status::ok;
                if (auto* arr = parsed["plugins"].getArray())
                    for (auto& p : *arr)
                    {
                        ScannedPlugin sp;
                        sp.xml = p["xml"].toString();
                        auto* o = new juce::DynamicObject();
                        for (const char* k : { "format", "fileOrIdentifier", "name", "manufacturer", "uid" })
                            o->setProperty(k, p[k]);
                        sp.ref = var(o);
                        r.plugins.push_back(std::move(sp));
                    }
            }
            else
            {
                r.status = FileScanResult::Status::error;
                r.message = parsed["error"].toString();
            }
            return r;
        }

        // EOF without a result line: the scanner died. waitpid tells how.
        const auto status = session.proc->wait(2000);
        session = {};
        if (status && !status->signaled && status->code == 0 && reused && attempt == 0)
            continue; // clean exit of an idle scanner, see above
        r.cacheable = true;
        r.status = FileScanResult::Status::blocked;
        if (status && status->signaled)
        {
            r.reason = "crash";
            r.signal = status->signal;
            r.message = "scanner was killed by signal " + String(status->signal) + " without a result";
        }
        else
        {
            r.reason = "exit";
            r.exitCode = status ? status->code : -1;
            r.message = "scanner exited with code " + String(r.exitCode) + " without a result";
        }
        return r;
    }
    return r;
}

// ---- background scans ---------------------------------------------------------------------
juce::StringArray PluginScanService::enumerate(const String& name, const ScanOptions& options)
{
    std::lock_guard<std::mutex> lock(enumerateMutex);
    juce::StringArray identifiers;

    juce::AudioPluginFormat* format = nullptr;
    for (int i = 0; i < formats.getNumFormats(); ++i)
        if (formats.getFormat(i)->getName().equalsIgnoreCase(name))
            format = formats.getFormat(i);
    if (format == nullptr || !format->canScanForPlugins())
        return identifiers;

    if (!options.pathsGiven)
        identifiers = format->searchPathsForPlugins(format->getDefaultLocationsToSearch(), true, false);
    else
        for (auto& p : options.paths)
        {
            if (format->fileMightContainThisPluginType(p))
            {
                identifiers.add(p);
                continue;
            }
            const juce::File dir(p);
            if (!dir.isDirectory())
                continue;
            if (name == "AudioUnit")
            {
                // AudioUnit's own folder search ignores the folder and enumerates every system AU;
                // look for bundles in the given folder ourselves.
                juce::Array<juce::File> bundles;
                dir.findChildFiles(bundles, juce::File::findFilesAndDirectories, true, "*.component");
                for (auto& b : bundles)
                    identifiers.add(b.getFullPathName());
            }
            else
                identifiers.addArray(format->searchPathsForPlugins(juce::FileSearchPath(p), true, false));
        }
    identifiers.removeDuplicates(false);
    return identifiers;
}

void PluginScanService::runScan(Scan& scan)
{
    // 1. enumerate candidates (file system only; nothing is loaded)
    std::vector<std::pair<String, String>> jobs;
    for (auto& f : scan.options.formats)
        for (auto& id : enumerate(f, scan.options))
            jobs.emplace_back(f, id);
    {
        std::lock_guard<std::mutex> lock(scan.m);
        scan.total = static_cast<int>(jobs.size());
        scan.plugins.add(internalPluginVar());
        if (overrunProbe)
            scan.overrunsAtStart = scan.overrunsAtEnd = overrunProbe();
    }

    // 2. candidates go one by one to the long-lived scanner process (restarted after a timeout or crash)
    for (auto& [format, file] : jobs)
    {
        if (shuttingDown.load())
            break;
        {
            std::lock_guard<std::mutex> lock(scan.m);
            scan.current = file;
        }
        const auto r = scanFile(format, file,
                                  resolveScanTimeout(scan.options.timeoutMs, scan.options.timeoutOverrides, format, file),
                                  scan.options.rescanBlocked, &shuttingDown,
                                  scan.options.backgroundPriority);

        std::unique_lock<std::mutex> lock(scan.m);
        if (r.status == FileScanResult::Status::ok)
            for (auto& p : r.plugins)
                scan.plugins.add(p.ref);
        else if (r.status == FileScanResult::Status::blocked)
            scan.blocked.add(toVar(r, format, file));
        else
            scan.errors.add(toVar(r, format, file));
        ++scan.done;
        if (overrunProbe)
            scan.overrunsAtEnd = overrunProbe();
        const bool ranScanner = !r.fromCache;
        lock.unlock();
        for (int waited = 0; ranScanner && waited < scan.options.pauseMs && !shuttingDown.load(); waited += 10)
            juce::Thread::sleep(std::min(10, scan.options.pauseMs - waited));
    }

    std::lock_guard<std::mutex> lock(scan.m);
    scan.current = {};
    scan.finishedMs = juce::Time::currentTimeMillis();
    if (overrunProbe)
        scan.overrunsAtEnd = overrunProbe();
    scan.state = "done";
}

String PluginScanService::startScan(const ScanOptions& options)
{
    std::lock_guard<std::mutex> lock(scansMutex);

    // forget the oldest finished scans
    while (static_cast<int>(scans.size()) >= maxKeptScans)
    {
        auto oldest = scans.end();
        for (auto it = scans.begin(); it != scans.end(); ++it)
        {
            std::lock_guard<std::mutex> l(it->second->m);
            if (it->second->state == "done" && (oldest == scans.end() || it->second->startedMs < oldest->second->startedMs))
                oldest = it;
        }
        if (oldest == scans.end())
            break;
        if (oldest->second->worker.joinable())
            oldest->second->worker.join();
        scans.erase(oldest);
    }

    auto scan = std::make_unique<Scan>();
    scan->id = "scan-" + String(nextScanId++);
    scan->options = options;
    scan->startedMs = juce::Time::currentTimeMillis();
    auto* raw = scan.get();
    const auto id = scan->id;
    scans[id] = std::move(scan);
    raw->worker = std::thread([this, raw] { runScan(*raw); });
    return id;
}

bool PluginScanService::status(const String& scanId, var& out) const
{
    std::lock_guard<std::mutex> lock(scansMutex);
    auto it = scans.find(scanId);
    if (it == scans.end())
        return false;
    const auto& s = *it->second;
    std::lock_guard<std::mutex> l(s.m);
    const auto end = s.state == "done" ? s.finishedMs : juce::Time::currentTimeMillis();
    out = protocol::makeObject({
        { "scanId", s.id }, { "state", s.state },
        { "progress", protocol::makeObject({ { "done", s.done }, { "total", s.total }, { "current", s.current } }) },
        { "foundCount", s.plugins.size() }, { "blockedCount", s.blocked.size() },
        { "plugins", var(s.plugins) }, { "blocked", var(s.blocked) }, { "errors", var(s.errors) },
        { "elapsedMs", static_cast<juce::int64>(end - s.startedMs) },
        { "callbackOverruns", static_cast<juce::int64>(s.overrunsAtEnd - s.overrunsAtStart) } });
    return true;
}

bool PluginScanService::wait(const String& scanId, int timeoutMs) const
{
    const auto t0 = juce::Time::getMillisecondCounter();
    for (;;)
    {
        {
            std::lock_guard<std::mutex> lock(scansMutex);
            auto it = scans.find(scanId);
            if (it == scans.end())
                return false;
            std::lock_guard<std::mutex> l(it->second->m);
            if (it->second->state == "done")
                return true;
        }
        if (static_cast<int>(juce::Time::getMillisecondCounter() - t0) >= timeoutMs)
            return false;
        juce::Thread::sleep(10);
    }
}

} // namespace delta
