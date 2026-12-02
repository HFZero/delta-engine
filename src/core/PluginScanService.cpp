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
                                  { "exitCode", r.exitCode }, { "message", r.message },
                                  { "cached", r.fromCache } });
}

/** Last line of the scanner's output that is a JSON object with an "ok" field (plugins may print noise). */
var parseScannerOutput(const std::string& out)
{
    const auto lines = juce::StringArray::fromLines(String::fromUTF8(out.c_str(), static_cast<int>(out.size())));
    for (int i = lines.size(); --i >= 0;)
    {
        const auto line = lines[i].trim();
        if (!line.startsWithChar('{'))
            continue;
        const var parsed = juce::JSON::parse(line);
        if (parsed.isObject() && parsed.hasProperty("ok"))
            return parsed;
    }
    return {};
}

struct ReaderState
{
    std::mutex m;
    std::string out;
    std::atomic<bool> eof { false };
};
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
}

PluginScanService::~PluginScanService()
{
    shuttingDown = true;
    std::map<String, std::unique_ptr<Scan>> toJoin;
    {
        std::lock_guard<std::mutex> lock(scansMutex);
        toJoin.swap(scans);
    }
    for (auto& [id, s] : toJoin)
        if (s->worker.joinable())
            s->worker.join();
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
                                   { "reason", r.reason }, { "exitCode", r.exitCode }, { "message", r.message },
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

    auto proc = std::make_shared<juce::ChildProcess>();
    const juce::StringArray args { exe.getFullPathName(), "--format", format, "--file", file,
                                 "--priority", backgroundPriority ? "background" : "normal" };
    if (!proc->start(args, juce::ChildProcess::wantStdOut))
    {
        r.message = "cannot start scanner " + exe.getFullPathName();
        return r;
    }

    // Reader thread: a blocking read cannot be given a timeout. After a kill it ends when the pipe closes
    // (it is detached and owns the process object, so it may outlive this call if a grandchild holds the pipe).
    auto state = std::make_shared<ReaderState>();
    std::thread([proc, state] {
        char buf[4096];
        for (;;)
        {
            const int n = proc->readProcessOutput(buf, sizeof(buf));
            if (n <= 0)
                break;
            std::lock_guard<std::mutex> lock(state->m);
            if (state->out.size() < maxScannerOutput)
                state->out.append(buf, static_cast<size_t>(n));
        }
        state->eof = true;
    }).detach();

    const auto t0 = juce::Time::getMillisecondCounter();
    bool timedOut = false, cancelled = false;
    while (proc->isRunning())
    {
        if ((cancel != nullptr && cancel->load()) || shuttingDown.load())
        {
            cancelled = true;
            proc->kill();
            break;
        }
        if (static_cast<int>(juce::Time::getMillisecondCounter() - t0) >= timeoutMs)
        {
            timedOut = true;
            proc->kill();
            break;
        }
        juce::Thread::sleep(5);
    }
    proc->waitForProcessToFinish(2000); // reaps the child
    const int exitCode = static_cast<int>(proc->getExitCode());

    if (cancelled)
    {
        r.message = "scan cancelled";
        return r;
    }
    if (timedOut)
    {
        r.cacheable = true;
        r.status = FileScanResult::Status::blocked;
        r.reason = "timeout";
        r.message = "scanner did not finish within " + String(timeoutMs) + " ms and was killed";
        return r;
    }

    for (int i = 0; i < 400 && !state->eof.load(); ++i) // child gone: drain what is left in the pipe
        juce::Thread::sleep(5);
    std::string out;
    {
        std::lock_guard<std::mutex> lock(state->m);
        out = state->out;
    }

    const var parsed = parseScannerOutput(out);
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

    // No result line: the scanner died. Exit code 0 here means it was killed by a signal (JUCE reports 0).
    r.cacheable = true;
    r.status = FileScanResult::Status::blocked;
    r.exitCode = exitCode;
    if (exitCode == 0 || exitCode >= 128)
    {
        r.reason = "crash";
        r.message = "scanner crashed or died without a result (exit code " + String(exitCode) + ")";
    }
    else
    {
        r.reason = "exit";
        r.message = "scanner exited with code " + String(exitCode) + " without a result";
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

    // 2. one scanner process per candidate
    for (auto& [format, file] : jobs)
    {
        if (shuttingDown.load())
            break;
        {
            std::lock_guard<std::mutex> lock(scan.m);
            scan.current = file;
        }
        const auto r = scanFile(format, file, scan.options.timeoutMs, scan.options.rescanBlocked, &shuttingDown,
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
