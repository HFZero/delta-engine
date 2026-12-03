#include "Acoustics.h"

#if DELTA_WITH_ACOUSTICS
 #include "dacoust_live.h"
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>

namespace delta
{

using juce::String;
using juce::var;
namespace pr = protocol;

namespace
{
constexpr const char* stateFormat = "delta-acoustics-state";
constexpr int maxMoveTries = 500; // x 20 ms = 10 s of waiting for the audio thread to take a scene

bool validMode(const String& m) { return m == "compose" || m == "mix" || m == "render"; }

bool finiteIn(double v, double lo, double hi) { return std::isfinite(v) && v >= lo && v <= hi; }

#if DELTA_WITH_ACOUSTICS
String libMessage(const char* s) { return s != nullptr && *s != 0 ? String(juce::CharPointer_UTF8(s)) : String(); }
#endif
} // namespace

// ---- placement ------------------------------------------------------------------------------------
var AcousticsPlacement::toVar() const
{
    if (named())
        return pr::makeObject({ { "position", position } });
    auto r4 = [](float v) { return std::round(static_cast<double>(v) * 1e4) / 1e4; }; // no float noise in replies / files
    return pr::makeObject({ { "x", r4(x) }, { "y", r4(y) }, { "z", r4(z) }, { "az", r4(az) } });
}

std::optional<AcousticsPlacement> AcousticsPlacement::fromVar(const var& v, String& error)
{
    AcousticsPlacement p;
    if (!v.isObject())
    {
        error = "placement must be an object {position} or {x, y, z, az}";
        return std::nullopt;
    }
    const bool hasPos = v.hasProperty("position") && v["position"].toString().isNotEmpty();
    const bool hasXyz = v.hasProperty("x") || v.hasProperty("y") || v.hasProperty("z");
    if (hasPos == hasXyz)
    {
        error = "give either 'position' (a stage position name) or 'x','y','z' (and 'az')";
        return std::nullopt;
    }
    if (hasPos)
    {
        if (!v["position"].isString())
        {
            error = "'position' must be a string";
            return std::nullopt;
        }
        p.position = v["position"].toString();
        return p;
    }
    for (const char* k : { "x", "y", "z" })
        if (!v.hasProperty(k) || !(v[k].isDouble() || v[k].isInt() || v[k].isInt64()) || !finiteIn(v[k], -10000.0, 10000.0))
        {
            error = String("'") + k + "' must be a number (metres)";
            return std::nullopt;
        }
    if (v.hasProperty("az") && (!(v["az"].isDouble() || v["az"].isInt() || v["az"].isInt64()) || !finiteIn(v["az"], -100000.0, 100000.0)))
    {
        error = "'az' must be a number (degrees)";
        return std::nullopt;
    }
    p.x = static_cast<float>(static_cast<double>(v["x"]));
    p.y = static_cast<float>(static_cast<double>(v["y"]));
    p.z = static_cast<float>(static_cast<double>(v["z"]));
    p.az = v.hasProperty("az") ? static_cast<float>(static_cast<double>(v["az"])) : 0.0f;
    return p;
}

// ---- the library object + audio sink ------------------------------------------------------------------
struct AcousticsService::Live final : AcousticsSink
{
#if DELTA_WITH_ACOUSTICS
    dacoust_live* l = nullptr;
    ~Live() override { dacoust_live_destroy(l); }
    void process(const float* const* inL, const float* const* inR, int numIn, float* outL, float* outR,
                 int frames) noexcept override
    {
        dacoust_live_process(l, inL, inR, numIn, outL, outR, frames);
    }
#else
    void process(const float* const*, const float* const*, int, float*, float*, int) noexcept override {}
#endif
};

// ---- config <-> var -----------------------------------------------------------------------------------------
namespace
{
struct BalanceDb { float direct = 0, early = 0, late = 0, wet = 0; };

var sourcesVar(const std::map<String, AcousticsPlacement>& sources, const std::optional<juce::StringArray>& only)
{
    auto* o = new juce::DynamicObject();
    for (auto& [token, p] : sources)
        if (!only || only->contains(token))
            o->setProperty(token, p.toVar());
    return var(o);
}
} // namespace

AcousticsService::Config AcousticsService::configCopy() const
{
    std::lock_guard<std::mutex> lock(stateMutex);
    return cfg;
}

/** Parses the shared shape of acoustics.json and a template's "acoustics" block into `c` (fields not present are kept).
    Returns "" or a message; on a message `c` is unspecified. */
static String parseConfigBlock(const var& b, bool& enabledGiven, bool& hallGiven, bool& balanceGiven, bool& wetGiven,
                               String& hall, String& mix, String& mode, bool& mixGiven, bool& modeGiven, bool& enabled,
                               BalanceDb& bal, std::map<String, AcousticsPlacement>& sources)
{
    if (!b.isObject())
        return "'acoustics' must be an object";
    enabledGiven = hallGiven = balanceGiven = wetGiven = mixGiven = modeGiven = false;
    if (b.hasProperty("enabled"))
    {
        if (!b["enabled"].isBool())
            return "'enabled' must be a boolean";
        enabled = static_cast<bool>(b["enabled"]);
        enabledGiven = true;
    }
    if (b.hasProperty("hall"))
    {
        if (!b["hall"].isString() || b["hall"].toString().isEmpty())
            return "'hall' must be a non-empty string";
        hall = b["hall"].toString();
        hallGiven = true;
    }
    if (b.hasProperty("mix"))
    {
        if (!b["mix"].isString())
            return "'mix' must be a string";
        mix = b["mix"].toString();
        mixGiven = true;
    }
    if (b.hasProperty("mode"))
    {
        if (!b["mode"].isString() || !validMode(b["mode"].toString()))
            return "'mode' must be \"compose\", \"mix\" or \"render\"";
        mode = b["mode"].toString();
        modeGiven = true;
    }
    if (b.hasProperty("balance"))
    {
        const var bv = b["balance"];
        if (!bv.isObject())
            return "'balance' must be an object {direct_db, early_db, late_db, wet_db?}";
        for (const char* k : { "direct_db", "early_db", "late_db" })
            if (!bv.hasProperty(k) || !(bv[k].isDouble() || bv[k].isInt() || bv[k].isInt64()) || !finiteIn(bv[k], -200.0, 60.0))
                return String("'balance.") + k + "' must be a number of dB (-200..60)";
        bal.direct = static_cast<float>(static_cast<double>(bv["direct_db"]));
        bal.early = static_cast<float>(static_cast<double>(bv["early_db"]));
        bal.late = static_cast<float>(static_cast<double>(bv["late_db"]));
        balanceGiven = true;
        if (bv.hasProperty("wet_db"))
        {
            if (!(bv["wet_db"].isDouble() || bv["wet_db"].isInt() || bv["wet_db"].isInt64()) || !finiteIn(bv["wet_db"], -200.0, 60.0))
                return "'balance.wet_db' must be a number of dB (-200..60)";
            bal.wet = static_cast<float>(static_cast<double>(bv["wet_db"]));
            wetGiven = true;
        }
    }
    if (b.hasProperty("sources"))
    {
        const var sv = b["sources"];
        if (!sv.isObject())
            return "'sources' must be an object {token: placement}";
        for (auto& prop : sv.getDynamicObject()->getProperties())
        {
            const String token = prop.name.toString();
            if (!pr::isValidToken(token))
                return "'sources': '" + token + "' is not a valid token";
            String err;
            const auto p = AcousticsPlacement::fromVar(prop.value, err);
            if (!p)
                return "'sources." + token + "': " + err;
            sources[token] = *p;
        }
    }
    return {};
}

String AcousticsService::validateConfig(const var& block)
{
    bool a, b, c, d, e, f;
    String hall, mix, mode;
    BalanceDb bal;
    std::map<String, AcousticsPlacement> sources;
    bool enabled = false;
    return parseConfigBlock(block, a, b, c, d, hall, mix, mode, e, f, enabled, bal, sources);
}

// ---- lifecycle ------------------------------------------------------------------------------------------------------
AcousticsService::AcousticsService(Engine& e, Controller& c, StateStore& s) : engine(e), controller(c), store(s)
{
#if DELTA_WITH_ACOUSTICS
    libVersion = libMessage(dacoust_live_version());
#endif
    tick = std::thread([this] { tickLoop(); });
}

AcousticsService::~AcousticsService()
{
    {
        std::lock_guard<std::mutex> lock(wakeMutex);
        stopping = true;
    }
    wake.notify_all();
    tick.join();
    std::lock_guard<std::mutex> lock(opMutex);
    try { disableLocked(); } catch (...) {}
}

void AcousticsService::configure(const juce::File& dir, const juce::File& presets)
{
    juce::File d = dir;
#ifdef DELTA_ACOUSTICS_DEFAULT_DIR
    if (d == juce::File())
        d = juce::File(DELTA_ACOUSTICS_DEFAULT_DIR);
#endif
    std::lock_guard<std::mutex> lock(opMutex);
    acousticsDir = d;
    presetsDir = presets != juce::File() ? presets : d.getChildFile("presets");
}

void AcousticsService::tickLoop()
{
    std::unique_lock<std::mutex> lock(wakeMutex);
    while (!stopping)
    {
        if (wake.wait_for(lock, std::chrono::milliseconds(20), [this] { return stopping; }))
            break;
        lock.unlock();
        {
            std::unique_lock<std::mutex> op(opMutex, std::try_to_lock); // a hall switch in progress: skip this tick
            if (op.owns_lock())
                try { reconcileLocked(); } catch (...) {}
        }
        lock.lock();
    }
}

void AcousticsService::reconcile()
{
    std::lock_guard<std::mutex> lock(opMutex);
    reconcileLocked();
}

// ---- persistence ---------------------------------------------------------------------------------------------------
static var configToVar(bool enabled, const String& hall, const String& mix, const String& mode, const BalanceDb& b,
                       const std::map<String, AcousticsPlacement>& sources, const std::optional<juce::StringArray>& only)
{
    return pr::makeObject({ { "enabled", enabled }, { "hall", hall }, { "mix", mix }, { "mode", mode },
                            { "balance", pr::makeObject({ { "direct_db", static_cast<double>(b.direct) }, { "early_db", static_cast<double>(b.early) },
                                                          { "late_db", static_cast<double>(b.late) }, { "wet_db", static_cast<double>(b.wet) } }) },
                            { "sources", sourcesVar(sources, only) } });
}

void AcousticsService::persist() const
{
    if (!compiledIn)
        return;
    const Config c = configCopy();
    var doc = configToVar(c.enabled, c.hall, c.mix, c.mode, { c.directDb, c.earlyDb, c.lateDb, c.wetDb }, c.sources, std::nullopt);
    auto* o = doc.getDynamicObject();
    o->setProperty("format", stateFormat);
    o->setProperty("version", 1);
    const auto file = stateFile();
    if (!file.getParentDirectory().createDirectory())
        return;
    juce::TemporaryFile tmp(file);
    if (!tmp.getFile().replaceWithText(juce::JSON::toString(doc, false)) || !tmp.overwriteTargetFileWithTemporary())
        std::cerr << "delta-engine: warning: cannot write " << file.getFullPathName() << "\n";
}

String AcousticsService::restore()
{
    if (!compiledIn)
        return {};
    const auto file = stateFile();
    if (!file.existsAsFile())
        return {};
    var doc;
    String msg;
    if (juce::JSON::parse(file.loadFileAsString(), doc).failed() || !doc.isObject())
        msg = "not valid JSON";
    else if (doc["format"].toString() != stateFormat)
        msg = String("format must be \"") + stateFormat + "\"";
    if (msg.isEmpty())
    {
        bool eg, hg, bg, wg, mg, dg, enabled = false;
        String hall = defaultHall, mix, mode = defaultMode;
        BalanceDb bal;
        std::map<String, AcousticsPlacement> sources;
        msg = parseConfigBlock(doc, eg, hg, bg, wg, hall, mix, mode, mg, dg, enabled, bal, sources);
        if (msg.isEmpty())
        {
            {
                std::lock_guard<std::mutex> lock(stateMutex);
                cfg.hall = hall;
                cfg.mix = mix;
                cfg.mode = mode;
                cfg.directDb = bal.direct;
                cfg.earlyDb = bal.early;
                cfg.lateDb = bal.late;
                cfg.wetDb = bal.wet;
                cfg.sources = std::move(sources);
                cfg.enabled = false;
            }
            if (enabled)
                try { enable(std::nullopt, std::nullopt, std::nullopt); }
                catch (const pr::ProtocolError& e) { msg = "cannot enable: " + e.error.message; }
        }
    }
    if (msg.isNotEmpty())
    {
        msg = "acoustics state " + file.getFullPathName() + ": " + msg;
        std::lock_guard<std::mutex> lock(stateMutex);
        lastError = msg;
    }
    return msg;
}

// ---- status -----------------------------------------------------------------------------------------------------
var AcousticsService::status() const
{
    std::lock_guard<std::mutex> lock(stateMutex);
    juce::Array<var> srcs;
    for (auto& [token, p] : cfg.sources)
    {
        auto o = pr::makeObject({ { "token", token }, { "placement", p.toVar() } });
        auto* d = o.getDynamicObject();
        const auto slot = controller.slotOf(token);
        d->setProperty("loaded", slot.has_value());
        auto it = view.find(token);
        d->setProperty("attached", it != view.end());
        if (it != view.end())
        {
            d->setProperty("id", it->second.id);
            d->setProperty("pendingMove", it->second.pending);
        }
        srcs.add(o);
    }
    juce::Array<var> pos;
    for (auto& n : positions)
        pos.add(n);
    return pr::makeObject({
        { "available", compiledIn }, { "enabled", isEnabled }, { "version", libVersion },
        { "hall", cfg.hall }, { "mix", cfg.mix }, { "mode", cfg.mode },
        { "presetsDir", presetsDir.getFullPathName() },
        { "balance", pr::makeObject({ { "direct_db", static_cast<double>(cfg.directDb) }, { "early_db", static_cast<double>(cfg.earlyDb) },
                                      { "late_db", static_cast<double>(cfg.lateDb) }, { "wet_db", static_cast<double>(cfg.wetDb) } }) },
        { "positions", var(pos) }, { "sources", var(srcs) },
        { "cpuLoad", static_cast<double>(engine.acousticsLoad()) },
        { "lastError", lastError.isEmpty() ? var() : var(lastError) } });
}

var AcousticsService::summary() const
{
    std::lock_guard<std::mutex> lock(stateMutex);
    return pr::makeObject({ { "available", compiledIn }, { "enabled", isEnabled }, { "hall", cfg.hall }, { "mode", cfg.mode },
                            { "sources", static_cast<int>(view.size()) },
                            { "cpuLoad", static_cast<double>(engine.acousticsLoad()) } });
}

// ---- library operations (opMutex held) -----------------------------------------------------------------------------
#if DELTA_WITH_ACOUSTICS
namespace
{
String listPositionsString(dacoust_live* l)
{
    char buf[8192];
    dacoust_live_list_positions(l, buf, static_cast<int>(sizeof buf));
    return String(juce::CharPointer_UTF8(buf));
}
} // namespace
#endif

[[noreturn]] static void failUnavailable()
{
    pr::fail(pr::err::acousticsUnavailable, "this engine was built without DELTA Acoustics (cmake -DDELTA_ACOUSTICS_DIR=<delta-acoustics>)");
}

void AcousticsService::enableLocked()
{
#if DELTA_WITH_ACOUSTICS
    if (live != nullptr)
        return;
    if (!presetsDir.getChildFile("halls").isDirectory())
        pr::fail(pr::err::acousticsError, "acoustics presets not found at '" + presetsDir.getFullPathName()
                                              + "' (start the engine with --acoustics-dir <delta-acoustics checkout>)");
    const Config c = configCopy();
    auto lv = std::make_unique<Live>();
    char err[512] = { 0 };
    const double sr = engine.sampleRate();
    lv->l = dacoust_live_create(presetsDir.getFullPathName().toRawUTF8(), c.hall.toRawUTF8(),
                                c.mix.isEmpty() ? nullptr : c.mix.toRawUTF8(), c.mode.toRawUTF8(), static_cast<float>(sr),
                                std::max(512, engine.maxBlockSize()), err, static_cast<int>(sizeof err));
    if (lv->l == nullptr)
        pr::fail(pr::err::acousticsError, "cannot create the hall '" + c.hall + "': " + libMessage(err));
    dacoust_live_set_balance(lv->l, c.directDb, c.earlyDb, c.lateDb);
    dacoust_live_set_wet(lv->l, c.wetDb);
    live = std::move(lv);
    liveRate = sr;
    failed.clear();
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        positions = juce::StringArray::fromLines(listPositionsString(live->l));
        lastError = {};
    }
    reconcileLocked(); // attach the sources of the loaded instruments before the audio thread sees the sink
    if (!engine.setAcousticsSink(live.get()))
    {
        (void) live.release(); // audio thread appears stuck: leak rather than free in use
        attached.clear();
        pr::fail(pr::err::internal, "audio thread did not leave its callback");
    }
    std::lock_guard<std::mutex> lock(stateMutex);
    isEnabled = true;
    cfg.enabled = true;
#else
    failUnavailable();
#endif
}

