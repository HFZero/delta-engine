#include "Controller.h"
#include <algorithm>
#include <exception>
#include "SamplerProcessor.h"
#include "TestSineProcessor.h"
#include <chrono>
#include <limits>

namespace delta
{

using juce::String;
using juce::var;
namespace pr = protocol;

Controller::Controller(Engine& e, StateStore& s, PluginLoader& l, PluginScanService& sc,
                       MainThreadRunner r, IWindowHost* w)
    : engine(e), store(s), loader(l), scanner(sc), runner(std::move(r)), windows(w)
{
    scanner.setOverrunProbe([this] { return engine.callbackOverrunCount(); });
    paramThread = std::thread([this] {
        std::unique_lock<std::mutex> lock(paramWakeMutex);
        while (!paramStop)
        {
            if (paramWake.wait_for(lock, std::chrono::milliseconds(20), [this] { return paramStop; }))
                break;
            lock.unlock();
            flushParamEvents(); // <= 50 Hz per parameter
            lock.lock();
        }
    });
    if (windows != nullptr)
        windows->setListener([this](const WindowEvent& ev) {
            if (hub != nullptr)
                hub->windowEvent(ev);
        });
}

void addGeometry(var& obj, const WindowGeometry& g)
{
    auto* o = obj.getDynamicObject();
    o->setProperty("x", g.x);
    o->setProperty("y", g.y);
    o->setProperty("width", g.width);
    o->setProperty("height", g.height);
    o->setProperty("screen", pr::makeObject({ { "x", g.screen.x }, { "y", g.screen.y },
                                              { "width", g.screen.width }, { "height", g.screen.height } }));
}

Controller::~Controller()
{
    try
    {
        std::lock_guard<std::mutex> lock(captureMutex);
        bool was = false;
        stopCaptureLocked(was);
    }
    catch (const pr::ProtocolError&) {} // audio thread stuck: the session was leaked, nothing else to do
    {
        std::lock_guard<std::mutex> lock(paramWakeMutex);
        paramStop = true;
    }
    paramWake.notify_all();
    paramThread.join();
    if (windows != nullptr)
        windows->setListener({});
}

void Controller::setOnTop(const String& token, bool onTop)
{
    std::lock_guard<std::mutex> lock(mutex);
    if (auto* e = findLocked(token))
        e->onTop = onTop;
}

std::optional<PluginRef> Controller::loadedPlugin(const String& token) const
{
    std::lock_guard<std::mutex> lock(mutex);
    auto it = entries.find(token);
    if (it == entries.end())
        return std::nullopt;
    return it->second.plugin;
}

std::optional<int> Controller::slotOf(const String& token) const
{
    std::lock_guard<std::mutex> lock(mutex);
    auto it = entries.find(token);
    if (it == entries.end())
        return std::nullopt;
    return it->second.slot;
}

void Controller::setDeviceInfo(const DeviceInfo& info)
{
    std::lock_guard<std::mutex> lock(mutex);
    device = info;
}

void Controller::setEventHub(EventHub* h)
{
    hub = h;
    if (hub != nullptr)
        hub->setInstrumentSource([this] { return instrumentTokens(); });
}

var Controller::instrumentTokens() const
{
    juce::Array<var> items;
    std::lock_guard<std::mutex> lock(mutex);
    for (auto& [token, e] : entries)
        items.add(pr::makeObject({ { "token", token }, { "name", e.plugin.name }, { "format", e.plugin.format } }));
    return var(items);
}

void Controller::runOnMain(const std::function<void()>& fn)
{
    std::exception_ptr ex;
    runner([&] {
        try { fn(); }
        catch (...) { ex = std::current_exception(); }
    });
    if (ex)
        std::rethrow_exception(ex);
}

template <class F>
auto Controller::onMain(F&& f)
{
    using R = decltype(f());
    std::optional<R> result;
    runOnMain([&] { result.emplace(f()); });
    return std::move(*result);
}

Controller::Entry* Controller::findLocked(const String& token)
{
    auto it = entries.find(token);
    return it == entries.end() ? nullptr : &it->second;
}

Controller::Entry Controller::requireEntry(const String& token) const
{
    std::lock_guard<std::mutex> lock(mutex);
    auto it = entries.find(token);
    if (it == entries.end())
        pr::fail(pr::err::notLoaded, "no instrument loaded for token '" + token + "'");
    return it->second;
}

// ---- status / scan / list ------------------------------------------------------------
var Controller::status()
{
    DeviceInfo dev;
    juce::Array<var> tokens;
    {
        std::lock_guard<std::mutex> lock(mutex);
        dev = device;
        for (auto& [token, e] : entries)
            tokens.add(token);
    }
    const auto a = engine.anchor();
    return pr::makeObject({
        { "engine", "delta-engine" },
        { "protocol", 0 },
        { "sampleRate", engine.sampleRate() },
        { "blockSize", dev.blockSize > 0 ? dev.blockSize : engine.maxBlockSize() },
        { "deviceName", dev.name },
        { "outputLatencySamples", dev.outputLatencySamples },
        { "running", engine.isRunning() },
        { "capturing", capturing.load() },
        { "backgroundCapturing", bgCapturing.load() },
        { "cpuLoad", static_cast<double>(engine.cpuLoad()) },
        { "anchor", pr::makeObject({ { "host_ns", static_cast<juce::int64>(a.hostNs) }, { "position", static_cast<juce::int64>(a.position) },
                                     { "sample_rate", a.sampleRate }, { "speed", a.speed } }) },
        { "hostNowNs", static_cast<juce::int64>(Engine::hostNowNs()) },
        { "tokens", var(tokens) },
        { "sleep", sleepSummary() },
        { "render", renderSummary() },
        { "counters", pr::makeObject({
              { "fifoOverflow", static_cast<juce::int64>(engine.fifoOverflowCount()) },
              { "pendingOverflow", static_cast<juce::int64>(engine.pendingOverflowCount()) },
              { "staleEvents", static_cast<juce::int64>(engine.staleEventCount()) },
              { "paramEventsStale", static_cast<juce::int64>(engine.paramEventsStaleCount()) },
              { "lateEvents", static_cast<juce::int64>(engine.lateEventCount()) },
              { "callbackOverruns", static_cast<juce::int64>(engine.callbackOverrunCount()) },
              { "nonFiniteInstrumentBlocks", static_cast<juce::int64>(engine.nonFiniteInstrumentBlockCount()) },
              { "nonFiniteAcousticsBlocks", static_cast<juce::int64>(engine.nonFiniteAcousticsBlockCount()) },
              { "nonFiniteMasterSamples", static_cast<juce::int64>(engine.master().nonFiniteSampleCount()) } }) } });
}

var Controller::sleepSummary() const
{
    const auto c = engine.sleepConfig();
    return pr::makeObject({ { "enabled", c.enabled },
                            { "thresholdDb", static_cast<double>(c.thresholdDb) },
                            { "holdMs", c.holdMs },
                            { "sleeping", engine.sleepingCount() },
                            { "instruments", engine.liveCount() },
                            { "sleeps", static_cast<juce::int64>(engine.sleepCount()) },
                            { "wakes", static_cast<juce::int64>(engine.wakeCount()) } });
}

var Controller::trimSet(const String& token, const var& params)
{
    const auto db = pr::optNumber(params, "db");
    if (!db)
        pr::fail(pr::err::missingField, "missing field 'db'");
    if (!(*db >= -24.0 && *db <= 12.0))
        pr::fail(pr::err::invalidField, "'db' must be in -24..12");
    std::lock_guard<std::mutex> lock(mutex);
    auto it = entries.find(token);
    if (it == entries.end() || it->second.instrument == nullptr)
        pr::fail(pr::err::notLoaded, "no instrument loaded for token '" + token + "'");
    it->second.instrument->setTrimDb(static_cast<float>(*db));
    return pr::makeObject({ { "token", token }, { "db", it->second.instrument->trimDb() } });
}

var Controller::outputSet(const String& token, const var& params)
{
    const auto pair = pr::optInt(params, "pair", 1, 16);
    const auto width = pr::optNumber(params, "width");
    if (!pair && !width)
        pr::fail(pr::err::missingField, "give 'pair' (1..16) and / or 'width' (0..2)");
    if (width && !(*width >= 0.0 && *width <= 2.0))
        pr::fail(pr::err::invalidField, "'width' must be in 0..2");
    std::lock_guard<std::mutex> lock(mutex);
    auto it = entries.find(token);
    if (it == entries.end() || it->second.instrument == nullptr)
        pr::fail(pr::err::notLoaded, "no instrument loaded for token '" + token + "'");
    auto& inst = *it->second.instrument;
    if (pair)
        inst.setOutputPair(static_cast<int>(*pair));
    if (width)
        inst.setWidth(static_cast<float>(*width));
    const int sel = inst.selectedChannel();
    return pr::makeObject({ { "token", token }, { "pair", inst.outputPair() }, { "width", static_cast<double>(inst.width()) },
                            { "active", sel > 0 ? sel / 2 + 1 : 1 } });
}

var Controller::ccDropSet(const String& token, const var& controllers)
{
    if (!controllers.isArray())
        pr::fail(controllers.isVoid() ? pr::err::missingField : pr::err::invalidField, "'controllers' must be an array");
    const auto entry = requireEntry(token);
    std::uint64_t lo = 0, hi = 0;
    juce::Array<var> list;
    for (const auto& c : *controllers.getArray())
    {
        if (!c.isInt() && !c.isInt64())
            pr::fail(pr::err::invalidField, "controllers must be integers 0-127");
        const int n = static_cast<int>(c);
        if (n < 0 || n > 127)
            pr::fail(pr::err::invalidField, "controllers must be integers 0-127");
        (n < 64 ? lo : hi) |= (std::uint64_t { 1 } << (n & 63));
    }
    engine.setCcDrop(entry.slot, lo, hi);
    for (int n = 0; n < 128; ++n)
        if ((((n < 64 ? lo : hi) >> (n & 63)) & 1u) != 0)
            list.add(n);
    return pr::makeObject({ { "token", token }, { "controllers", var(list) }, { "dropped", static_cast<juce::int64>(engine.ccDroppedCount()) } });
}

var Controller::cost()
{
    juce::Array<var> list;
    DeviceInfo dev;
    {
        std::lock_guard<std::mutex> lock(mutex);
        dev = device;
        for (auto& [token, e] : entries)
            if (e.instrument != nullptr)
                list.add(pr::makeObject({ { "token", token }, { "costNs", static_cast<double>(e.instrument->renderCost()) } }));
    }
    const int block = dev.blockSize > 0 ? dev.blockSize : engine.maxBlockSize();
    return pr::makeObject({ { "position", static_cast<juce::int64>(engine.position()) },
                            { "sampleRate", engine.sampleRate() },
                            { "blockSize", block },
                            { "threads", engine.renderThreads() },
                            { "instruments", var(list) } });
}

var Controller::renderSummary()
{
    auto& pool = engine.renderThreadPool();
    return pr::makeObject({ { "threads", engine.renderThreads() },
                            { "parallelRuns", static_cast<juce::int64>(pool.parallelRuns()) },
                            { "jobsOnWorkers", static_cast<juce::int64>(pool.jobsOnWorkers()) },
                            { "worstWaitUs", static_cast<double>(pool.takeWorstWaitNs()) / 1000.0 },
                            { "workgroupWorkers", pool.workersInWorkgroup() } });
}

var Controller::renderThreadsSet(const var& params)
{
    const auto t = pr::optInt(params, "threads", 1, RenderPool::maxThreads);
    if (!t)
        pr::fail(pr::err::missingField, "missing field 'threads'");
    engine.setRenderThreads(static_cast<int>(*t));
    return renderSummary();
}

var Controller::audioRestart()
{
    if (!deviceRestarter)
        pr::fail(pr::err::internal, "no audio device to restart (running with --no-audio)");
    bool ok = false;
    runOnMain([&] { ok = deviceRestarter(); });
    if (!ok)
        pr::fail(pr::err::internal, "the audio device could not be restarted");
    return renderSummary();
}

var Controller::settingsGet()
{
    const auto saved = settingsHooks.file != juce::File() ? EngineSettings::load(settingsHooks.file) : EngineSettings {};
    auto* o = new juce::DynamicObject();
    o->setProperty("bufferSize", engine.maxBlockSize());
    o->setProperty("renderThreads", engine.renderThreads());
    juce::Array<juce::var> avail;
    if (settingsHooks.availableBuffers)
        for (const int b : settingsHooks.availableBuffers())
            avail.add(b);
    o->setProperty("availableBufferSizes", avail);
    auto* s = new juce::DynamicObject();
    if (saved.bufferSize)
        s->setProperty("bufferSize", *saved.bufferSize);
    if (saved.renderThreads)
        s->setProperty("renderThreads", *saved.renderThreads);
    o->setProperty("saved", juce::var(s));
    o->setProperty("file", settingsHooks.file.getFullPathName());
    // true when the saved buffer differs from the running one: it applies at the next engine start
    o->setProperty("restartRequired", saved.bufferSize.has_value() && *saved.bufferSize != engine.maxBlockSize());
    return juce::var(o);
}

var Controller::settingsSet(const juce::var& params)
{
    const auto buf = pr::optInt(params, "bufferSize", 16, 4096);
    const auto thr = pr::optInt(params, "renderThreads", 1, RenderPool::maxThreads);
    if (!buf && !thr)
        pr::fail(pr::err::missingField, "give 'bufferSize' and/or 'renderThreads'");
    if (settingsHooks.file == juce::File())
        pr::fail(pr::err::internal, "engine settings are not available (no state directory)");
    auto saved = EngineSettings::load(settingsHooks.file);
    if (buf)
    {
        if (settingsHooks.availableBuffers)
        {
            const auto avail = settingsHooks.availableBuffers();
            if (!avail.empty() && std::find(avail.begin(), avail.end(), static_cast<int>(*buf)) == avail.end())
                pr::fail(pr::err::invalidField, "'bufferSize' is not offered by the audio device");
        }
        // A live device restart with real plugins loaded crashed Kontakt on the Mac (docs/MULTICORE_RENDER.md), so the
        // size is only applied at once when the caller asks for it explicitly ("live":true); by default it is saved and
        // takes effect at the next engine start.
        const bool live = pr::optBool(params, "live").value_or(false);
        if (live && static_cast<int>(*buf) != engine.maxBlockSize() && settingsHooks.applyBuffer)
        {
            juce::String err;
            runOnMain([&] { err = settingsHooks.applyBuffer(static_cast<int>(*buf)); });
            if (err.isNotEmpty())
                pr::fail(pr::err::internal, "cannot change the buffer size: " + err);
        }
        saved.bufferSize = static_cast<int>(*buf);
    }
    if (thr)
    {
        engine.setRenderThreads(static_cast<int>(*thr));
        saved.renderThreads = static_cast<int>(*thr);
    }
    if (const auto err = saved.save(settingsHooks.file); err.isNotEmpty())
        pr::fail(pr::err::internal, err);
    return settingsGet();
}

var Controller::sleepSet(const var& params)
{
    auto c = engine.sleepConfig();
    if (auto e = pr::optBool(params, "enabled"))
        c.enabled = *e;
    if (auto t = pr::optNumber(params, "thresholdDb"))
    {
        if (!(*t >= -200.0 && *t <= 0.0))
            pr::fail(pr::err::invalidField, "'thresholdDb' must be in -200..0");
        c.thresholdDb = static_cast<float>(*t);
    }
    if (auto h = pr::optInt(params, "holdMs", 0, 600000))
        c.holdMs = static_cast<int>(*h);
    engine.setSleepConfig(c);
    return sleepSummary();
}

var Controller::scan(const ScanOptions& options, bool wait, int waitTimeoutMs)
{
    const auto id = scanner.startScan(options);
    if (!wait)
        return pr::makeObject({ { "scanId", id } });
    scanner.wait(id, waitTimeoutMs); // on timeout the reply simply shows state "running"; the scan continues
    return scanStatus(id);
}

var Controller::scanStatus(const String& scanId)
{
    var out;
    if (!scanner.status(scanId, out))
        pr::fail(pr::err::invalidField, "unknown scanId '" + scanId + "'");
    return out;
}

static String blockedMessage(const String& file, const FileScanResult& r)
{
    return "plugin '" + file + "' is blocked (" + r.reason + "): " + r.message
           + "; retry with rescanBlocked";
}

var Controller::describe(const PluginRef& ref, int timeoutMs, bool rescanBlocked)
{
    if (ref.format == "internal")
    {
        if (ref.fileOrIdentifier == SamplerProcessor::identifier)
            return pr::makeObject({ { "plugins", var(juce::Array<var> { PluginRef { "internal", SamplerProcessor::identifier, "Delta Sampler", "DELTA",
                                                                                  SamplerProcessor::identifier }.toVar() }) } });
        if (ref.fileOrIdentifier != TestSineProcessor::identifier)
            pr::fail(pr::err::loadFailed, "unknown internal instrument '" + ref.fileOrIdentifier + "'");
        return pr::makeObject({ { "plugins", var(juce::Array<var> { internalPluginVar() }) } });
    }

    const auto r = scanner.scanFile(ref.format, ref.fileOrIdentifier, timeoutMs, rescanBlocked);
    if (r.status == FileScanResult::Status::blocked)
        pr::fail(pr::err::loadFailed, blockedMessage(ref.fileOrIdentifier, r));
    if (r.status == FileScanResult::Status::error || r.plugins.empty())
        pr::fail(pr::err::loadFailed, r.message.isNotEmpty() ? r.message
                                      : "no plugin found at '" + ref.fileOrIdentifier + "' (" + ref.format + ")");
    juce::Array<var> found;
    for (auto& p : r.plugins)
        found.add(p.ref);
    return pr::makeObject({ { "plugins", var(found) } });
}

std::optional<juce::PluginDescription> Controller::resolveDescription(const PluginRef& ref, int timeoutMs,
                                                                      bool rescanBlocked, bool allowInProcessDescribe,
                                                                      bool* describedInProcess)
{
    if (describedInProcess != nullptr)
        *describedInProcess = false;
    if (normaliseFormat(ref.format) == "internal")
        return std::nullopt;

    const auto format = normaliseFormat(ref.format);
    const auto r = scanner.scanFile(format, ref.fileOrIdentifier, timeoutMs, rescanBlocked);

    std::vector<juce::PluginDescription> descs;
    if (r.status == FileScanResult::Status::blocked && allowInProcessDescribe)
    {
        // The caller named the file explicitly and accepts the risk: describe it here, on the message thread
        // (it has a running event loop, which some plugins need while they instantiate). A hang hangs the engine.
        String error;
        const bool ok = onMain([&] { return loader.describeInProcess(format, ref.fileOrIdentifier, descs, error); });
        if (!ok)
            pr::fail(pr::err::loadFailed, blockedMessage(ref.fileOrIdentifier, r)
                                              + "; in-process describe failed too: " + error);
        if (describedInProcess != nullptr)
            *describedInProcess = true;
    }
    else
    {
        if (r.status == FileScanResult::Status::blocked)
            pr::fail(pr::err::loadFailed, blockedMessage(ref.fileOrIdentifier, r));
        if (r.status == FileScanResult::Status::error || r.plugins.empty())
            pr::fail(pr::err::loadFailed, r.message.isNotEmpty() ? r.message
                                          : "no plugin found at '" + ref.fileOrIdentifier + "' (" + format + ")");
        for (auto& p : r.plugins)
        {
            juce::PluginDescription d;
            if (PluginScanService::toDescription(p.xml, d))
                descs.push_back(d);
        }
    }
    if (descs.empty())
        pr::fail(pr::err::loadFailed, "scanner returned no usable plugin description for '" + ref.fileOrIdentifier + "'");

    const juce::PluginDescription* chosen = nullptr;
    if (ref.name.isNotEmpty())
        for (auto& d : descs)
            if (d.name == ref.name) { chosen = &d; break; }
    if (chosen == nullptr)
        for (auto& d : descs)
            if (d.isInstrument) { chosen = &d; break; }
    if (chosen == nullptr)
        chosen = &descs.front();
    return *chosen;
}

void Controller::rememberWindowPosition(const String& token)
{
    if (windows == nullptr)
        return;
    if (const auto pos = windows->lastTopLeft(token))
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (auto* e = findLocked(token))
            e->topLeft = pos;
    }
}

