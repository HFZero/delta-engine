#include "Acoustics.h"

#if DELTA_WITH_ACOUSTICS
 #include "dacoust_live.h"
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <thread>

namespace delta
{

using juce::String;
using juce::var;
namespace pr = protocol;

namespace
{
constexpr const char* stateFormat = "delta-acoustics-state";
constexpr const char* sceneFormat = "delta-acoustics-scene";
#if DELTA_WITH_ACOUSTICS
constexpr int maxMoveTries = 500; // x 20 ms = 10 s of waiting for the audio thread to take a scene
#endif

bool validMode(const String& m) { return m == "compose" || m == "mix" || m == "render"; }

bool finiteIn(double v, double lo, double hi) { return std::isfinite(v) && v >= lo && v <= hi; }

#if DELTA_WITH_ACOUSTICS
String libMessage(const char* s) { return s != nullptr && *s != 0 ? String(juce::CharPointer_UTF8(s)) : String(); }

/** Adds a source to the library, point or section (dacoust_live >= 1.4: dacoust_live_add_source_ext; a point is identical to add_source_ex). */
int addToLibrary(dacoust_live* l, const AcousticsPlacement& p)
{
    const auto& e = p.extent;
    return dacoust_live_add_source_ext(l, p.named() ? p.position.toRawUTF8() : nullptr, p.x, p.y, p.z, p.az, p.el,
                                       p.directivity.isNotEmpty() && !p.named() ? p.directivity.toRawUTF8() : nullptr, e.width, e.depth, e.height, e.widthAxis,
                                       e.emitters, e.stereoIn ? 1 : 0);
}
#endif
} // namespace

// ---- placement ------------------------------------------------------------------------------------
var AcousticsPlacement::toVar() const
{
    auto withExtent = [this](var o) {
        if (!extent.any())
            return o;
        auto* d = o.getDynamicObject();
        d->setProperty("width", static_cast<double>(extent.width));
        d->setProperty("depth", static_cast<double>(extent.depth));
        d->setProperty("height", static_cast<double>(extent.height));
        d->setProperty("widthAxis", static_cast<double>(extent.widthAxis));
        d->setProperty("emitters", extent.emitters);
        d->setProperty("stereoIn", extent.stereoIn);
        return o;
    };
    if (named())
        return withExtent(pr::makeObject({ { "position", position } }));
    auto r4 = [](float v) { return std::round(static_cast<double>(v) * 1e4) / 1e4; }; // no float noise in replies / files
    auto o = pr::makeObject({ { "x", r4(x) }, { "y", r4(y) }, { "z", r4(z) }, { "az", r4(az) }, { "el", r4(el) } });
    if (directivity.isNotEmpty())
        o.getDynamicObject()->setProperty("directivity", directivity);
    return withExtent(o);
}

std::optional<AcousticsPlacement> AcousticsPlacement::fromVar(const var& v, String& error)
{
    AcousticsPlacement p;
    if (!v.isObject())
    {
        error = "placement must be an object {position} or {x, y, z, az}";
        return std::nullopt;
    }
    for (const char* k : { "width", "depth", "height" })
        if (v.hasProperty(k))
        {
            if (!(v[k].isDouble() || v[k].isInt() || v[k].isInt64()) || !finiteIn(v[k], 0.0, 40.0))
            {
                error = String("'") + k + "' must be a number of metres, 0..40 (extent of a section)";
                return std::nullopt;
            }
            (k[0] == 'w' ? p.extent.width : k[0] == 'd' ? p.extent.depth : p.extent.height) = static_cast<float>(static_cast<double>(v[k]));
        }
    if (v.hasProperty("widthAxis"))
    {
        if (!(v["widthAxis"].isDouble() || v["widthAxis"].isInt() || v["widthAxis"].isInt64()) || !finiteIn(v["widthAxis"], -100000.0, 100000.0))
        {
            error = "'widthAxis' must be a number (degrees)";
            return std::nullopt;
        }
        p.extent.widthAxis = static_cast<float>(static_cast<double>(v["widthAxis"]));
    }
    if (v.hasProperty("emitters"))
    {
        if (!(v["emitters"].isInt() || v["emitters"].isInt64()) || static_cast<int>(v["emitters"]) < 0 || static_cast<int>(v["emitters"]) > 8)
        {
            error = "'emitters' must be an integer 0..8 (0 = automatic)";
            return std::nullopt;
        }
        p.extent.emitters = static_cast<int>(v["emitters"]);
    }
    if (v.hasProperty("stereoIn"))
    {
        if (!v["stereoIn"].isBool())
        {
            error = "'stereoIn' must be true or false";
            return std::nullopt;
        }
        p.extent.stereoIn = static_cast<bool>(v["stereoIn"]);
    }
    const bool hasPos = v.hasProperty("position") && v["position"].toString().isNotEmpty();
    const bool hasXyz = v.hasProperty("x") || v.hasProperty("y") || v.hasProperty("z");
    if (hasPos == hasXyz)
    {
        error = "give either 'position' (a stage position name) or 'x','y','z' (and 'az', 'el')";
        return std::nullopt;
    }
    if (hasPos)
    {
        if (v.hasProperty("el"))
        {
            error = "'el' (elevation) goes with 'x','y','z', not with a stage position";
            return std::nullopt;
        }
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
    if (v.hasProperty("el") && (!(v["el"].isDouble() || v["el"].isInt() || v["el"].isInt64()) || !finiteIn(v["el"], -90.0, 90.0)))
    {
        error = "'el' must be a number (elevation in degrees, -90..90)";
        return std::nullopt;
    }
    p.x = static_cast<float>(static_cast<double>(v["x"]));
    p.y = static_cast<float>(static_cast<double>(v["y"]));
    p.z = static_cast<float>(static_cast<double>(v["z"]));
    if (v.hasProperty("directivity"))
    {
        if (!v["directivity"].isString())
        {
            error = "'directivity' must be a string (a name of directivity.json)";
            return std::nullopt;
        }
        p.directivity = v["directivity"].toString();
    }
    p.el = v.hasProperty("el") ? static_cast<float>(static_cast<double>(v["el"])) : 0.0f;
    p.az = v.hasProperty("az") ? static_cast<float>(static_cast<double>(v["az"])) : 0.0f;
    return p;
}

// ---- mic overrides, remaps, hall files ---------------------------------------------------------------------
namespace
{
double r4d(double v) { return std::round(v * 1e4) / 1e4; }
bool isNum(const var& v) { return v.isDouble() || v.isInt() || v.isInt64(); }
} // namespace

var AcousticsMic::toVar() const
{
    return pr::makeObject({ { "x", r4d(x) }, { "y", r4d(y) }, { "z", r4d(z) }, { "az", r4d(az) }, { "el", r4d(el) } });
}

std::optional<AcousticsMic> AcousticsMic::fromVar(const var& v, String& error)
{
    if (!v.isObject())
    {
        error = "a mic override must be an object {x, y, z, az, el}";
        return std::nullopt;
    }
    AcousticsMic m;
    float* dst[5] = { &m.x, &m.y, &m.z, &m.az, &m.el };
    const char* keys[5] = { "x", "y", "z", "az", "el" };
    for (int i = 0; i < 5; ++i)
    {
        const double lo = i < 3 ? -10000.0 : (i == 3 ? -100000.0 : -90.0), hi = i < 3 ? 10000.0 : (i == 3 ? 100000.0 : 90.0);
        if (!v.hasProperty(keys[i]) || !isNum(v[keys[i]]) || !finiteIn(v[keys[i]], lo, hi))
        {
            error = String("'") + keys[i] + "' must be a number (" + (i < 3 ? "metres" : (i == 3 ? "degrees" : "degrees, -90..90")) + ")";
            return std::nullopt;
        }
        *dst[i] = static_cast<float>(static_cast<double>(v[keys[i]]));
    }
    return m;
}

var AcousticsRemap::toVar() const
{
    return pr::makeObject({ { "token", token }, { "from", from.toVar() }, { "to", to.toVar() }, { "reason", reason } });
}

/** The parts of a hall file the engine needs to place sources: the source region ("event_region": xmin ymin zmin xmax ymax
    zmax) and the stage positions. */
struct AcousticsHallInfo
{
    struct Pos { String name; float x = 0, y = 0, z = 0, az = 0, el = 0; String instrument, directivity; };
    bool valid = false;
    bool hasRegion = false;
    float r[6] = { 0, 0, 0, 0, 0, 0 };
    std::vector<Pos> positions;

    const Pos* find(const String& n) const
    {
        for (auto& p : positions)
            if (p.name == n)
                return &p;
        return nullptr;
    }
    bool inside(float x, float y, float z) const
    {
        return x >= r[0] && y >= r[1] && z >= r[2] && x <= r[3] && y <= r[4] && z <= r[5];
    }
};

AcousticsHallInfo AcousticsService::readHall(const String& hall) const
{
    AcousticsHallInfo info;
    juce::File f;
    auto tryFile = [&](const juce::File& c) {
        if (f == juce::File() && c.existsAsFile())
            f = c;
    };
    if (juce::File::isAbsolutePath(hall))
    {
        tryFile(juce::File(hall));
        tryFile(juce::File(hall + ".json"));
    }
    else if (hall.contains(".json"))
    {
        tryFile(juce::File::getCurrentWorkingDirectory().getChildFile(hall));
        tryFile(presetsDir.getChildFile(hall));
        tryFile(presetsDir.getChildFile("halls").getChildFile(hall));
    }
    else
        tryFile(presetsDir.getChildFile("halls").getChildFile(hall + ".json"));
    if (f == juce::File())
        return info;
    var doc;
    if (juce::JSON::parse(f.loadFileAsString(), doc).failed() || !doc.isObject())
        return info;
    info.valid = true;
    const var er = doc["event_region"];
    if (er.isArray() && er.size() == 6)
    {
        bool ok = true;
        for (int i = 0; i < 6; ++i)
        {
            ok = ok && isNum(er[i]);
            info.r[i] = static_cast<float>(static_cast<double>(er[i]));
        }
        info.hasRegion = ok && info.r[0] <= info.r[3] && info.r[1] <= info.r[4] && info.r[2] <= info.r[5];
    }
    const var sp = doc["stage_positions"];
    if (sp.isObject())
        for (auto& prop : sp.getDynamicObject()->getProperties())
        {
            const var& v = prop.value;
            if (!v.isObject() || !isNum(v["x"]) || !isNum(v["y"]) || !isNum(v["z"]))
                continue;
            AcousticsHallInfo::Pos p;
            p.name = prop.name.toString();
            p.x = static_cast<float>(static_cast<double>(v["x"]));
            p.y = static_cast<float>(static_cast<double>(v["y"]));
            p.z = static_cast<float>(static_cast<double>(v["z"]));
            p.az = isNum(v["azimuth_deg"]) ? static_cast<float>(static_cast<double>(v["azimuth_deg"])) : 0.0f;
            p.el = isNum(v["elevation_deg"]) ? static_cast<float>(static_cast<double>(v["elevation_deg"])) : 0.0f;
            p.instrument = v["instrument"].toString();
            p.directivity = v["directivity"].toString();
            info.positions.push_back(p);
        }
    return info;
}

namespace
{
float dist3(float ax, float ay, float az, float bx, float by, float bz)
{
    return std::sqrt((ax - bx) * (ax - bx) + (ay - by) * (ay - by) + (az - bz) * (az - bz));
}

/** The hall's default stage position: the one nearest to the middle of the source region (the first one without a region). */
const AcousticsHallInfo::Pos* defaultPosition(const AcousticsHallInfo& h)
{
    if (h.positions.empty())
        return nullptr;
    if (!h.hasRegion)
        return &h.positions.front();
    const float cx = 0.5f * (h.r[0] + h.r[3]), cy = 0.5f * (h.r[1] + h.r[4]), cz = 0.5f * (h.r[2] + h.r[5]);
    const AcousticsHallInfo::Pos* best = nullptr;
    float bd = 0;
    for (auto& p : h.positions)
    {
        const float d = dist3(p.x, p.y, p.z, cx, cy, cz);
        if (best == nullptr || d < bd)
            best = &p, bd = d;
    }
    return best;
}

#if DELTA_WITH_ACOUSTICS
/** True when the library can rebuild a source placed like `p` in hall `h` (unknown hall file = assume yes). */
bool libraryFits(const AcousticsHallInfo& h, const AcousticsPlacement& p)
{
    if (!h.valid)
        return true;
    if (p.named())
        return h.find(p.position) != nullptr;
    return !h.hasRegion || h.inside(p.x, p.y, p.z);
}
#endif

/** The placement to use in hall `nh` for a source placed as `p` in hall `oh`. `reason` is empty when nothing changes.
    Named: the same name when the new hall has it, else its nearest position (to the old position's coordinates, else the hall's
    default). Coordinates: kept when inside the new hall's source region, else clamped into it (no region: kept). `forceDefault`
    (the safety net) puts every source on the hall's default stage position. */
AcousticsPlacement fitPlacement(const AcousticsHallInfo& oh, const AcousticsHallInfo& nh, const AcousticsPlacement& p, bool forceDefault, String& reason)
{
    reason = {};
    if (!nh.valid)
        return p;
    auto named = [](const AcousticsHallInfo::Pos& q) {
        AcousticsPlacement a;
        a.position = q.name;
        return a;
    };
    if (forceDefault)
        if (const auto* d = defaultPosition(nh))
        {
            reason = "placed at the default stage position '" + d->name + "' of the new hall";
            return named(*d);
        }
    if (p.named())
    {
        if (nh.find(p.position) != nullptr)
            return p;
        const auto* ref = oh.find(p.position);
        const AcousticsHallInfo::Pos* best = nullptr;
        float bd = 0;
        if (ref != nullptr)
            for (auto& q : nh.positions)
            {
                const float d = dist3(q.x, q.y, q.z, ref->x, ref->y, ref->z);
                if (best == nullptr || d < bd)
                    best = &q, bd = d;
            }
        else
            best = defaultPosition(nh);
        if (best != nullptr)
        {
            reason = "the new hall has no position '" + p.position + "'; moved to '" + best->name + "' (" + (ref != nullptr ? "nearest" : "default") + ")";
            return named(*best);
        }
        if (nh.hasRegion)
        {
            AcousticsPlacement c;
            c.x = 0.5f * (nh.r[0] + nh.r[3]);
            c.y = 0.5f * (nh.r[1] + nh.r[4]);
            c.z = 0.5f * (nh.r[2] + nh.r[5]);
            reason = "the new hall has no position '" + p.position + "' and no stage positions; moved to the middle of its source region";
            return c;
        }
        return p;
    }
    if (!nh.hasRegion || nh.inside(p.x, p.y, p.z))
        return p;
    AcousticsPlacement c = p;
    c.x = std::clamp(p.x, nh.r[0], nh.r[3]);
    c.y = std::clamp(p.y, nh.r[1], nh.r[4]);
    c.z = std::clamp(p.z, nh.r[2], nh.r[5]);
    reason = "outside the source region of the new hall; clamped into it";
    return c;
}
} // namespace

int AcousticsService::retryWhilePending(int budgetMs, int stepMs, const std::function<int(String&)>& call, String& message)
{
    const auto start = std::chrono::steady_clock::now();
    for (;;)
    {
        message = {};
        const int rc = call(message);
        if (rc == 0 || !message.containsIgnoreCase("pending"))
            return rc;
        if (std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(budgetMs))
            return rc;
        std::this_thread::sleep_for(std::chrono::milliseconds(std::max(1, stepMs)));
    }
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
    int parallelBegin(const float* const* inL, const float* const* inR, int numIn, int frames, int maxThreads) noexcept override
    {
        return dacoust_live_begin(l, inL, inR, numIn, frames, maxThreads);
    }
    void parallelRender(int k, int total) noexcept override { dacoust_live_render_sources(l, k, total); }
    void parallelFinish(float* outL, float* outR) noexcept override { dacoust_live_finish(l, outL, outR); }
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

struct Parsed
{
    bool enabledGiven = false, hallGiven = false, balanceGiven = false, wetGiven = false, mixGiven = false, modeGiven = false;
    bool micsFileGiven = false, micsGiven = false;
    bool enabled = false;
    String hall = AcousticsService::defaultHall, mix, mode = AcousticsService::defaultMode, micsFile;
    BalanceDb bal;
    std::map<String, AcousticsPlacement> sources;
    std::map<String, AcousticsMic> mics;
};

/** Parses the shared shape of acoustics.json, a template's "acoustics" block and a scene file into `r`.
    Returns "" or a message; on a message `r` is unspecified. */
static String parseConfigBlock(const var& b, Parsed& r)
{
    if (!b.isObject())
        return "'acoustics' must be an object";
    if (b.hasProperty("enabled"))
    {
        if (!b["enabled"].isBool())
            return "'enabled' must be a boolean";
        r.enabled = static_cast<bool>(b["enabled"]);
        r.enabledGiven = true;
    }
    if (b.hasProperty("hall"))
    {
        if (!b["hall"].isString() || b["hall"].toString().isEmpty())
            return "'hall' must be a non-empty string";
        r.hall = b["hall"].toString();
        r.hallGiven = true;
    }
    if (b.hasProperty("mix"))
    {
        if (!b["mix"].isString())
            return "'mix' must be a string";
        r.mix = b["mix"].toString();
        r.mixGiven = true;
    }
    if (b.hasProperty("mode"))
    {
        if (!b["mode"].isString() || !validMode(b["mode"].toString()))
            return "'mode' must be \"compose\", \"mix\" or \"render\"";
        r.mode = b["mode"].toString();
        r.modeGiven = true;
    }
    if (b.hasProperty("micsFile"))
    {
        if (!b["micsFile"].isString() || (b["micsFile"].toString().isNotEmpty() && !juce::File::isAbsolutePath(b["micsFile"].toString())))
            return "'micsFile' must be an absolute path (or an empty string)";
        r.micsFile = b["micsFile"].toString();
        r.micsFileGiven = true;
    }
    if (b.hasProperty("mics"))
    {
        const var mv = b["mics"];
        if (!mv.isObject())
            return "'mics' must be an object {name: {x, y, z, az, el}}";
        for (auto& prop : mv.getDynamicObject()->getProperties())
        {
            String err;
            const auto m = AcousticsMic::fromVar(prop.value, err);
            if (!m)
                return "'mics." + prop.name.toString() + "': " + err;
            r.mics[prop.name.toString()] = *m;
        }
        r.micsGiven = true;
    }
    if (b.hasProperty("balance"))
    {
        const var bv = b["balance"];
        if (!bv.isObject())
            return "'balance' must be an object {direct_db, early_db, late_db, wet_db?}";
        for (const char* k : { "direct_db", "early_db", "late_db" })
            if (!bv.hasProperty(k) || !(bv[k].isDouble() || bv[k].isInt() || bv[k].isInt64()) || !finiteIn(bv[k], -200.0, 60.0))
                return String("'balance.") + k + "' must be a number of dB (-200..60)";
        r.bal.direct = static_cast<float>(static_cast<double>(bv["direct_db"]));
        r.bal.early = static_cast<float>(static_cast<double>(bv["early_db"]));
        r.bal.late = static_cast<float>(static_cast<double>(bv["late_db"]));
        r.balanceGiven = true;
        if (bv.hasProperty("wet_db"))
        {
            if (!(bv["wet_db"].isDouble() || bv["wet_db"].isInt() || bv["wet_db"].isInt64()) || !finiteIn(bv["wet_db"], -200.0, 60.0))
                return "'balance.wet_db' must be a number of dB (-200..60)";
            r.bal.wet = static_cast<float>(static_cast<double>(bv["wet_db"]));
            r.wetGiven = true;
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
            r.sources[token] = *p;
        }
    }
    return {};
}

String AcousticsService::validateConfig(const var& block)
{
    Parsed r;
    return parseConfigBlock(block, r);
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
static var micsVar(const std::map<String, AcousticsMic>& mics)
{
    auto* o = new juce::DynamicObject();
    for (auto& [name, m] : mics)
        o->setProperty(name, m.toVar());
    return var(o);
}

static var configToVar(bool enabled, const String& hall, const String& mix, const String& mode, const String& micsFile,
                       const std::map<String, AcousticsMic>& mics, const BalanceDb& b,
                       const std::map<String, AcousticsPlacement>& sources, const std::optional<juce::StringArray>& only)
{
    return pr::makeObject({ { "enabled", enabled }, { "hall", hall }, { "mix", mix }, { "mode", mode },
                            { "micsFile", micsFile }, { "mics", micsVar(mics) },
                            { "balance", pr::makeObject({ { "direct_db", static_cast<double>(b.direct) }, { "early_db", static_cast<double>(b.early) },
                                                          { "late_db", static_cast<double>(b.late) }, { "wet_db", static_cast<double>(b.wet) } }) },
                            { "sources", sourcesVar(sources, only) } });
}

void AcousticsService::persist() const
{
    if (!compiledIn)
        return;
    const Config c = configCopy();
    var doc = configToVar(c.enabled, c.hall, c.mix, c.mode, c.micsFile, c.mics, { c.directDb, c.earlyDb, c.lateDb, c.wetDb }, c.sources, std::nullopt);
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
        Parsed pc;
        msg = parseConfigBlock(doc, pc);
        if (msg.isEmpty())
        {
            {
                std::lock_guard<std::mutex> lock(stateMutex);
                cfg.hall = pc.hall;
                cfg.mix = pc.mix;
                cfg.mode = pc.mode;
                cfg.micsFile = pc.micsFile;
                cfg.mics = std::move(pc.mics);
                cfg.directDb = pc.bal.direct;
                cfg.earlyDb = pc.bal.early;
                cfg.lateDb = pc.bal.late;
                cfg.wetDb = pc.bal.wet;
                cfg.sources = std::move(pc.sources);
                cfg.enabled = false;
            }
            if (pc.enabled)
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
        { "available", compiledIn }, { "enabled", isEnabled }, { "version", static_cast<juce::int64>(revision.load()) },
        { "libVersion", libVersion },
        { "hall", cfg.hall }, { "mix", cfg.mix }, { "mode", cfg.mode }, { "micsFile", cfg.micsFile }, { "mics", micsVar(cfg.mics) },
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

struct MicLine { String name, pattern; AcousticsMic m; };

/** Parses the library's "name x y z az el pattern" lines. */
std::vector<MicLine> readMics(dacoust_live* l)
{
    std::vector<MicLine> out;
    static thread_local char buf[32768];
    buf[0] = 0;
    dacoust_live_list_mics(l, buf, static_cast<int>(sizeof buf));
    for (auto& line : juce::StringArray::fromLines(String(juce::CharPointer_UTF8(buf))))
    {
        const auto t = juce::StringArray::fromTokens(line, " \t", "");
        if (t.size() < 7)
            continue;
        const int n = t.size();
        MicLine ml;
        ml.pattern = t[n - 1];
        ml.m.x = t[n - 6].getFloatValue();
        ml.m.y = t[n - 5].getFloatValue();
        ml.m.z = t[n - 4].getFloatValue();
        ml.m.az = t[n - 3].getFloatValue();
        ml.m.el = t[n - 2].getFloatValue();
        for (int i = 0; i < n - 6; ++i)
            ml.name << (i > 0 ? " " : "") << t[i];
        out.push_back(ml);
    }
    return out;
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
    if (c.micsFile.isNotEmpty())
    {
        err[0] = 0;
        if (dacoust_live_set_hall_ex(lv->l, c.hall.toRawUTF8(), c.micsFile.toRawUTF8(), nullptr, nullptr, err, static_cast<int>(sizeof err)) != 0)
            pr::fail(pr::err::acousticsError, "cannot use the mic file '" + c.micsFile + "': " + libMessage(err));
    }
    String droppedMics; // stored overrides the (possibly different) mic set no longer accepts
    std::vector<String> droppedNames;
    for (auto& [name, m] : c.mics)
    {
        err[0] = 0;
        if (dacoust_live_set_mic(lv->l, name.toRawUTF8(), m.x, m.y, m.z, m.az, m.el, err, static_cast<int>(sizeof err)) != 0)
        {
            droppedNames.push_back(name);
            droppedMics << (droppedMics.isEmpty() ? "" : "; ") << "mic '" << name << "': " << libMessage(err);
        }
    }
    dacoust_live_set_balance(lv->l, c.directDb, c.earlyDb, c.lateDb);
    dacoust_live_set_wet(lv->l, c.wetDb);
    live = std::move(lv);
    liveRate = sr;
    failed.clear();
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        positions = juce::StringArray::fromLines(listPositionsString(live->l));
        lastError = droppedMics.isEmpty() ? String() : "stored mic overrides dropped: " + droppedMics;
        for (auto& n : droppedNames)
            cfg.mics.erase(n);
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
    const int id = addToLibrary(live->l, p);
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
        if (dacoust_live_move_source_ex(live->l, a.id, a.pending->x, a.pending->y, a.pending->z, a.pending->az, a.pending->el) == 0)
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

void AcousticsService::switchHallLocked(const String& hall, const std::optional<String>& mix, const std::optional<String>& mode,
                                        const std::optional<String>& micsArg, std::vector<AcousticsRemap>& remaps)
{
    const Config cur = configCopy();
    const bool hallChanged = hall != cur.hall;
    // a mic file override belongs to its hall: kept while the hall stays, dropped on a change (as the library does)
    const String micsEff = micsArg ? *micsArg : (hallChanged ? String() : cur.micsFile);
    const bool micsChanged = micsEff != cur.micsFile;

    AcousticsHallInfo oldH, newH;
    std::map<String, AcousticsPlacement> plan; // changed placements, per token (cfg.sources is updated after the switch succeeded)
    std::map<String, String> reasons;
    std::function<void(bool)> makePlan = [&](bool forceDefault) {
        plan.clear();
        reasons.clear();
        if (!hallChanged || !newH.valid)
            return;
        for (auto& [token, p] : cur.sources)
        {
            String why;
            const auto to = fitPlacement(oldH, newH, p, forceDefault, why);
            if (why.isNotEmpty())
            {
                plan[token] = to;
                reasons[token] = why;
            }
        }
    };
    if (hallChanged)
    {
        oldH = readHall(cur.hall);
        newH = readHall(hall);
    }

    // A19: the layout relative to the mic array. Reference points of the array the sources leave and of the one they enter (the library reads
    // the mic files; mic overrides of the old hall count, the new hall has none). Without them (library not built in, unknown hall) the
    // older rule below applies (same-named stage position / clamped coordinates).
    bool haveRefs = false;
    float oldRef[3] = { 0, 0, 0 }, newRef[3] = { 0, 0, 0 };
    std::map<String, RelEntry> newRels; // cache entries of the placements made by this switch (committed with the plan)
#if DELTA_WITH_ACOUSTICS
    if (hallChanged && newH.valid && oldH.valid)
    {
        std::vector<dacoust_mic_override> ovs;
        std::vector<std::string> names;
        for (auto& [n, m] : cur.mics)
            names.push_back(n.toStdString());
        size_t k = 0;
        for (auto& [n, m] : cur.mics)
            ovs.push_back({ names[k++].c_str(), m.x, m.y, m.z, m.az, m.el });
        const auto dir = presetsDir.getFullPathName().toStdString();
        const String mixOld = cur.mix, modeOld = cur.mode;
        char e1[256] = { 0 }, e2[256] = { 0 };
        haveRefs = dacoust_array_ref(dir.c_str(), cur.hall.toRawUTF8(), cur.micsFile.toRawUTF8(), mixOld.toRawUTF8(), modeOld.toRawUTF8(), ovs.data(), static_cast<int>(ovs.size()), oldRef, e1, sizeof e1) == 0
                   && dacoust_array_ref(dir.c_str(), hall.toRawUTF8(), micsEff.toRawUTF8(), (mix ? *mix : cur.mix).toRawUTF8(), (mode ? *mode : cur.mode).toRawUTF8(), nullptr, 0, newRef, e2, sizeof e2) == 0;
    }
#endif
    auto relativeFit = [&](const String& token, const AcousticsPlacement& p, AcousticsPlacement& to, String& why) -> bool {
#if !DELTA_WITH_ACOUSTICS
        // without the library there are no array reference points (haveRefs stays false), so this is never reached
        juce::ignoreUnused(token, p, to, why, oldRef, newRef);
        return false;
#else
        // where the source stands now, in the old hall
        float x = p.x, y = p.y, z = p.z, az = p.az, el = p.el;
        String dir = p.directivity;
        if (p.named())
        {
            const auto* seat = oldH.find(p.position);
            if (seat == nullptr)
                return false;
            x = seat->x, y = seat->y, z = seat->z, az = seat->az, el = seat->el;
            dir = seat->directivity;
        }
        float rel[4];
        const auto cached = relCache.find(token);
        const bool useCache = cached != relCache.end() && cur.mics.empty() && !p.named() && cached->second.expected.x == p.x && cached->second.expected.y == p.y
                              && cached->second.expected.z == p.z && cached->second.expected.az == p.az && cached->second.expected.el == p.el;
        if (useCache)
            std::copy(cached->second.rel, cached->second.rel + 4, rel);
        else
            dacoust_stage_to_rel(oldRef, x, y, z, az, rel);
        float o[4], used = 0;
        const int pulled = dacoust_stage_from_rel(newRef, rel, newH.hasRegion ? newH.r : nullptr, o, &used);
        to = AcousticsPlacement();
        to.x = o[0], to.y = o[1], to.z = o[2], to.az = o[3], to.el = el;
        to.directivity = dir == "omni" ? String() : dir;
        why = "kept relative to the mic array (" + String(rel[0], 1) + " m at " + String(rel[1], 0) + " deg, facing " + String(rel[2], 0) + " deg off the array)";
        if (pulled != 0)
            why += "; pulled in to " + String(used, 1) + " m to fit the hall";
        RelEntry e;
        std::copy(rel, rel + 4, e.rel);
        e.expected = to;
        newRels[token] = e;
        return true;
#endif
    };
    auto makePlanRelative = [&](bool forceDefault) {
        plan.clear();
        reasons.clear();
        newRels.clear();
        if (!hallChanged || !newH.valid)
            return;
        for (auto& [token, p] : cur.sources)
        {
            AcousticsPlacement to;
            String why;
            if (!forceDefault && haveRefs && relativeFit(token, p, to, why))
            {
                if (to.named() == p.named() && !p.named() && to.x == p.x && to.y == p.y && to.z == p.z && to.az == p.az && to.el == p.el && to.directivity == p.directivity)
                    continue;
                plan[token] = to;
                reasons[token] = why;
                continue;
            }
            why = {};
            to = fitPlacement(oldH, newH, p, forceDefault, why);
            if (why.isNotEmpty())
            {
                plan[token] = to;
                reasons[token] = why;
            }
        }
    };
    makePlan = makePlanRelative;
    makePlan(false);

#if DELTA_WITH_ACOUSTICS
    if (live != nullptr)
    {
        // The library rebuilds every source in the new hall and refuses the whole switch for a source that does not fit
        // ("source outside the hall"). Take the misfits out first; they come back at their remapped placement below.
        auto detachMisfits = [&](bool all) {
            std::vector<String> tokens;
            for (auto& [token, a] : attached)
                if (all || !libraryFits(newH, a.placed))
                    tokens.push_back(token);
            for (auto& t : tokens)
                detachLocked(t);
        };
        if (hallChanged && newH.valid)
            detachMisfits(false);

        auto call = [&](String& msg) {
            char err[512] = { 0 };
            const int rc = dacoust_live_set_hall_ex(live->l, hall.toRawUTF8(), micsEff.toRawUTF8(), mix ? mix->toRawUTF8() : nullptr,
                                                    mode ? mode->toRawUTF8() : nullptr, err, static_cast<int>(sizeof err));
            if (rc != 0)
                msg = libMessage(err);
            return rc;
        };
        String msg;
        int rc = retryWhilePending(handoffBudgetMs, 20, call, msg);
        if (rc != 0 && hallChanged && msg.containsIgnoreCase("outside"))
        {
            // safety net: the region in the hall file was not the whole story; every source goes to the default position
            detachMisfits(true);
            makePlan(true);
            rc = retryWhilePending(handoffBudgetMs, 20, call, msg);
        }
        if (rc != 0)
        {
            failed.clear();
            reconcileLocked(); // the old hall keeps running: put the sources we took out back
            pr::fail(pr::err::acousticsError, "cannot switch to hall '" + hall + "': " + msg + " (the previous hall keeps running)");
        }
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
        cfg.micsFile = micsEff;
        if (hallChanged || micsChanged)
            cfg.mics.clear();
        if (hallChanged)
            for (auto& [token, e] : newRels)
                if (plan.count(token) != 0)
                    relCache[token] = e;
            // (a token without a changed placement keeps its entry; a stale one fails the `expected` test above)
        for (auto& [token, to] : plan)
        {
            AcousticsRemap rm;
            rm.token = token;
            rm.from = cfg.sources[token];
            rm.to = to;
            rm.reason = reasons[token];
            remaps.push_back(rm);
            cfg.sources[token] = to;
        }
        lastError = {};
    }
#if DELTA_WITH_ACOUSTICS
    if (live != nullptr)
    {
        for (auto& [token, to] : plan)
            detachLocked(token); // whatever the library still has for it (e.g. a pending move) is replaced at the new placement
        reconcileLocked();
    }
#endif
}

var AcousticsService::statusBodyWithRemaps(const std::vector<AcousticsRemap>& remaps)
{
    var body = status();
    juce::Array<var> arr;
    for (auto& r : remaps)
        arr.add(r.toVar());
    body.getDynamicObject()->setProperty("remapped", var(arr));
    return body;
}

var AcousticsService::hallSet(const String& hall, const std::optional<String>& mix, const std::optional<String>& mode,
                              const std::optional<String>& micsFile)
{
    if (!compiledIn)
        failUnavailable();
    if (hall.isEmpty())
        pr::fail(pr::err::invalidField, "'hall' must not be empty");
    if (mode && !validMode(*mode))
        pr::fail(pr::err::invalidField, "'mode' must be \"compose\", \"mix\" or \"render\"");
    if (micsFile && micsFile->isNotEmpty() && !juce::File::isAbsolutePath(*micsFile))
        pr::fail(pr::err::invalidField, "'micsFile' must be an absolute path");
    std::vector<AcousticsRemap> remaps;
    {
        std::lock_guard<std::mutex> opLock(opMutex);
        switchHallLocked(hall, mix, mode, micsFile, remaps);
        persist();
    }
    return statusBodyWithRemaps(remaps);
}

// ---- mics -------------------------------------------------------------------------------------------------------------
var AcousticsService::micListLocked()
{
#if DELTA_WITH_ACOUSTICS
    if (live == nullptr)
        pr::fail(pr::err::acousticsError, "acoustics is not enabled (acoustics.enable first)");
    const Config c = configCopy();
    juce::Array<var> arr;
    for (auto& ml : readMics(live->l))
    {
        auto o = ml.m.toVar();
        auto* d = o.getDynamicObject();
        d->setProperty("name", ml.name);
        d->setProperty("pattern", ml.pattern);
        d->setProperty("overridden", c.mics.count(ml.name) != 0);
        arr.add(o);
    }
    return pr::makeObject({ { "hall", c.hall }, { "mix", c.mix }, { "micsFile", c.micsFile }, { "mics", var(arr) } });
#else
    failUnavailable();
#endif
}

var AcousticsService::micList()
{
    if (!compiledIn)
        failUnavailable();
    std::lock_guard<std::mutex> opLock(opMutex);
    return micListLocked();
}

void AcousticsService::micSetLocked(const String& name, float x, float y, float z, std::optional<float> az, std::optional<float> el)
{
#if DELTA_WITH_ACOUSTICS
    if (live == nullptr)
        pr::fail(pr::err::acousticsError, "acoustics is not enabled (acoustics.enable first)");
    std::optional<AcousticsMic> now;
    for (auto& ml : readMics(live->l))
        if (ml.name == name)
            now = ml.m;
    if (!now)
        pr::fail(pr::err::invalidField, "unknown mic '" + name + "' in the current mix (acoustics.mic.list)");
    AcousticsMic m;
    m.x = x; m.y = y; m.z = z;
    m.az = az ? *az : now->az;
    m.el = el ? *el : now->el;
    auto call = [&](String& msg) {
        char err[512] = { 0 };
        const int rc = dacoust_live_set_mic(live->l, name.toRawUTF8(), m.x, m.y, m.z, m.az, m.el, err, static_cast<int>(sizeof err));
        if (rc != 0)
            msg = libMessage(err);
        return rc;
    };
    String msg;
    if (retryWhilePending(handoffBudgetMs, 20, call, msg) != 0)
        pr::fail(pr::err::acousticsError, "cannot set mic '" + name + "': " + msg + " (the previous mic set keeps running)");
    std::lock_guard<std::mutex> lock(stateMutex);
    cfg.mics[name] = m;
#else
    (void) name; (void) x; (void) y; (void) z; (void) az; (void) el;
#endif
}

void AcousticsService::micResetLocked()
{
#if DELTA_WITH_ACOUSTICS
    if (live != nullptr)
    {
        auto call = [&](String& msg) {
            char err[512] = { 0 };
            const int rc = dacoust_live_reset_mics(live->l, err, static_cast<int>(sizeof err));
            if (rc != 0)
                msg = libMessage(err);
            return rc;
        };
        String msg;
        if (retryWhilePending(handoffBudgetMs, 20, call, msg) != 0)
            pr::fail(pr::err::acousticsError, "cannot reset the mics: " + msg);
    }
#endif
    std::lock_guard<std::mutex> lock(stateMutex);
    cfg.mics.clear();
}

var AcousticsService::micSet(const String& name, float x, float y, float z, std::optional<float> az, std::optional<float> el)
{
    if (!compiledIn)
        failUnavailable();
    if (name.isEmpty())
        pr::fail(pr::err::invalidField, "'name' must not be empty");
    {
        std::lock_guard<std::mutex> opLock(opMutex);
        micSetLocked(name, x, y, z, az, el);
        persist();
        return micListLocked();
    }
}

var AcousticsService::micReset()
{
    if (!compiledIn)
        failUnavailable();
    std::lock_guard<std::mutex> opLock(opMutex);
    micResetLocked();
    persist();
    if (live != nullptr)
        return micListLocked();
    const Config c = configCopy();
    return pr::makeObject({ { "hall", c.hall }, { "mix", c.mix }, { "micsFile", c.micsFile }, { "mics", var(juce::Array<var>()) } });
}

String AcousticsService::applyMics(const std::map<String, AcousticsMic>& target)
{
    std::lock_guard<std::mutex> opLock(opMutex);
    if (configCopy().mics == target)
        return {};
    String problems;
    auto note = [&](const String& m) { problems << (problems.isEmpty() ? "" : "; ") << m; };
    try
    {
        if (live == nullptr)
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            cfg.mics = target;
        }
        else
        {
            if (!configCopy().mics.empty())
                micResetLocked();
            for (auto& [name, m] : target)
                try { micSetLocked(name, m.x, m.y, m.z, m.az, m.el); }
                catch (const pr::ProtocolError& e) { note(e.error.message); }
        }
    }
    catch (const pr::ProtocolError& e) { note(e.error.message); }
    persist();
    return problems;
}

var AcousticsService::positionsList()
{
    if (!compiledIn)
        failUnavailable();
    std::lock_guard<std::mutex> opLock(opMutex);
    const Config c = configCopy();
    const auto info = readHall(c.hall);
    juce::Array<var> arr;
    if (info.valid && !info.positions.empty())
    {
        for (auto& p : info.positions)
            arr.add(pr::makeObject({ { "name", p.name }, { "x", r4d(p.x) }, { "y", r4d(p.y) }, { "z", r4d(p.z) }, { "az", r4d(p.az) },
                                     { "el", r4d(p.el) }, { "instrument", p.instrument }, { "directivity", p.directivity } }));
    }
    else
    {
        std::lock_guard<std::mutex> lock(stateMutex); // hall file not readable: the names the library reported
        for (auto& n : positions)
            arr.add(pr::makeObject({ { "name", n } }));
    }
    var region;
    if (info.hasRegion)
        region = pr::makeObject({ { "min", pr::makeObject({ { "x", r4d(info.r[0]) }, { "y", r4d(info.r[1]) }, { "z", r4d(info.r[2]) } }) },
                                  { "max", pr::makeObject({ { "x", r4d(info.r[3]) }, { "y", r4d(info.r[4]) }, { "z", r4d(info.r[5]) } }) } });
    return pr::makeObject({ { "hall", c.hall }, { "sourceRegion", region }, { "positions", var(arr) } });
}

// ---- scenes ---------------------------------------------------------------------------------------------------------------
bool AcousticsService::validSceneName(const String& n)
{
    return n.isNotEmpty() && n.length() <= 64 && n.containsOnly("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-");
}

var AcousticsService::sceneSave(const String& name)
{
    if (!compiledIn)
        failUnavailable();
    if (!validSceneName(name))
        pr::fail(pr::err::invalidField, "'name' must be 1..64 characters of A-Z a-z 0-9 _ -");
    std::lock_guard<std::mutex> opLock(opMutex);
    const Config c = configCopy();
    var doc = configToVar(false, c.hall, c.mix, c.mode, c.micsFile, c.mics, { c.directDb, c.earlyDb, c.lateDb, c.wetDb }, c.sources, std::nullopt);
    auto* o = doc.getDynamicObject();
    o->removeProperty("enabled"); // a scene is the sound of the room, not whether it is switched on
    const String savedAt = juce::Time::getCurrentTime().toISO8601(true);
    o->setProperty("format", sceneFormat);
    o->setProperty("version", 1);
    o->setProperty("name", name);
    o->setProperty("savedAt", savedAt);
    const auto dir = sceneDir();
    if (!dir.createDirectory())
        pr::fail(pr::err::acousticsError, "cannot create " + dir.getFullPathName());
    const auto file = dir.getChildFile(name + ".json");
    String backupName;
    if (file.existsAsFile())
    {
        // never overwrite without keeping the old one: <name>.<timestamp>.bak (not matched by the *.json listing)
        const String stamp = juce::Time::getCurrentTime().formatted("%Y%m%dT%H%M%S");
        auto backup = dir.getChildFile(name + "." + stamp + ".bak");
        for (int i = 2; backup.exists(); ++i)
            backup = dir.getChildFile(name + "." + stamp + "-" + String(i) + ".bak");
        if (!file.copyFileTo(backup))
            pr::fail(pr::err::acousticsError, "cannot back up " + file.getFullPathName() + "; the scene was not overwritten");
        backupName = backup.getFileName();
    }
    juce::TemporaryFile tmp(file);
    if (!tmp.getFile().replaceWithText(juce::JSON::toString(doc, false)) || !tmp.overwriteTargetFileWithTemporary())
        pr::fail(pr::err::acousticsError, "cannot write " + file.getFullPathName());
    return pr::makeObject({ { "name", name }, { "path", file.getFullPathName() }, { "savedAt", savedAt },
                            { "overwritten", backupName.isNotEmpty() }, { "backup", backupName.isEmpty() ? var() : var(backupName) },
                            { "sources", static_cast<int>(c.sources.size()) } });
}

var AcousticsService::sceneList()
{
    if (!compiledIn)
        failUnavailable();
    juce::Array<var> arr;
    auto files = sceneDir().findChildFiles(juce::File::findFiles, false, "*.json");
    files.sort();
    for (auto& f : files)
    {
        const String name = f.getFileNameWithoutExtension();
        var doc;
        if (!validSceneName(name) || juce::JSON::parse(f.loadFileAsString(), doc).failed() || !doc.isObject()
            || doc["format"].toString() != sceneFormat)
            continue;
        arr.add(pr::makeObject({ { "name", name }, { "savedAt", doc["savedAt"] }, { "hall", doc["hall"] }, { "mode", doc["mode"] },
                                 { "sources", doc["sources"].isObject() ? doc["sources"].getDynamicObject()->getProperties().size() : 0 } }));
    }
    return pr::makeObject({ { "scenes", var(arr) } });
}

var AcousticsService::sceneLoad(const String& name)
{
    if (!compiledIn)
        failUnavailable();
    if (!validSceneName(name))
        pr::fail(pr::err::invalidField, "'name' must be 1..64 characters of A-Z a-z 0-9 _ -");
    const auto file = sceneDir().getChildFile(name + ".json");
    if (!file.existsAsFile())
        pr::fail(pr::err::acousticsError, "scene '" + name + "' not found (acoustics.scene.list)");
    var doc;
    if (juce::JSON::parse(file.loadFileAsString(), doc).failed() || !doc.isObject() || doc["format"].toString() != sceneFormat)
        pr::fail(pr::err::acousticsError, "scene '" + name + "' is damaged: not a delta-acoustics scene");
    Parsed pc;
    if (auto msg = parseConfigBlock(doc, pc); msg.isNotEmpty())
        pr::fail(pr::err::acousticsError, "scene '" + name + "' is damaged: " + msg);

    std::vector<AcousticsRemap> remaps;
    juce::Array<var> problems, removed;
    {
        std::lock_guard<std::mutex> opLock(opMutex);
        switchHallLocked(pc.hall, pc.mix.isEmpty() ? std::nullopt : std::optional<String>(pc.mix),
                         pc.mode.isEmpty() ? std::nullopt : std::optional<String>(pc.mode), std::optional<String>(pc.micsFile), remaps);
        persist();
    }
    if (auto m = applyMics(pc.mics); m.isNotEmpty())
        problems.add("mics: " + m);
    try { balanceSet(pc.bal.direct, pc.bal.early, pc.bal.late, pc.bal.wet); }
    catch (const pr::ProtocolError& e) { problems.add("balance: " + e.error.message); }

    AcousticsHallInfo hallInfo;
    {
        std::lock_guard<std::mutex> opLock(opMutex);
        hallInfo = readHall(pc.hall);
    }
    for (auto& [token, p] : pc.sources)
    {
        String why;
        const auto fitted = fitPlacement(hallInfo, hallInfo, p, false, why); // the hall file may have changed since the scene was saved
        if (why.isNotEmpty())
        {
            AcousticsRemap rm;
            rm.token = token; rm.from = p; rm.to = fitted; rm.reason = why;
            remaps.push_back(rm);
        }
        try { sourceSet(token, fitted); }
        catch (const pr::ProtocolError& e) { problems.add("source '" + token + "': " + e.error.message); }
    }
    std::vector<String> stale;
    {
        const Config c = configCopy();
        for (auto& [token, p] : c.sources)
            if (pc.sources.count(token) == 0)
                stale.push_back(token);
    }
    for (auto& token : stale)
    {
        sourceRemove(token); // the scene is a snapshot: placements it does not have are dropped (the instrument plays dry again)
        removed.add(token);
    }

    var body = statusBodyWithRemaps(remaps);
    auto* d = body.getDynamicObject();
    d->setProperty("scene", name);
    d->setProperty("removed", var(removed));
    d->setProperty("problems", var(problems));
    return body;
}

var AcousticsService::sourceSet(const String& token, const AcousticsPlacement& pIn)
{
    if (!compiledIn)
        failUnavailable();
    AcousticsPlacement p = pIn;
    if (!p.named() && p.directivity.isEmpty())
    {
        // a move keeps the directivity the source got from a hall switch (the library keeps it for the attached source as well)
        std::lock_guard<std::mutex> lock(stateMutex);
        const auto it = cfg.sources.find(token);
        if (it != cfg.sources.end() && !it->second.named())
            p.directivity = it->second.directivity;
    }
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
            else if (it->second.placed.named() && p.named() && it->second.placed.position == p.position && it->second.placed.extent == p.extent && !it->second.pending)
            {
                // already there
            }
            else if (p.named() || it->second.placed.named() || !(p.extent == it->second.placed.extent))
            {
                // A named position (or leaving one) is a new source: the old one is removed once the new one is routed.
                const int oldId = it->second.id;
                const int id = addToLibrary(live->l, p);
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
                if (dacoust_live_move_source_ex(live->l, a.id, p.x, p.y, p.z, p.az, p.el) == 0)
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
                            { "pendingMove", pendingMove }, { "enabled", isEnabledNow() },
                            { "elApplied", p.named() || p.el == 0.0f || kSourceElevationApplied } });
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
    return configToVar(c.enabled, c.hall, c.mix, c.mode, c.micsFile, c.mics, { c.directDb, c.earlyDb, c.lateDb, c.wetDb }, c.sources, tokens);
}

String AcousticsService::applyConfig(const var& block)
{
    if (!compiledIn)
        return "this engine was built without DELTA Acoustics; the template's acoustics block was ignored";
    if (auto err = validateConfig(block); err.isNotEmpty())
        return err;

    Parsed r;
    parseConfigBlock(block, r);

    String problems;
    auto note = [&](const String& m) { problems << (problems.isEmpty() ? "" : "; ") << m; };
    try
    {
        if (r.balanceGiven)
        {
            const auto cur = configCopy();
            balanceSet(r.bal.direct, r.bal.early, r.bal.late, r.wetGiven ? std::optional<float>(r.bal.wet) : std::optional<float>(cur.wetDb));
        }
        const bool live = isEnabledNow();
        if (r.hallGiven || r.mixGiven || r.modeGiven || r.micsFileGiven)
            hallSet(r.hallGiven ? r.hall : configCopy().hall, r.mixGiven ? std::optional<String>(r.mix) : std::nullopt,
                    r.modeGiven ? std::optional<String>(r.mode) : std::nullopt,
                    r.micsFileGiven ? std::optional<String>(r.micsFile) : std::nullopt);
        if (r.micsGiven)
            if (auto m = applyMics(r.mics); m.isNotEmpty())
                note(m);
        for (auto& [token, p] : r.sources)
            try { sourceSet(token, p); }
            catch (const pr::ProtocolError& e) { note(e.error.message); }
        if (r.enabledGiven && r.enabled && !live)
            enable(std::nullopt, std::nullopt, std::nullopt);
        else if (r.enabledGiven && !r.enabled && live)
            disable();
        else
            persist();
    }
    catch (const pr::ProtocolError& e) { note(e.error.message); }
    return problems;
}

} // namespace delta