void AcousticsService::disableLocked()
{
    if (live == nullptr)
        return;
    const bool quiet = engine.setAcousticsSink(nullptr); // the audio thread no longer calls into the library after this
    for (auto& [token, a] : attached)
        if (engine.acousticsRoute(a.slot) == a.id)
            engine.setAcousticsRoute(a.slot, -1);
    attached.clear();
    if (!quiet)
        (void) live.release(); // audio thread stuck: leak rather than destroy while it may be inside process
    live.reset();
    std::lock_guard<std::mutex> lock(stateMutex);
    view.clear();
    positions.clear();
    isEnabled = false;
    cfg.enabled = false;
}

void AcousticsService::rebuildLocked()
{
    // Sample rate changed (device switch): the library object is fixed to its rate, so build a new one.
    const bool wasLive = live != nullptr;
    disableLocked();
    if (wasLive)
        try { enableLocked(); }
        catch (const pr::ProtocolError& e)
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            lastError = "rebuild after a device change failed: " + e.error.message;
        }
}

bool AcousticsService::attachLocked(const String& token, const AcousticsPlacement& p, int slot, String& error)
{
#if DELTA_WITH_ACOUSTICS
    const int id = dacoust_live_add_source(live->l, p.named() ? p.position.toRawUTF8() : nullptr, p.x, p.y, p.z, p.az, nullptr);
    if (id < 0)
    {
        error = libMessage(dacoust_live_last_error(live->l));
        if (error.isEmpty())
            error = "the library refused the source";
        return false;
    }
    Attached a;
    a.id = id;
    a.slot = slot;
    a.placed = p;
    attached[token] = a;
    engine.setAcousticsRoute(slot, id);
    return true;
#else
    (void) token; (void) p; (void) slot; (void) error;
    return false;
#endif
}