var Controller::list()
{
    juce::Array<var> items;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (auto& [token, e] : entries)
            items.add(pr::makeObject({ { "token", token }, { "plugin", e.plugin.toVar() },
                                       { "onTop", e.onTop }, { "loadedAt", e.loadedAt } }));
    }
    return pr::makeObject({ { "instruments", var(items) } });
}

// ---- load / unload -------------------------------------------------------------------
var Controller::doLoad(const String& token, PluginRef plugin, const juce::PluginDescription* desc,
                       bool describedInProcess)
{
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (findLocked(token) != nullptr)
            pr::fail(pr::err::alreadyLoaded, "token '" + token + "' is already loaded");
    }

    const auto t0 = juce::Time::getMillisecondCounterHiRes();

    String error;
    auto processor = loader.create(plugin, desc, engine.sampleRate(), engine.maxBlockSize(), error);
    if (processor == nullptr)
        pr::fail(pr::err::loadFailed, error);

    // Prepared here, on the message thread; the audio thread only ever sees a ready instrument.
    auto instrument = std::make_unique<Instrument>(std::move(processor), engine.sampleRate(), engine.maxBlockSize(), engine.auxOutputs());
    const auto attached = engine.attach(std::move(instrument));
    if (attached.slot < 0)
        pr::fail(pr::err::tooManyInstruments, "all instrument slots are in use");
    if (hub != nullptr)
        hub->registerInstrument(attached.slot, attached.gen, token); // before the token can receive events

    {
        std::lock_guard<std::mutex> lock(mutex);
        Entry e;
        e.slot = attached.slot;
        e.gen = attached.gen;
        e.instrument = attached.instrument;
        e.plugin = plugin;
        if (e.plugin.name.isEmpty())
            e.plugin.name = e.instrument->processor().getName();
        e.loadedAt = StateStore::nowIso(false);
        entries[token] = e;
    }
    {
        auto watcher = std::make_shared<ParamWatcher>(engine, *attached.instrument);
        std::lock_guard<std::mutex> lock(watchMutex);
        watchers[token] = std::move(watcher);
    }

    if (hub != nullptr)
        hub->instrumentsChanged();

    const double loadMs = juce::Time::getMillisecondCounterHiRes() - t0;
    auto reply = pr::makeObject({ { "token", token }, { "loadMs", loadMs }, { "plugin", plugin.toVar() } });
    if (describedInProcess)
        reply.getDynamicObject()->setProperty("describedInProcess", true);
    return reply;
}

