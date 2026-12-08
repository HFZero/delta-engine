#include "Master.h"
#include "StateStore.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>

namespace delta
{

using juce::String;
using juce::var;
namespace pr = protocol;

namespace
{
constexpr const char* stateFormat = "delta-engine-master-state";
constexpr float dbFloor = -150.0f;

inline float linToDb(double lin) noexcept
{
    if (!(lin > 1e-7))
        return dbFloor;
    return std::max(dbFloor, static_cast<float>(20.0 * std::log10(lin)));
}

inline float dbToLin(float db) noexcept
{
    return std::isinf(db) && db < 0 ? 0.0f : std::pow(10.0f, db / 20.0f);
}

inline void atomicMax(std::atomic<float>& a, float v) noexcept
{
    float cur = a.load(std::memory_order_relaxed);
    while (v > cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {}
}

inline void atomicMin(std::atomic<float>& a, float v) noexcept
{
    float cur = a.load(std::memory_order_relaxed);
    while (v < cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {}
}
} // namespace

// ---- MasterBus -----------------------------------------------------------------------------------------------------
void MasterBus::Acc::reset() noexcept
{
    for (int c = 0; c < maxChannels; ++c)
    {
        peak[c].store(0.0f, std::memory_order_relaxed);
        sumSq[c].store(0.0, std::memory_order_relaxed);
    }
    count.store(0, std::memory_order_relaxed);
    minGain.store(1.0f, std::memory_order_relaxed);
}

MasterBus::MasterBus()
{
    prepare(48000.0);
}

void MasterBus::prepare(double sampleRate)
{
    releaseCoef.store(static_cast<float>(std::exp(-1.0 / (static_cast<double>(releaseMs) * 0.001 * sampleRate))));
}

void MasterBus::setGainDb(float db)
{
    targetGain.store(std::isinf(db) && db < 0 ? 0.0f : dbToLin(std::clamp(db, minGainDb, maxGainDb)));
}

void MasterBus::setLimiter(bool enabled, float ceilingDb)
{
    ceilingLin.store(dbToLin(std::clamp(ceilingDb, minCeilingDb, maxCeilingDb)));
    limiterOn.store(enabled);
}

MeterReading MasterBus::collect(Acc& a, bool reset) noexcept
{
    MeterReading m;
    m.channels = std::clamp(a.channels.load(std::memory_order_relaxed), 1, maxChannels);
    const auto n = reset ? a.count.exchange(0, std::memory_order_relaxed) : a.count.load(std::memory_order_relaxed);
    for (int c = 0; c < maxChannels; ++c)
    {
        const float pk = reset ? a.peak[c].exchange(0.0f, std::memory_order_relaxed) : a.peak[c].load(std::memory_order_relaxed);
        const double ss = reset ? a.sumSq[c].exchange(0.0, std::memory_order_relaxed) : a.sumSq[c].load(std::memory_order_relaxed);
        m.peakDb[c] = linToDb(pk);
        m.rmsDb[c] = n > 0 ? linToDb(std::sqrt(ss / static_cast<double>(n))) : dbFloor;
    }
    const float g = reset ? a.minGain.exchange(1.0f, std::memory_order_relaxed) : a.minGain.load(std::memory_order_relaxed);
    m.limiterGrMaxDb = g >= 1.0f ? 0.0f : -linToDb(g);
    return m;
}

MeterReading MasterBus::read(bool reset)
{
    auto m = collect(hold, reset);
    m.clips = reset ? clipCount.exchange(0, std::memory_order_relaxed) : clipCount.load(std::memory_order_relaxed);
    m.nonFinite = nonFiniteCount.load(std::memory_order_relaxed);
    return m;
}

MeterReading MasterBus::takeWindow()
{
    auto m = collect(window, true);
    m.clips = clipCount.load(std::memory_order_relaxed);
    m.nonFinite = nonFiniteCount.load(std::memory_order_relaxed);
    return m;
}

void MasterBus::process(float* const* out, int numChannels, int offset, int n) noexcept
{
    const int nc = std::min(numChannels, maxChannels);
    if (nc <= 0 || n <= 0)
        return;

    // ---- sanitizer: always on (independent of the limiter). NaN / inf / absurd values from a plugin or the reverb never reach
    //      gain, meters or the device. Detection is a branch-free count (vectorises); the fixing pass only runs on a bad block. ----
    for (int c = 0; c < nc; ++c)
    {
        float* x = out[c] + offset;
        int bad = 0;
        for (int i = 0; i < n; ++i)
            bad += !(std::fabs(x[i]) <= 1.0e6f);
        if (bad > 0)
        {
            for (int i = 0; i < n; ++i)
                if (!(std::fabs(x[i]) <= 1.0e6f))
                    x[i] = 0.0f;
            nonFiniteCount.fetch_add(static_cast<std::uint64_t>(bad), std::memory_order_relaxed);
        }
    }

    // ---- gain, smoothed linearly across the block ----
    const float target = targetGain.load(std::memory_order_relaxed);
    const float g0 = smoothedGain;
    if (g0 != target)
    {
        const float step = (target - g0) / static_cast<float>(n);
        for (int c = 0; c < nc; ++c)
        {
            float* x = out[c] + offset;
            float g = g0;
            for (int i = 0; i < n; ++i) { g += step; x[i] *= g; }
        }
        smoothedGain = target;
    }
    else if (target != 1.0f)
    {
        for (int c = 0; c < nc; ++c)
        {
            float* x = out[c] + offset;
            for (int i = 0; i < n; ++i) x[i] *= target;
        }
    }

    // ---- clip counter (before the limiter) ----
    std::uint64_t clips = 0;
    for (int c = 0; c < nc; ++c)
    {
        const float* x = out[c] + offset;
        for (int i = 0; i < n; ++i)
            clips += std::fabs(x[i]) > 1.0f ? 1u : 0u;
    }
    if (clips > 0)
        clipCount.fetch_add(clips, std::memory_order_relaxed);

    // ---- limiter: instant attack, exponential release, linked across channels, zero latency ----
    float blockMinGain = 1.0f;
    if (limiterOn.load(std::memory_order_relaxed))
    {
        const float ceil = ceilingLin.load(std::memory_order_relaxed);
        const float rel = releaseCoef.load(std::memory_order_relaxed);
        float red = limReduction; // 1 - gain, kept as its own state so the release really ends at unity
        for (int i = 0; i < n; ++i)
        {
            float peak = 0.0f;
            for (int c = 0; c < nc; ++c)
            {
                float& s = out[c][offset + i];
                peak = std::max(peak, std::fabs(s));
            }
            const float req = peak > ceil ? ceil / peak : 1.0f;
            red *= rel;
            if (red < 1.0e-6f)
                red = 0.0f;
            red = std::max(red, 1.0f - req);
            const float lg = 1.0f - red;
            blockMinGain = std::min(blockMinGain, lg);
            for (int c = 0; c < nc; ++c)
            {
                float& s = out[c][offset + i];
                s = std::clamp(s * lg, -ceil, ceil); // the clamp only absorbs rounding
            }
        }
        limReduction = red;
    }
    else
        limReduction = 0.0f;

    // ---- meters (after the limiter) ----
    for (Acc* a : { &hold, &window })
    {
        a->channels.store(nc, std::memory_order_relaxed);
        for (int c = 0; c < nc; ++c)
        {
            const float* x = out[c] + offset;
            float pk = 0.0f;
            double ss = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const float v = x[i];
                pk = std::max(pk, std::fabs(v));
                ss += static_cast<double>(v) * v;
            }
            atomicMax(a->peak[c], pk);
            a->sumSq[c].fetch_add(ss, std::memory_order_relaxed);
        }
        a->count.fetch_add(static_cast<std::uint64_t>(n), std::memory_order_relaxed);
        atomicMin(a->minGain, blockMinGain);
    }
}

// ---- MasterService -------------------------------------------------------------------------------------------------
var MasterService::meterToVar(const MeterReading& m)
{
    juce::Array<var> pk, rms;
    for (int c = 0; c < m.channels; ++c)
    {
        pk.add(static_cast<double>(m.peakDb[c]));
        rms.add(static_cast<double>(m.rmsDb[c]));
    }
    return pr::makeObject({ { "channels", m.channels }, { "peakDb", var(pk) }, { "rmsDb", var(rms) },
                            { "clipCount", static_cast<juce::int64>(m.clips) },
                            { "nonFiniteCount", static_cast<juce::int64>(m.nonFinite) },
                            { "limiterGrMaxDb", static_cast<double>(m.limiterGrMaxDb) } });
}

namespace
{
/** Reads a gain: number in [-100, +24] dB, or null / "-inf" = silence. Returns false with `why` on error. */
bool parseGain(const var& v, float& db, String& why)
{
    if (v.isVoid() || (v.isString() && v.toString().trim().equalsIgnoreCase("-inf")))
    {
        db = -std::numeric_limits<float>::infinity();
        return true;
    }
    if (!(v.isDouble() || v.isInt() || v.isInt64()))
    {
        why = "'db' must be a number of dB (-100..24), null or \"-inf\"";
        return false;
    }
    const double d = static_cast<double>(v);
    if (!std::isfinite(d) || d < MasterBus::minGainDb || d > MasterBus::maxGainDb)
    {
        why = "'db' must be within -100..24 dB (use null or \"-inf\" for silence)";
        return false;
    }
    db = static_cast<float>(d);
    return true;
}

bool parseCeiling(const var& v, float& db, String& why)
{
    if (!(v.isDouble() || v.isInt() || v.isInt64()) || !std::isfinite(static_cast<double>(v))
        || static_cast<double>(v) < MasterBus::minCeilingDb || static_cast<double>(v) > MasterBus::maxCeilingDb)
    {
        why = "'ceilingDb' must be a number within -24..0 dBFS";
        return false;
    }
    db = static_cast<float>(static_cast<double>(v));
    return true;
}

var gainToVar(float db) { return std::isinf(db) ? var() : var(static_cast<double>(db)); }
} // namespace

var MasterService::summary()
{
    float g, c;
    bool en;
    {
        std::lock_guard<std::mutex> lock(mutex);
        g = gainDb; en = limiterEnabled; c = ceilingDb;
    }
    const auto m = bus.read(false);
    return pr::makeObject({ { "gainDb", gainToVar(g) }, { "muted", std::isinf(g) },
                            { "limiter", pr::makeObject({ { "enabled", en }, { "ceilingDb", static_cast<double>(c) },
                                                          { "latencySamples", MasterBus::limiterLatencySamples },
                                                          { "grMaxDb", static_cast<double>(m.limiterGrMaxDb) } }) },
                            { "meter", meterToVar(m) } });
}

var MasterService::gainSet(const var& request)
{
    if (!request.isObject() || !request.hasProperty("db")) // an explicit null is a valid value (silence)
        pr::fail(pr::err::missingField, "missing field 'db'");
    float db = 0;
    String why;
    if (!parseGain(request["db"], db, why))
        pr::fail(pr::err::invalidField, why);
    {
        std::lock_guard<std::mutex> lock(mutex);
        gainDb = db;
    }
    bus.setGainDb(db);
    persist();
    return summary();
}

var MasterService::limiterSet(const var& request)
{
    const auto enabled = pr::optBool(request, "enabled");
    if (!enabled)
        pr::fail(pr::err::missingField, "missing field 'enabled'");
    float ceil;
    {
        std::lock_guard<std::mutex> lock(mutex);
        ceil = ceilingDb;
    }
    if (pr::has(request, "ceilingDb"))
    {
        String why;
        if (!parseCeiling(request["ceilingDb"], ceil, why))
            pr::fail(pr::err::invalidField, why);
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        limiterEnabled = *enabled;
        ceilingDb = ceil;
    }
    bus.setLimiter(*enabled, ceil);
    persist();
    return summary();
}

var MasterService::meter(bool reset)
{
    return meterToVar(bus.read(reset));
}

var MasterService::exportConfig() const
{
    std::lock_guard<std::mutex> lock(mutex);
    return pr::makeObject({ { "gainDb", gainToVar(gainDb) },
                            { "limiter", pr::makeObject({ { "enabled", limiterEnabled }, { "ceilingDb", static_cast<double>(ceilingDb) } }) } });
}

String MasterService::validateConfig(const var& b)
{
    if (!b.isObject())
        return "'master' must be an object";
    String why;
    float tmp;
    if (b.hasProperty("gainDb") && !parseGain(b["gainDb"], tmp, why))
        return why.replace("'db'", "'gainDb'");
    if (b.hasProperty("limiter"))
    {
        const var l = b["limiter"];
        if (!l.isObject())
            return "'limiter' must be an object";
        if (l.hasProperty("enabled") && !l["enabled"].isBool())
            return "'limiter.enabled' must be a boolean";
        if (l.hasProperty("ceilingDb") && !parseCeiling(l["ceilingDb"], tmp, why))
            return "limiter: " + why;
    }
    return {};
}

String MasterService::applyConfig(const var& b)
{
    if (auto err = validateConfig(b); err.isNotEmpty())
        return err;
    float g;
    bool en;
    float c;
    {
        std::lock_guard<std::mutex> lock(mutex);
        g = gainDb; en = limiterEnabled; c = ceilingDb;
    }
    String why;
    if (b.hasProperty("gainDb"))
        parseGain(b["gainDb"], g, why);
    if (b.hasProperty("limiter"))
    {
        const var l = b["limiter"];
        if (l.hasProperty("enabled"))
            en = static_cast<bool>(l["enabled"]);
        if (l.hasProperty("ceilingDb"))
            parseCeiling(l["ceilingDb"], c, why);
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        gainDb = g; limiterEnabled = en; ceilingDb = c;
    }
    bus.setGainDb(g);
    bus.setLimiter(en, c);
    persist();
    return {};
}

juce::File MasterService::stateFile() const
{
    return store.directory().getChildFile("master.json");
}

void MasterService::persist() const
{
    var doc = exportConfig();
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

String MasterService::restore()
{
    const auto file = stateFile();
    if (!file.existsAsFile())
        return {};
    var doc;
    if (!juce::JSON::parse(file.loadFileAsString(), doc).wasOk() || !doc.isObject())
        return "cannot read " + file.getFullPathName() + " (not valid JSON); master settings stay at their defaults";
    if (doc["format"].toString() != stateFormat)
        return file.getFullPathName() + ": format must be \"" + String(stateFormat) + "\"; master settings stay at their defaults";
    if (auto err = applyConfig(doc); err.isNotEmpty())
        return file.getFullPathName() + ": " + err + "; master settings stay at their defaults";
    return {};
}

} // namespace delta