void AcousticsService::detachLocked(const String& token)
{
#if DELTA_WITH_ACOUSTICS
    auto it = attached.find(token);
    if (it == attached.end())
        return;
    if (engine.acousticsRoute(it->second.slot) == it->second.id)
        engine.setAcousticsRoute(it->second.slot, -1); // dry again before the source goes away
    dacoust_live_remove_source(live->l, it->second.id);
    attached.erase(it);
#else
    (void) token;
#endif
}

void AcousticsService::reconcileLocked()
{
#if DELTA_WITH_ACOUSTICS
    if (live == nullptr)
        return;

    if (std::abs(engine.sampleRate() - liveRate) > 0.5)
    {
        rebuildLocked();
        if (live == nullptr)
            return;
    }

    const Config c = configCopy();

    // 1. sources whose instrument is gone, or whose placement was removed; keep routes in step with slot changes
    for (auto it = attached.begin(); it != attached.end();)
    {
        const auto slot = controller.slotOf(it->first);
        if (!slot || c.sources.find(it->first) == c.sources.end())
        {
            const String token = it->first;
            ++it;
            detachLocked(token);
            continue;
        }
        if (*slot != it->second.slot)
        {
            if (engine.acousticsRoute(it->second.slot) == it->second.id)
                engine.setAcousticsRoute(it->second.slot, -1);
            it->second.slot = *slot;
        }
        if (engine.acousticsRoute(*slot) != it->second.id)
            engine.setAcousticsRoute(*slot, it->second.id); // e.g. the instrument was re-prepared (detach clears the route)
        ++it;
    }

    // 2. new sources for loaded instruments
    for (auto& [token, p] : c.sources)
    {
        if (attached.count(token) != 0 || failed.count(token) != 0)
            continue;
        const auto slot = controller.slotOf(token);
        if (!slot)
            continue;
        String error;
        if (!attachLocked(token, p, *slot, error))
        {
            failed[token] = error;
            std::lock_guard<std::mutex> lock(stateMutex);
            lastError = "source '" + token + "': " + error;
        }
    }

    // 3. moves the library could not take yet (hand-off pending)
    for (auto& [token, a] : attached)
    {
        if (!a.pending)
            continue;
        if (dacoust_live_move_source(live->l, a.id, a.pending->x, a.pending->y, a.pending->z, a.pending->az) == 0)
        {
            a.placed = *a.pending;
            a.pending.reset();
            continue;
        }
        const String why = libMessage(dacoust_live_last_error(live->l));
        if (why.containsIgnoreCase("pending") && ++a.tries < maxMoveTries)
            continue;
        a.pending.reset();
        std::lock_guard<std::mutex> lock(stateMutex);
        lastError = "source '" + token + "': move failed: " + (why.isEmpty() ? String("hand-off did not complete") : why);
    }

    dacoust_live_collect(live->l);

    std::lock_guard<std::mutex> lock(stateMutex);
    view.clear();
    for (auto& [token, a] : attached)
        view[token] = { a.id, a.slot, a.pending.has_value(), a.placed };
#endif
}