/** Adds `init:{applied,failed,delayMs}` to a load / restore reply when the token has init events. */
static void addInitSummary(var& reply, const var& summary)
{
    if (static_cast<bool>(summary["exists"]))
        reply.getDynamicObject()->setProperty("init", pr::makeObject({ { "applied", summary["applied"] },
                                                                      { "failed", summary["failed"] },
                                                                      { "delayMs", summary["delayMs"] } }));
}

/** Init events must never turn a successful load / restore into an error reply (a broken init file counts as failed). */
var Controller::applyInitQuietly(const String& token, const String& source)
{
    try { return applyInitEvents(token, source); }
    catch (const pr::ProtocolError& e)
    {
        return pr::makeObject({ { "exists", true }, { "applied", 0 }, { "failed", 1 }, { "delayMs", 0 }, { "errors", var(juce::Array<var>{ e.error.message }) } });
    }
}

var Controller::load(const String& token, PluginRef plugin, int scanTimeoutMs, bool allowInProcessDescribe,
                     bool applyInit)
{
    plugin.format = normaliseFormat(plugin.format);
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (findLocked(token) != nullptr)
            pr::fail(pr::err::alreadyLoaded, "token '" + token + "' is already loaded");
    }
    // An explicit load retries a previously blocked file (a failed attempt costs at most scanTimeoutMs).
    bool inProcess = false;
    const auto desc = resolveDescription(plugin, scanTimeoutMs, true, allowInProcessDescribe, &inProcess);
    auto reply = onMain([&] { return doLoad(token, std::move(plugin), desc ? &*desc : nullptr, inProcess); });
    if (applyInit)
        addInitSummary(reply, applyInitQuietly(token, "load"));
    return reply;
}