// ---- commands -------------------------------------------------------------------------------------------------------
var AcousticsService::enable(const std::optional<String>& hall, const std::optional<String>& mix,
                             const std::optional<String>& mode)
{
    if (!compiledIn)
        failUnavailable();
    if (mode && !validMode(*mode))
        pr::fail(pr::err::invalidField, "'mode' must be \"compose\", \"mix\" or \"render\"");
    if (hall && hall->isEmpty())
        pr::fail(pr::err::invalidField, "'hall' must not be empty");
    bool alreadyLive;
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        alreadyLive = isEnabled;
    }
    if (alreadyLive)
    {
        if (hall || mix || mode)
            return hallSet(hall ? *hall : configCopy().hall, mix, mode);
        return status();
    }

    std::lock_guard<std::mutex> opLock(opMutex);
    const Config backup = configCopy();
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        if (hall) cfg.hall = *hall;
        if (mix) cfg.mix = *mix;
        if (mode) cfg.mode = *mode;
    }
    try { enableLocked(); }
    catch (...)
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        cfg = backup;
        throw;
    }
    persist();
    return status();
}

var AcousticsService::disable()
{
    if (!compiledIn)
        failUnavailable();
    {
        std::lock_guard<std::mutex> opLock(opMutex);
        disableLocked();
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            cfg.enabled = false;
        }
        persist();
    }
    return status();
}

void AcousticsService::stop()
{
    std::lock_guard<std::mutex> opLock(opMutex);
    disableLocked();
}

var AcousticsService::hallSet(const String& hall, const std::optional<String>& mix, const std::optional<String>& mode)
{
    if (!compiledIn)
        failUnavailable();
    if (hall.isEmpty())
        pr::fail(pr::err::invalidField, "'hall' must not be empty");
    if (mode && !validMode(*mode))
        pr::fail(pr::err::invalidField, "'mode' must be \"compose\", \"mix\" or \"render\"");
    {
        std::lock_guard<std::mutex> opLock(opMutex);
#if DELTA_WITH_ACOUSTICS
        if (live != nullptr)
        {
            char err[512] = { 0 };
            if (dacoust_live_set_hall(live->l, hall.toRawUTF8(), mix ? mix->toRawUTF8() : nullptr,
                                      mode ? mode->toRawUTF8() : nullptr, err, static_cast<int>(sizeof err)) != 0)
                pr::fail(pr::err::acousticsError, "cannot switch to hall '" + hall + "': " + libMessage(err)
                                                      + " (the previous hall keeps running)");
            failed.clear(); // a named position may exist in the new hall
            std::lock_guard<std::mutex> lock(stateMutex);
            positions = juce::StringArray::fromLines(listPositionsString(live->l));
        }
#endif
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            cfg.hall = hall;
            if (mix) cfg.mix = *mix;
            if (mode) cfg.mode = *mode;
            lastError = {};
        }
        persist();
    }
    return status();
}