var Controller::unload(const String& token)
{
    return onMain([&] {
        Entry e;
        {
            std::lock_guard<std::mutex> lock(mutex);
            auto* found = findLocked(token);
            if (found == nullptr)
                pr::fail(pr::err::notLoaded, "no instrument loaded for token '" + token + "'");
            e = *found;
            entries.erase(token); // no further events can be scheduled for it
        }
        if (windows != nullptr)
            windows->hide(token); // editor must die before the processor
        {
            std::shared_ptr<ParamWatcher> watcher; // listeners come off while the processor is still alive
            {
                std::lock_guard<std::mutex> lock(watchMutex);
                auto it = watchers.find(token);
                if (it != watchers.end())
                {
                    watcher = std::move(it->second);
                    watchers.erase(it);
                }
            }
        }
        auto instrument = engine.detach(e.slot); // waits (here, not in the callback) for the audio thread
        instrument.reset();                      // released on the message thread
        if (hub != nullptr)
            hub->instrumentsChanged();
        return pr::makeObject({ { "token", token } });
    });
}

// ---- capture ---------------------------------------------------------------------------
var Controller::captureBody(CaptureSession& s, bool stopped)
{
    const auto files = s.files();
    juce::int64 first = s.firstFrame();
    juce::int64 end = s.endFrame();
    if (first < 0)
        first = s.requestedAt() >= 0 ? s.requestedAt() : engine.position();
    if (end < first)
        end = first;
    const auto sr = s.sampleRate();

    juce::Array<var> fileItems;
    for (auto& f : files)
    {
        auto item = pr::makeObject({ { "source", f.source }, { "path", f.file.getFullPathName() } });
        if (stopped)
            item.getDynamicObject()->setProperty("frames", static_cast<juce::int64>(f.frames));
        fileItems.add(item);
    }

    auto body = pr::makeObject({ { "capturing", !stopped }, { "startPosition", first }, { "endPosition", end },
                                 { "frames", end - first }, { "seconds", static_cast<double>(end - first) / sr },
                                 { "droppedFrames", static_cast<juce::int64>(s.droppedFrames()) }, { "sampleRate", sr }, { "channels", 2 },
                                 { "format", "wav-float32" }, { "files", var(fileItems) } });
    if (const auto e = s.error(); e.isNotEmpty())
        body.getDynamicObject()->setProperty("error", e);
    return body;
}

var Controller::stopCaptureLocked(bool& wasRunning, bool removeIfNothingCaptured, bool background)
{
    auto& session = background ? bgCaptureSession : captureSession;
    auto& flag = background ? bgCapturing : capturing;
    wasRunning = session != nullptr;
    if (!wasRunning)
        return {};
    if (!engine.unpublishCapture(background))
    {
        // Audio thread appears stuck: leak rather than risk a use-after-free.
        (void) session.release();
        flag.store(false);
        pr::fail(pr::err::captureError, "audio thread did not leave its block; capture abandoned");
    }
    session->stop();
    if (removeIfNothingCaptured && session->firstFrame() < 0)
        session->removeIfEmpty(); // our own, empty files: the one allowed delete
    auto body = captureBody(*session, true);
    session.reset();
    flag.store(false);
    return body;
}

var Controller::captureStart(const String& path, std::optional<bool> master,
                             const std::optional<juce::StringArray>& tokens, std::optional<juce::int64> at,
                             bool background, const var& sums, std::optional<juce::int64> outputPairs)
{
    std::lock_guard<std::mutex> lock(captureMutex);
    auto& active = background ? bgCaptureSession : captureSession;
    if (active != nullptr)
        pr::fail(pr::err::captureActive, background ? "a background capture is already running (capture.stop with background:true first)"
                                                    : "a capture is already running (capture.stop first)");
    if (!juce::File::isAbsolutePath(path))
        pr::fail(pr::err::invalidField, "'path' must be an absolute path");

    const bool hasSums = sums.isArray() && sums.getArray()->size() > 0;
    const bool withMaster = master.value_or(!tokens.has_value() && !hasSums);
    std::vector<CaptureSession::Source> sources;
    if (withMaster)
    {
        CaptureSession::Source m;
        m.name = "master";
        m.master = true;
        sources.push_back(m);
    }
    if (tokens)
        for (auto& t : *tokens)
        {
            bool dup = false;
            for (auto& s : sources)
                dup = dup || s.name == t;
            if (dup)
                continue;
            const auto e = requireEntry(t);
            CaptureSession::Source s;
            s.name = t;
            s.slot = e.slot;
            s.gen = e.gen;
            sources.push_back(s);
            // Aux output pairs 2..n of the same instrument: "<token>.out<k>" -> <token>.out<k>.wav (tokens hold no '.').
            for (int k = 2; k <= static_cast<int>(outputPairs.value_or(1)); ++k)
            {
                auto a = s;
                a.name = t + ".out" + juce::String(k);
                a.pair = k - 1;
                sources.push_back(a);
            }
        }
    if (hasSums)
        for (auto& item : *sums.getArray())
        {
            // `{"name":"flute_1","tokens":["A","B"]}`: one file holding the sum of the dry outputs of those instruments.
            if (!item.isObject())
                pr::fail(pr::err::invalidField, "'sums' entries must be objects {name, tokens}");
            const auto name = pr::requireString(item, "name");
            if (!pr::isValidToken(name))
                pr::fail(pr::err::invalidField, "'sums' name must match ^[A-Za-z0-9_]{1,64}$");
            for (auto& s : sources)
                if (s.name == name)
                    pr::fail(pr::err::invalidField, "'sums' name '" + name + "' collides with another capture source");
            const var tv = item["tokens"];
            if (!tv.isArray() || tv.getArray()->isEmpty())
                pr::fail(pr::err::invalidField, "'sums' entry needs a non-empty 'tokens' array");
            CaptureSession::Source s;
            s.name = name;
            s.sum = true;
            for (auto& t : *tv.getArray())
            {
                if (!t.isString() || !pr::isValidToken(t.toString()))
                    pr::fail(pr::err::invalidToken, "'sums' tokens must match ^[A-Za-z0-9_]{1,64}$");
                const auto e = requireEntry(t.toString());
                s.sumSlots.push_back(e.slot);
                s.sumGens.push_back(e.gen);
            }
            sources.push_back(s);
        }
    if (sources.empty())
        pr::fail(pr::err::invalidField, "nothing to capture: pass master:true and/or tokens");

    // One source: `path` is the file. Several: `path` is a directory holding master.wav and <token>.wav.
    const juce::File target(path);
    if (sources.size() == 1)
        sources[0].file = target;
    else
    {
        juce::StringArray lower;
        for (auto& s : sources)
        {
            s.file = target.getChildFile(s.name + ".wav");
            if (lower.contains(s.file.getFileName().toLowerCase()))
                pr::fail(pr::err::invalidField, "token '" + s.name + "' would collide with another capture file name");
            lower.add(s.file.getFileName().toLowerCase());
        }
    }
    for (auto& s : sources)
        if (s.file.exists())
            pr::fail(pr::err::fileExists, "'" + s.file.getFullPathName() + "' already exists (captures never overwrite)");
    if (sources.size() > 1 && !target.isDirectory())
    {
        if (target.exists() || !target.createDirectory())
            pr::fail(pr::err::captureError, "cannot create directory '" + path + "'");
    }

    auto session = std::make_unique<CaptureSession>(std::move(sources), engine.sampleRate(),
                                                    at ? static_cast<std::int64_t>(*at) : std::int64_t(-1), captureRingFrames,
                                                    engine.maxBlockSize());
    if (const auto failure = session->open(); failure.isNotEmpty())
        pr::fail(pr::err::captureError, failure);

    session->startWriter();
    active = std::move(session);
    (background ? bgCapturing : capturing).store(true);
    engine.publishCapture(active.get(), background);

    // While rendering, a chunk in flight (at most maxBlockSize long, starting at position()) may not have seen the
    // session yet: only an `at` beyond it is certain to be the start; otherwise wait for the audio thread to fix it.
    const std::int64_t inFlight = engine.isRunning() ? engine.maxBlockSize() : 0;
    if (!(at && *at >= engine.position() + inFlight))
    {
        // Wait for the audio thread to render the first chunk (it fixes the start position).
        const auto deadline = juce::Time::getMillisecondCounterHiRes() + 2000.0;
        while (active->firstFrame() < 0)
        {
            if (juce::Time::getMillisecondCounterHiRes() > deadline)
            {
                bool was = false;
                stopCaptureLocked(was, true, background);
                pr::fail(pr::err::captureError, "engine is not rendering");
            }
            juce::Thread::sleep(1);
        }
    }

    return captureBody(*active, false);
}