var AcousticsService::sourceSet(const String& token, const AcousticsPlacement& p)
{
    if (!compiledIn)
        failUnavailable();
    bool pendingMove = false, isAttached = false;
    {
        std::lock_guard<std::mutex> opLock(opMutex);
#if DELTA_WITH_ACOUSTICS
        const auto slot = controller.slotOf(token);
        if (live != nullptr && slot)
        {
            auto it = attached.find(token);
            String error;
            if (it == attached.end())
            {
                if (!attachLocked(token, p, *slot, error))
                    pr::fail(pr::err::invalidField, "cannot place '" + token + "': " + error);
            }
            else if (it->second.placed.named() && p.named() && it->second.placed.position == p.position && !it->second.pending)
            {
                // already there
            }
            else if (p.named() || it->second.placed.named())
            {
                // A named position (or leaving one) is a new source: the old one is removed once the new one is routed.
                const int oldId = it->second.id;
                const int id = dacoust_live_add_source(live->l, p.named() ? p.position.toRawUTF8() : nullptr, p.x, p.y, p.z, p.az, nullptr);
                if (id < 0)
                    pr::fail(pr::err::invalidField, "cannot place '" + token + "': " + libMessage(dacoust_live_last_error(live->l)));
                it->second.id = id;
                it->second.slot = *slot;
                it->second.placed = p;
                it->second.pending.reset();
                engine.setAcousticsRoute(*slot, id);
                dacoust_live_remove_source(live->l, oldId);
            }
            else
            {
                auto& a = it->second;
                if (dacoust_live_move_source(live->l, a.id, p.x, p.y, p.z, p.az) == 0)
                {
                    a.placed = p;
                    a.pending.reset();
                }
                else
                {
                    const String why = libMessage(dacoust_live_last_error(live->l));
                    if (!why.containsIgnoreCase("pending"))
                        pr::fail(pr::err::invalidField, "cannot move '" + token + "': " + why);
                    a.pending = p; // retried by the tick thread; the newest target wins
                    a.tries = 0;
                }
            }
        }
#endif
        failed.erase(token);
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            cfg.sources[token] = p;
        }
        auto it = attached.find(token);
        isAttached = it != attached.end();
        pendingMove = isAttached && it->second.pending.has_value();
        if (isAttached)
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            view[token] = { it->second.id, it->second.slot, pendingMove, it->second.placed };
        }
        persist();
    }
    return pr::makeObject({ { "token", token }, { "placement", p.toVar() }, { "attached", isAttached },
                            { "pendingMove", pendingMove }, { "enabled", isEnabledNow() } });
}

var AcousticsService::sourceRemove(const String& token)
{
    if (!compiledIn)
        failUnavailable();
    bool removed;
    {
        std::lock_guard<std::mutex> opLock(opMutex);
        failed.erase(token);
        detachLocked(token);
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            removed = cfg.sources.erase(token) > 0;
            view.erase(token);
        }
        persist();
    }
    return pr::makeObject({ { "token", token }, { "removed", removed } });
}

var AcousticsService::balanceSet(float directDb, float earlyDb, float lateDb, std::optional<float> wetDb)
{
    if (!compiledIn)
        failUnavailable();
    {
        std::lock_guard<std::mutex> opLock(opMutex);
        float wet;
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            cfg.directDb = directDb;
            cfg.earlyDb = earlyDb;
            cfg.lateDb = lateDb;
            if (wetDb)
                cfg.wetDb = *wetDb;
            wet = cfg.wetDb;
        }
#if DELTA_WITH_ACOUSTICS
        if (live != nullptr)
        {
            dacoust_live_set_balance(live->l, directDb, earlyDb, lateDb);
            dacoust_live_set_wet(live->l, wet);
        }
#else
        (void) wet;
#endif
        persist();
    }
    return status();
}

// ---- templates --------------------------------------------------------------------------------------------------------
var AcousticsService::exportConfig(const std::optional<juce::StringArray>& tokens) const
{
    if (!compiledIn)
        return {};
    const Config c = configCopy();
    if (!c.enabled && c.sources.empty())
        return {};
    return configToVar(c.enabled, c.hall, c.mix, c.mode, { c.directDb, c.earlyDb, c.lateDb, c.wetDb }, c.sources, tokens);
}