var Controller::captureStop(bool background)
{
    std::lock_guard<std::mutex> lock(captureMutex);
    bool was = false;
    auto body = stopCaptureLocked(was, false, background);
    if (!was)
        pr::fail(pr::err::captureError, background ? "no background capture is running" : "no capture is running");
    return body;
}

var Controller::captureStatus(bool background)
{
    std::lock_guard<std::mutex> lock(captureMutex);
    auto& active = background ? bgCaptureSession : captureSession;
    if (active == nullptr)
        return pr::makeObject({ { "capturing", false } });
    return captureBody(*active, false);
}

void Controller::setCaptureWriterPaused(bool paused)
{
    std::lock_guard<std::mutex> lock(captureMutex);
    if (captureSession != nullptr)
        captureSession->setWriterPaused(paused);
}

void Controller::unloadAll()
{
    {
        std::lock_guard<std::mutex> lock(captureMutex);
        bool was = false;
        stopCaptureLocked(was);
        stopCaptureLocked(was, false, true);
    }
    juce::StringArray tokens;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (auto& [token, e] : entries)
            tokens.add(token);
    }
    for (auto& t : tokens)
        try { unload(t); } catch (const pr::ProtocolError&) {}
}

void Controller::reprepareAll()
{
    runOnMain([&] {
        juce::StringArray tokens;
        {
            std::lock_guard<std::mutex> lock(mutex);
            for (auto& [token, e] : entries)
                tokens.add(token);
        }
        for (auto& t : tokens)
        {
            Entry e;
            {
                std::lock_guard<std::mutex> lock(mutex);
                e = *findLocked(t);
            }
            auto old = engine.detach(e.slot);
            if (old == nullptr)
                continue;
            // Same processor, new wrapper (re-prepared for the new rate / block size).
            auto proc = old->takeProcessor();
            old.reset();
            auto fresh = std::make_unique<Instrument>(std::move(proc), engine.sampleRate(), engine.maxBlockSize(), engine.auxOutputs());
            const auto attached = engine.attach(std::move(fresh));
            std::lock_guard<std::mutex> lock(mutex);
            auto* found = findLocked(t);
            found->slot = attached.slot;
            found->gen = attached.gen;
            found->instrument = attached.instrument;
        }
    });
}

bool Controller::withProcessor(const String& token, const std::function<void(juce::AudioProcessor&)>& fn)
{
    Entry e;
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto* found = findLocked(token);
        if (found == nullptr)
            return false;
        e = *found;
    }
    runOnMain([&] { fn(e.instrument->processor()); });
    return true;
}

// ---- windows ----------------------------------------------------------------------------
var Controller::show(const String& token, std::optional<bool> onTopArg, std::optional<std::pair<int, int>> topLeft)
{
    if (windows == nullptr)
        pr::fail(pr::err::noGui, "this engine instance has no GUI support");
    return onMain([&] {
        bool onTop = false;
        Entry e;
        (void) requireEntry(token);
        rememberWindowPosition(token); // picks up a window the user closed or moved
        const bool alreadyShown = windows->isShown(token);
        {
            std::lock_guard<std::mutex> lock(mutex);
            auto* found = findLocked(token);
            if (onTopArg.has_value())
                found->onTop = *onTopArg; // remembered per token
            if (topLeft.has_value())
                found->topLeft = topLeft;
            onTop = found->onTop;
            e = *found;
        }
        // Without explicit coordinates a window that was hidden reopens where it was.
        const auto where = topLeft.has_value() ? topLeft : (alreadyShown ? std::nullopt : e.topLeft);
        if (auto r = windows->show(token, e.instrument->processor(), onTop, where); r.failed())
            pr::fail(pr::err::internal, r.getErrorMessage());
        rememberWindowPosition(token);
        auto reply = pr::makeObject({ { "token", token }, { "onTop", onTop }, { "shown", true } });
        if (const auto g = windows->geometry(token))
            addGeometry(reply, *g);
        return reply;
    });
}

var Controller::hide(const String& token)
{
    if (windows == nullptr)
        pr::fail(pr::err::noGui, "this engine instance has no GUI support");
    return onMain([&] {
        (void) requireEntry(token);
        rememberWindowPosition(token);
        windows->hide(token);
        return pr::makeObject({ { "token", token }, { "shown", false } });
    });
}

// ---- state ----------------------------------------------------------------------------------
var Controller::saveState(const String& token)
{
    return onMain([&] {
        (void) requireEntry(token);
        rememberWindowPosition(token);
        const auto e = requireEntry(token);
        juce::MemoryBlock block;
        e.instrument->processor().getStateInformation(block);

        WindowState window;
        window.onTop = e.onTop;
        if (e.topLeft)
        {
            window.x = e.topLeft->first;
            window.y = e.topLeft->second;
        }

        SaveResult result;
        if (auto err = store.save(token, e.plugin, block, window, result); err.isNotEmpty())
            pr::fail(pr::err::stateError, err);

        return pr::makeObject({ { "token", token },
                                { "sha256", result.sha256 },
                                { "bytes", static_cast<int>(block.getSize()) },
                                { "path", result.file.getFullPathName() },
                                { "previousBackup", result.previousBackup == juce::File()
                                                        ? var() : var(result.previousBackup.getFullPathName()) },
                                { "savedAt", result.savedAt } });
    });
}

var Controller::restoreState(const String& token, bool allowInProcessDescribe, const String& stateToken,
                             bool applyInit)
{
    StateFile file;
    if (auto err = store.load(stateToken.isNotEmpty() ? stateToken : token, file); err.isNotEmpty())
        pr::fail(pr::err::stateError, err);

    bool newlyLoaded = false;
    {
        std::lock_guard<std::mutex> lock(mutex);
        newlyLoaded = findLocked(token) == nullptr;
    }
    std::optional<juce::PluginDescription> desc;
    bool inProcess = false;
    if (newlyLoaded)
        desc = resolveDescription(file.plugin, defaultScanTimeoutMs, true, allowInProcessDescribe, &inProcess); // not on the message thread

    auto reply = onMain([&] {
        double loadMs = 0.0;
        if (newlyLoaded)
            loadMs = static_cast<double>(doLoad(token, file.plugin, desc ? &*desc : nullptr, inProcess)["loadMs"]);

        if (file.window)
        {
            std::lock_guard<std::mutex> lock(mutex);
            auto* found = findLocked(token);
            found->onTop = file.window->onTop;
            if (file.window->x && file.window->y)
                found->topLeft = std::make_pair(*file.window->x, *file.window->y);
        }

        const auto e = requireEntry(token);
        auto& proc = e.instrument->processor();
        proc.setStateInformation(file.state.getData(), static_cast<int>(file.state.getSize()));

        juce::MemoryBlock readBack;
        proc.getStateInformation(readBack);
        const auto sha = StateStore::sha256Hex(readBack);

        return pr::makeObject({ { "token", token },
                                { "sha256", sha },
                                { "savedSha256", file.sha256 },
                                { "identicalBytes", sha == file.sha256 }, // informational only: not byte-stable for every plugin
                                { "loaded", newlyLoaded },
                                { "loadMs", loadMs },
                                { "describedInProcess", inProcess },
                                { "savedAt", file.savedAt } });
    });
    // After the plugin has finished restoring (setStateInformation has returned).
    if (applyInit)
        addInitSummary(reply, applyInitQuietly(token, "restore"));
    return reply;
}