String AcousticsService::applyConfig(const var& block)
{
    if (!compiledIn)
        return "this engine was built without DELTA Acoustics; the template's acoustics block was ignored";
    if (auto err = validateConfig(block); err.isNotEmpty())
        return err;

    bool enabledGiven, hallGiven, balanceGiven, wetGiven, mixGiven, modeGiven, enabled = false;
    String hall = defaultHall, mix, mode = defaultMode;
    BalanceDb bal;
    std::map<String, AcousticsPlacement> sources;
    parseConfigBlock(block, enabledGiven, hallGiven, balanceGiven, wetGiven, hall, mix, mode, mixGiven, modeGiven, enabled, bal, sources);

    String problems;
    auto note = [&](const String& m) { problems << (problems.isEmpty() ? "" : "; ") << m; };
    try
    {
        if (balanceGiven)
        {
            const auto cur = configCopy();
            balanceSet(bal.direct, bal.early, bal.late, wetGiven ? std::optional<float>(bal.wet) : std::optional<float>(cur.wetDb));
        }
        const bool live = isEnabledNow();
        if (live && (hallGiven || mixGiven || modeGiven))
            hallSet(hallGiven ? hall : configCopy().hall, mixGiven ? std::optional<String>(mix) : std::nullopt,
                    modeGiven ? std::optional<String>(mode) : std::nullopt);
        else if (!live && (hallGiven || mixGiven || modeGiven))
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            if (hallGiven) cfg.hall = hall;
            if (mixGiven) cfg.mix = mix;
            if (modeGiven) cfg.mode = mode;
        }
        for (auto& [token, p] : sources)
            try { sourceSet(token, p); }
            catch (const pr::ProtocolError& e) { note(e.error.message); }
        if (enabledGiven && enabled && !live)
            enable(std::nullopt, std::nullopt, std::nullopt);
        else if (enabledGiven && !enabled && live)
            disable();
        else
            persist();
    }
    catch (const pr::ProtocolError& e) { note(e.error.message); }
    return problems;
}

} // namespace delta