// ---- events ------------------------------------------------------------------------------------
static float requireUnitValue(const var& obj)
{
    if (!pr::has(obj, "value"))
        pr::fail(pr::err::missingField, "missing field 'value'");
    const var v = obj["value"];
    if (!(v.isDouble() || v.isInt() || v.isInt64()))
        pr::fail(pr::err::invalidField, "'value' must be a number in [0, 1]");
    const double d = v;
    if (!(d >= 0.0 && d <= 1.0))
        pr::fail(pr::err::invalidField, "'value' must be a number in [0, 1]");
    return static_cast<float>(d);
}

var Controller::scheduleEvents(const String& token, const var& events)
{
    if (!events.isArray())
        pr::fail(events.isVoid() ? pr::err::missingField : pr::err::invalidField, "'events' must be an array");
    const auto* arr = events.getArray();
    if (arr->size() > 4096)
        pr::fail(pr::err::invalidField, "at most 4096 events per call");

    // The line was read by this (socket) thread; notes, cc and pitch bend go straight from here into the audio FIFO
    // without touching the message thread. Only a "param" event may hop to it (and only if the table is stale).
    const std::int64_t receivedNs = LatencyProbe::lastReceive() != 0 ? LatencyProbe::lastReceive() : Engine::hostNowNs();
    const auto entry = requireEntry(token);
    const std::int64_t now = engine.position();

    std::shared_ptr<const ParamTable> table; // fetched on the first "param" event
    std::vector<ScheduledEvent> parsed;
    std::vector<std::int64_t> late;
    parsed.reserve(static_cast<size_t>(arr->size()));

    int index = 0;
    for (const auto& ev : *arr)
    {
        try
        {
            if (!ev.isObject())
                pr::fail(pr::err::invalidField, "event must be an object");

            ScheduledEvent se;
            se.slot = static_cast<std::uint16_t>(entry.slot);
            se.gen = entry.gen;

            if (!pr::has(ev, "at"))
                pr::fail(pr::err::missingField, "missing field 'at'");
            const var atv = ev["at"];
            if (atv.isString())
            {
                if (atv.toString() != "now")
                    pr::fail(pr::err::invalidField, "'at' must be an integer sample position or \"now\"");
                se.at = now;
            }
            else
                se.at = pr::requireInt(ev, "at", 0, std::numeric_limits<juce::int64>::max() / 2);

            const auto type = pr::requireString(ev, "type");
            if (type != "param" && type != "gain")
                se.channel = static_cast<std::uint8_t>(pr::requireInt(ev, "channel", 1, 16) - 1);
            if (type == "noteOn")
            {
                se.type = EventType::noteOn;
                se.data1 = static_cast<std::uint8_t>(pr::requireInt(ev, "note", 0, 127));
                se.data2 = static_cast<std::uint16_t>(pr::optInt(ev, "velocity", 0, 127).value_or(100));
                if (pr::has(ev, "offset")) // sampler only: start this many output frames into the sound
                    se.param = static_cast<std::uint32_t>(pr::requireInt(ev, "offset", 0, (1 << 28) - 1));
                if (se.data2 > 0 && se.at <= now) // live note: follow it through the engine
                    se.probeTicket = engine.probe().begin(receivedNs);
                // Optional tags for the played stream only (the performer sets them; a client may too).
                if (pr::has(ev, "technique"))
                {
                    const auto tid = pr::requireString(ev, "technique");
                    if (tid.isEmpty())
                        pr::fail(pr::err::invalidField, "'technique' must not be empty");
                    const auto tpath = pr::optString(ev, "path");
                    se.tech = engine.internTechnique(tid, tpath ? *tpath : String());
                    if (se.tech != 0 && pr::optBool(ev, "fallback").value_or(false))
                        se.flags |= eventFlag::fallback;
                }
                if (pr::optBool(ev, "ks").value_or(false))
                    se.flags |= eventFlag::keyswitch;
            }
            else if (type == "noteOff")
            {
                se.type = EventType::noteOff;
                se.data1 = static_cast<std::uint8_t>(pr::requireInt(ev, "note", 0, 127));
                se.data2 = static_cast<std::uint16_t>(pr::optInt(ev, "velocity", 0, 127).value_or(0));
                if (pr::has(ev, "fade_us")) // sampler only: length of the stopping fade (velocity >= 1), microseconds
                    se.param = static_cast<std::uint32_t>(pr::requireInt(ev, "fade_us", 500, 1000000));
                if (pr::optBool(ev, "ks").value_or(false))
                    se.flags |= eventFlag::keyswitch;
            }
            else if (type == "cc")
            {
                se.type = EventType::cc;
                se.data1 = static_cast<std::uint8_t>(pr::requireInt(ev, "controller", 0, 127));
                se.data2 = static_cast<std::uint16_t>(pr::requireInt(ev, "value", 0, 127));
                if (pr::has(ev, "source"))
                {
                    const auto src = pr::requireString(ev, "source");
                    if (src != "timbre")
                        pr::fail(pr::err::invalidField, "'source' must be \"timbre\"");
                    se.timbre = true;
                }
            }
            else if (type == "pitchBend")
            {
                se.type = EventType::pitchBend;
                se.data2 = static_cast<std::uint16_t>(pr::requireInt(ev, "value", 0, 16383));
            }
            else if (type == "gain")
            {
                // Output gain ramp of the instrument: {"type":"gain","at":N,"gain_db":<=12 | null | "-inf","ramp":frames}.
                se.type = EventType::gain;
                const var g = ev["gain_db"];
                double lin = 0.0;
                if (g.isDouble() || g.isInt() || g.isInt64())
                    lin = std::pow(10.0, std::clamp(static_cast<double>(g), -120.0, 12.0) / 20.0);
                else if (!g.isVoid() && !(g.isString() && g.toString() == "-inf"))
                    pr::fail(pr::err::invalidField, "'gain_db' must be a number, null or \"-inf\"");
                se.value = static_cast<float>(lin);
                se.param = static_cast<std::uint32_t>(pr::optInt(ev, "ramp", 0, 48000).value_or(0));
            }
            else if (type == "param")
            {
                se.type = EventType::param;
                if (table == nullptr)
                {
                    const auto watcher = requireWatcher(token);
                    table = watcher->tableStale() ? onMain([&] { return watcher->table(); }) : watcher->currentTable();
                }
                const auto id = pr::requireString(ev, "id");
                const int index = table->find(id);
                if (index < 0)
                    pr::fail(pr::err::invalidField, "unknown parameter id '" + id + "'");
                se.param = static_cast<std::uint32_t>(index);
                se.paramGen = table->generation;
                se.value = requireUnitValue(ev);
            }
            else
                pr::fail(pr::err::invalidField, "'type' must be noteOn, noteOff, cc, pitchBend, gain or param");

            parsed.push_back(se);
            late.push_back(se.at < now ? now - se.at : 0);
        }
        catch (pr::ProtocolError& e)
        {
            e.error.message = "events[" + String(index) + "]: " + e.error.message;
            throw;
        }
        ++index;
    }

    const int accepted = engine.pushEvents(parsed.data(), static_cast<int>(parsed.size()));
    if (accepted == 0 && !parsed.empty())
        pr::fail(pr::err::queueFull, "event queue is full; nothing was accepted");

    juce::Array<var> results;
    for (int i = 0; i < static_cast<int>(parsed.size()); ++i)
    {
        auto* o = new juce::DynamicObject();
        if (i < accepted)
        {
            o->setProperty("accepted", true);
            if (late[static_cast<size_t>(i)] > 0)
                o->setProperty("lateBySamples", static_cast<juce::int64>(late[static_cast<size_t>(i)]));
        }
        else
        {
            o->setProperty("accepted", false);
            o->setProperty("error", pr::err::queueFull);
        }
        results.add(var(o));
    }
    return pr::makeObject({ { "accepted", accepted }, { "results", var(results) } });
}

// ---- init events -------------------------------------------------------------------------------
var Controller::normaliseInitEvents(const var& events)
{
    if (!events.isArray())
        pr::fail(events.isVoid() ? pr::err::missingField : pr::err::invalidField, "'events' must be an array");
    const auto* arr = events.getArray();
    if (arr->size() > 256)
        pr::fail(pr::err::invalidField, "at most 256 init events");

    juce::Array<var> out;
    int index = 0;
    for (const auto& ev : *arr)
    {
        try
        {
            if (!ev.isObject())
                pr::fail(pr::err::invalidField, "event must be an object");
            if (pr::has(ev, "at"))
                pr::fail(pr::err::invalidField, "init events have no 'at' (they are sent right after loading)");
            const auto type = pr::requireString(ev, "type");
            if (type == "cc")
                out.add(pr::makeObject({ { "type", type }, { "channel", static_cast<int>(pr::requireInt(ev, "channel", 1, 16)) },
                                         { "controller", static_cast<int>(pr::requireInt(ev, "controller", 0, 127)) },
                                         { "value", static_cast<int>(pr::requireInt(ev, "value", 0, 127)) } }));
            else if (type == "pitchBend")
                out.add(pr::makeObject({ { "type", type }, { "channel", static_cast<int>(pr::requireInt(ev, "channel", 1, 16)) },
                                         { "value", static_cast<int>(pr::requireInt(ev, "value", 0, 16383)) } }));
            else if (type == "param")
            {
                const auto id = pr::requireString(ev, "id");
                if (id.isEmpty())
                    pr::fail(pr::err::invalidField, "'id' must not be empty");
                out.add(pr::makeObject({ { "type", type }, { "id", id }, { "value", static_cast<double>(requireUnitValue(ev)) } }));
            }
            else
                pr::fail(pr::err::invalidField, "'type' must be cc, pitchBend or param (notes are not init events)");
        }
        catch (pr::ProtocolError& e)
        {
            e.error.message = "events[" + String(index) + "]: " + e.error.message;
            throw;
        }
        ++index;
    }
    return var(out);
}

var Controller::initSet(const String& token, const var& events, int delayMs)
{
    const auto normalised = normaliseInitEvents(events);
    InitFile file;
    juce::File backup;
    if (auto err = store.saveInit(token, normalised, delayMs, file, &backup); err.isNotEmpty())
        pr::fail(pr::err::stateError, err);
    return pr::makeObject({ { "token", token }, { "count", normalised.size() }, { "delayMs", delayMs },
                            { "path", store.initFileFor(token).getFullPathName() },
                            { "previousBackup", backup == juce::File() ? var() : var(backup.getFullPathName()) },
                            { "savedAt", file.savedAt } });
}

var Controller::initGet(const String& token)
{
    InitFile file;
    bool exists = false;
    if (auto err = store.loadInit(token, file, exists); err.isNotEmpty())
        pr::fail(pr::err::stateError, err);
    if (!exists)
        return pr::makeObject({ { "token", token }, { "exists", false }, { "events", var(juce::Array<var>()) }, { "delayMs", 0 },
                                { "savedAt", var() } });
    return pr::makeObject({ { "token", token }, { "exists", true }, { "events", file.events }, { "delayMs", file.delayMs },
                            { "savedAt", file.savedAt } });
}

var Controller::initClear(const String& token)
{
    bool had = false;
    juce::File backup;
    if (auto err = store.clearInit(token, had, &backup); err.isNotEmpty())
        pr::fail(pr::err::stateError, err);
    return pr::makeObject({ { "token", token }, { "cleared", had },
                            { "previousBackup", backup == juce::File() ? var() : var(backup.getFullPathName()) } });
}

var Controller::initApply(const String& token, std::optional<int> delayMs)
{
    (void) requireEntry(token);
    auto r = applyInitEvents(token, "apply", {}, delayMs);
    r.getDynamicObject()->setProperty("token", token);
    return r;
}

var Controller::applyInitEvents(const String& token, const String& source, const var& eventsIn,
                                std::optional<int> delayOverride)
{
    var events = eventsIn;
    int delayMs = 0;
    if (events.isVoid())
    {
        InitFile file;
        bool exists = false;
        if (auto err = store.loadInit(token, file, exists); err.isNotEmpty())
            pr::fail(pr::err::stateError, err);
        if (!exists)
            return pr::makeObject({ { "exists", false }, { "applied", 0 }, { "failed", 0 }, { "delayMs", 0 } });
        events = file.events;
        delayMs = file.delayMs;
    }
    if (delayOverride)
        delayMs = *delayOverride;

    // Delayed events are scheduled at a future engine position, so no timer or thread is needed.
    const std::int64_t at = engine.position() + static_cast<std::int64_t>(delayMs * engine.sampleRate() / 1000.0);
    int applied = 0, failed = 0;
    juce::Array<var> errors;
    for (const auto& ev : *events.getArray())
    {
        auto* copy = ev.getDynamicObject()->clone().release();
        if (delayMs > 0)
            copy->setProperty("at", static_cast<juce::int64>(at));
        else
            copy->setProperty("at", "now");
        juce::Array<var> one;
        one.add(var(copy));
        try
        {
            (void) scheduleEvents(token, var(one));
            ++applied;
        }
        catch (const pr::ProtocolError& e)
        {
            ++failed;
            errors.add(e.error.message);
        }
    }

    if (hub != nullptr)
        hub->publish(topic::instruments,
                     pr::toLine(pr::makeObject({ { "event", "initApplied" }, { "token", token }, { "source", source },
                                                 { "applied", applied }, { "failed", failed }, { "delayMs", delayMs } }))
                         .toStdString());
    auto reply = pr::makeObject({ { "exists", true }, { "applied", applied }, { "failed", failed }, { "delayMs", delayMs } });
    if (!errors.isEmpty())
        reply.getDynamicObject()->setProperty("errors", var(errors));
    return reply;
}

var Controller::latency(bool reset)
{
    DeviceInfo dev;
    juce::Array<var> instruments;
    {
        std::lock_guard<std::mutex> lock(mutex);
        dev = device;
        for (auto& [token, e] : entries)
            instruments.add(pr::makeObject({ { "token", token },
                                             { "latencySamples", e.instrument != nullptr ? e.instrument->processor().getLatencySamples() : 0 } }));
    }
    const auto snap = engine.probe().snapshot();
    const double sr = dev.sampleRate > 0.0 ? dev.sampleRate : engine.sampleRate();
    const int block = dev.blockSize > 0 ? dev.blockSize : engine.maxBlockSize();

    using Sample = LatencyProbe::Sample;
    auto stats = [&](double Sample::*field) {
        std::vector<double> v;
        v.reserve(snap.samples.size());
        for (auto& s : snap.samples)
            v.push_back(s.*field);
        std::sort(v.begin(), v.end());
        auto pct = [&](double q) { return v.empty() ? 0.0 : v[std::min(v.size() - 1, static_cast<size_t>(q * static_cast<double>(v.size())))]; };
        return pr::makeObject({ { "count", static_cast<int>(v.size()) }, { "medianMs", pct(0.5) }, { "p95Ms", pct(0.95) },
                                { "maxMs", v.empty() ? 0.0 : v.back() } });
    };
    auto body = pr::makeObject({
        { "segments", pr::makeObject({ { "receiveToEnqueue", stats(&Sample::receiveToEnqueueMs) },
                                       { "enqueueToRender", stats(&Sample::enqueueToRenderMs) },
                                       { "renderToOnset", stats(&Sample::renderToOnsetMs) },
                                       { "total", stats(&Sample::totalMs) } }) },
        { "notes", static_cast<juce::int64>(snap.notes) },
        { "measured", static_cast<int>(snap.samples.size()) },
        { "masked", static_cast<juce::int64>(snap.masked) },
        { "noOnset", static_cast<juce::int64>(snap.noOnset) },
        { "pending", static_cast<juce::int64>(snap.pending) },
        { "onsetThresholdDbfs", -50 },
        { "device", pr::makeObject({ { "name", dev.name },
                                     { "sampleRate", sr },
                                     { "bufferSamples", block },
                                     { "bufferMs", sr > 0.0 ? 1000.0 * block / sr : 0.0 },
                                     { "outputLatencySamples", dev.outputLatencySamples },
                                     { "outputLatencyMs", sr > 0.0 ? 1000.0 * dev.outputLatencySamples / sr : 0.0 },
                                     { "inputLatencySamples", dev.inputLatencySamples },
                                     { "inputLatencyMs", sr > 0.0 ? 1000.0 * dev.inputLatencySamples / sr : 0.0 } }) },
        { "instruments", var(instruments) } });
    if (reset)
        engine.probe().reset();
    return body;
}

// ---- deep parameters ------------------------------------------------------------------------------
std::shared_ptr<ParamWatcher> Controller::requireWatcher(const String& token) const
{
    std::lock_guard<std::mutex> lock(watchMutex);
    auto it = watchers.find(token);
    if (it == watchers.end())
        pr::fail(pr::err::notLoaded, "no instrument loaded for token '" + token + "'");
    return it->second;
}

var Controller::paramsList(const String& token, bool refresh)
{
    (void) requireEntry(token);
    return onMain([&] {
        auto watcher = requireWatcher(token);
        const auto table = refresh ? watcher->refresh() : watcher->table();
        juce::Array<var> list;
        for (int i = 0; i < static_cast<int>(table->ids.size()); ++i)
            list.add(describeParameter(*table, i));
        return pr::makeObject({ { "token", token }, { "count", list.size() }, { "params", var(list) } });
    });
}

static const juce::Array<var>& requireArray(const var& v, const char* field, int maxItems = 4096)
{
    if (v.isVoid())
        pr::fail(pr::err::missingField, String("missing field '") + field + "'");
    if (!v.isArray())
        pr::fail(pr::err::invalidField, String("'") + field + "' must be an array");
    if (v.getArray()->size() > maxItems)
        pr::fail(pr::err::invalidField, String("at most ") + String(maxItems) + " entries in '" + field + "'");
    return *v.getArray();
}

var Controller::paramsGet(const String& token, const var& ids)
{
    const auto& wanted = requireArray(ids, "ids");
    (void) requireEntry(token);
    return onMain([&] {
        auto watcher = requireWatcher(token);
        const auto table = watcher->table();
        juce::Array<var> out;
        for (auto& item : wanted)
        {
            if (!item.isString())
                pr::fail(pr::err::invalidField, "'ids' entries must be strings");
            const int index = table->find(item.toString());
            if (index < 0)
                pr::fail(pr::err::invalidField, "unknown parameter id '" + item.toString() + "'");
            auto* p = table->params[static_cast<size_t>(index)];
            const float v = p->getValue();
            out.add(pr::makeObject({ { "id", item.toString() }, { "value", static_cast<double>(v) }, { "text", p->getText(v, 128) } }));
        }
        return pr::makeObject({ { "token", token }, { "values", var(out) } });
    });
}

var Controller::paramsSet(const String& token, const var& values)
{
    const auto& items = requireArray(values, "values");
    const auto entry = requireEntry(token);
    const auto now = engine.position();
    std::vector<ScheduledEvent> parsed;
    onMain([&] {
        auto watcher = requireWatcher(token);
        const auto table = watcher->table();
        int i = 0;
        for (auto& item : items)
        {
            try
            {
                if (!item.isObject())
                    pr::fail(pr::err::invalidField, "entry must be an object");
                const auto id = pr::requireString(item, "id");
                const int index = table->find(id);
                if (index < 0)
                    pr::fail(pr::err::invalidField, "unknown parameter id '" + id + "'");
                ScheduledEvent se;
                se.slot = static_cast<std::uint16_t>(entry.slot);
                se.gen = entry.gen;
                se.at = now;
                se.type = EventType::param;
                se.param = static_cast<std::uint32_t>(index);
                se.paramGen = table->generation;
                if (pr::has(item, "text") && !pr::has(item, "value"))
                {
                    const float v = table->params[static_cast<size_t>(index)]->getValueForText(pr::requireString(item, "text"));
                    se.value = juce::jlimit(0.0f, 1.0f, v);
                }
                else
                    se.value = requireUnitValue(item);
                parsed.push_back(se);
            }
            catch (pr::ProtocolError& e)
            {
                e.error.message = "values[" + String(i) + "]: " + e.error.message;
                throw;
            }
            ++i;
        }
        return 0;
    });

    const int accepted = engine.pushEvents(parsed.data(), static_cast<int>(parsed.size()));
    if (accepted == 0 && !parsed.empty())
        pr::fail(pr::err::queueFull, "event queue is full; nothing was accepted");
    auto reply = pr::makeObject({ { "token", token }, { "accepted", accepted }, { "at", static_cast<juce::int64>(now) } });
    if (accepted < static_cast<int>(parsed.size()))
        reply.getDynamicObject()->setProperty("error", pr::err::queueFull);
    return reply;
}

var Controller::paramsFromText(const String& token, const var& items)
{
    const auto& wanted = requireArray(items, "items");
    (void) requireEntry(token);
    return onMain([&] {
        auto watcher = requireWatcher(token);
        const auto table = watcher->table();
        juce::Array<var> out;
        for (auto& item : wanted)
        {
            if (!item.isObject())
                pr::fail(pr::err::invalidField, "'items' entries must be objects");
            const auto id = pr::requireString(item, "id");
            const int index = table->find(id);
            if (index < 0)
                pr::fail(pr::err::invalidField, "unknown parameter id '" + id + "'");
            auto* p = table->params[static_cast<size_t>(index)];
            const float v = juce::jlimit(0.0f, 1.0f, p->getValueForText(pr::requireString(item, "text")));
            out.add(pr::makeObject({ { "id", id }, { "value", static_cast<double>(v) }, { "text", p->getText(v, 128) } }));
        }
        return pr::makeObject({ { "token", token }, { "values", var(out) } });
    });
}

void Controller::flushParamEvents()
{
    struct Item
    {
        String token;
        std::shared_ptr<const ParamTable> table;
        std::vector<ParamWatcher::Change> changes;
        bool infoChanged = false;
    };
    std::vector<Item> items;
    std::vector<std::shared_ptr<ParamWatcher>> all;
    {
        std::lock_guard<std::mutex> lock(watchMutex);
        for (auto& [token, w] : watchers)
            all.push_back(w);
    }
    // A plugin-reported parameter-info change is acted on now (not lazily): the snapshot is rebuilt and published on the
    // message thread, so events for new indices resolve and the audio thread stops using retired parameters.
    for (auto& w : all)
        if (w->infoChangePending())
            try { onMain([&] { w->rebuildIfChanged(); return 0; }); } catch (...) {}
    {
        std::lock_guard<std::mutex> lock(watchMutex);
        for (auto& [token, w] : watchers)
        {
            Item it;
            it.token = token;
            it.infoChanged = w->collect(it.changes);
            if (it.infoChanged || !it.changes.empty())
            {
                it.table = w->currentTable();
                items.push_back(std::move(it));
            }
        }
    }
    if (hub == nullptr)
        return;
    for (auto& it : items)
    {
        if (it.infoChanged)
            hub->publish(topic::params, pr::toLine(pr::makeObject({ { "event", "paramsChanged" }, { "token", it.token } })).toStdString());
        for (auto& c : it.changes)
        {
            if (c.index < 0 || c.index >= static_cast<int>(it.table->ids.size()))
                continue; // not in the table we know: the client re-lists after "paramsChanged"
            hub->publish(topic::params, pr::toLine(pr::makeObject({ { "event", "param" }, { "token", it.token },
                                                                    { "id", it.table->ids[static_cast<size_t>(c.index)] },
                                                                    { "value", static_cast<double>(c.value) },
                                                                    { "source", "plugin" } })).toStdString());
        }
    }
}

} // namespace delta
