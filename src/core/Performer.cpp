#include <cmath>
#include "Performer.h"
#include "SamplerProcessor.h"
#include <algorithm>

namespace delta
{

using juce::String;
using juce::StringArray;
using juce::var;
namespace pr = protocol;

namespace
{
constexpr int composerDynamics = 11;
constexpr int composerVibrato = 1;
constexpr int micFirst = 109, micLast = 113;

int ccOf(const var& target, const char* what)
{
    if (!target.isObject())
        return -1;
    const var n = target["number"];
    if (!(n.isInt() || n.isInt64() || n.isDouble()))
        return -1;
    const int v = static_cast<int>(n);
    if (v < 0 || v > 127)
        pr::fail(pr::err::invalidField, String(what) + ": CC number must be 0..127");
    return v;
}

int intOr(const var& v, int def)
{
    return (v.isInt() || v.isInt64() || v.isDouble()) ? static_cast<int>(v) : def;
}

StringArray tokenList(const var& v)
{
    StringArray out;
    if (v.isString())
        out = PerformerService::splitPath(v.toString());
    else if (v.isArray())
        for (auto& item : *v.getArray())
        {
            if (!item.isString())
                pr::fail(pr::err::invalidField, "technique entries must be strings");
            out.addArray(PerformerService::splitPath(item.toString()));
        }
    else if (!v.isVoid())
        pr::fail(pr::err::invalidField, "'technique' must be a token path string or an array of tokens");
    return out;
}

var cc(int channel, int controller, int value)
{
    auto* o = new juce::DynamicObject();
    o->setProperty("type", "cc");
    o->setProperty("channel", channel);
    o->setProperty("controller", controller);
    o->setProperty("value", juce::jlimit(0, 127, value));
    return var(o);
}

/** Part `velocity_curve`: linear between the points, flat outside them; velocity 0 (a note-off) stays 0. */
int curveVelocity(const std::vector<std::pair<int, int>>& curve, int v)
{
    if (curve.empty() || v <= 0)
        return v;
    if (v <= curve.front().first)
        return curve.front().second;
    for (size_t i = 1; i < curve.size(); ++i)
        if (v <= curve[i].first)
        {
            const auto [x0, y0] = curve[i - 1];
            const auto [x1, y1] = curve[i];
            return juce::jlimit(1, 127, static_cast<int>(std::lround(y0 + (y1 - y0) * static_cast<double>(v - x0) / (x1 - x0))));
        }
    return curve.back().second;
}

var note(const char* type, juce::int64 at, int channel, int n, int velocity)
{
    auto* o = new juce::DynamicObject();
    o->setProperty("type", type);
    o->setProperty("at", at);
    o->setProperty("channel", channel);
    o->setProperty("note", n);
    o->setProperty("velocity", velocity);
    return var(o);
}

var withKs(var ev)
{
    ev.getDynamicObject()->setProperty("ks", true);
    return ev;
}

void setAt(var& ev, juce::int64 at) { ev.getDynamicObject()->setProperty("at", at); }
} // namespace

StringArray PerformerService::splitPath(const String& path)
{
    StringArray out;
    for (auto& t : StringArray::fromTokens(path, "_", ""))
        if (t.isNotEmpty())
            out.add(t);
    return out;
}

PerformerPart PerformerService::parsePart(const var& part, const juce::File& baseDir, StringArray& warnings) const
{
    if (!part.isObject())
        pr::fail(pr::err::invalidField, "parts[] entries must be objects");
    PerformerPart out;
    out.token = pr::requireToken(part);
    if (part["kind"].toString() == "sampler")
    {
        out.sampler = true; // the audio layer: needs no profile; plays `sound` events
        return out;
    }

    var profile = part["profile"];
    if (pr::has(part, "profilePath"))
    {
        const juce::File f = baseDir.getChildFile(part["profilePath"].toString()); // absolute paths stay as they are
        if (!f.existsAsFile())
            pr::fail(pr::err::invalidField, "profilePath not found: " + f.getFullPathName());
        profile = juce::JSON::parse(f);
    }
    if (!profile.isObject())
        pr::fail(pr::err::missingField, "part '" + out.token + "' needs 'profile' (object) or 'profilePath'");
    out.profileId = profile["profile_id"].toString();
    if (pr::has(part, "transpose"))
        out.transpose = static_cast<int>(pr::requireInt(part, "transpose", -48, 48));
    if (auto* tr = part["level_trim_db"].getDynamicObject())
        for (auto& nv : tr->getProperties())
            out.trimDb[nv.name.toString()] = static_cast<double>(nv.value);

    // Output stage: part fields win over the profile (`level_offset_db` number or {variant: dB}, `mix.width`,
    // `mix.native.output_pair`, `mix.native.parameters`, `mix.dynamics_cc1_range`).
    const var mix = profile["mix"];
    {
        var level = part["level_offset_db"];
        if (level.isVoid())
        {
            level = profile["level_offset_db"];
            if (level.isObject())
            {
                const juce::String variant = part["variant"].toString();
                level = variant.isEmpty() ? var() : level[juce::Identifier(variant)];
            }
        }
        if (level.isInt() || level.isInt64() || level.isDouble())
        {
            const double db = static_cast<double>(level);
            if (!(db >= -24.0 && db <= 24.0))
                pr::fail(pr::err::invalidField, "part '" + out.token + "': level_offset_db must be in -24..24");
            out.levelOffsetDb = db;
        }
        var width = part["width"];
        if (width.isVoid() && mix.isObject())
            width = mix["width"];
        if (width.isInt() || width.isInt64() || width.isDouble())
        {
            const double w = static_cast<double>(width);
            if (!(w >= 0.0 && w <= 2.0))
                pr::fail(pr::err::invalidField, "part '" + out.token + "': width must be in 0..2");
            out.width = w;
        }
        var pair = part["output_pair"];
        if (pair.isVoid() && mix.isObject() && mix["native"].isObject())
            pair = mix["native"]["output_pair"];
        if (pair.isInt() || pair.isInt64() || pair.isDouble())
        {
            const int pv = static_cast<int>(pair);
            if (pv < 1 || pv > 16)
                pr::fail(pr::err::invalidField, "part '" + out.token + "': output_pair must be 1..16");
            out.outputPair = pv;
        }
        var params = part["params"];
        if (!params.isObject() && mix.isObject() && mix["native"].isObject())
            params = mix["native"]["parameters"];
        if (auto* po = params.getDynamicObject())
            for (auto& nv : po->getProperties())
            {
                const double v = static_cast<double>(nv.value);
                if (!(v >= 0.0 && v <= 1.0))
                    pr::fail(pr::err::invalidField, "part '" + out.token + "': params values must be 0..1 (parameter " + nv.name.toString() + ")");
                out.pluginParams.emplace_back(nv.name.toString(), v);
            }
        if (part["init_cc"].isArray())
            for (auto& e : *part["init_cc"].getArray())
            {
                const int c = static_cast<int>(pr::requireInt(e, "controller", 0, 127));
                const int v = static_cast<int>(pr::requireInt(e, "value", 0, 127));
                out.initCc.emplace_back(c, v);
            }
        if (part["velocity_curve"].isArray())
        {
            // [[in, out], ...]: at least two points, `in` strictly rising, both 1..127; linear between points, held flat outside them
            int lastIn = 0;
            for (auto& pt : *part["velocity_curve"].getArray())
            {
                const auto* a = pt.getArray();
                if (a == nullptr || a->size() != 2 || !(a->getReference(0).isInt() || a->getReference(0).isInt64())
                    || !(a->getReference(1).isInt() || a->getReference(1).isInt64()))
                    pr::fail(pr::err::invalidField, "part '" + out.token + "': velocity_curve points must be [in, out] integers");
                const int in = static_cast<int>(a->getReference(0)), o = static_cast<int>(a->getReference(1));
                if (in < 1 || in > 127 || o < 1 || o > 127 || in <= lastIn)
                    pr::fail(pr::err::invalidField, "part '" + out.token + "': velocity_curve needs 1..127 values and rising inputs");
                lastIn = in;
                out.velocityCurve.emplace_back(in, o);
            }
            if (out.velocityCurve.size() < 2)
                pr::fail(pr::err::invalidField, "part '" + out.token + "': velocity_curve needs at least two points");
        }
        else if (!part["velocity_curve"].isVoid())
            pr::fail(pr::err::invalidField, "part '" + out.token + "': velocity_curve must be an array of [in, out]");
        var range = part["dynamics_range"];
        if (range.isVoid() && mix.isObject())
            range = mix["dynamics_cc1_range"];
        if (range.isArray())
        {
            if (range.getArray()->size() != 2)
                pr::fail(pr::err::invalidField, "part '" + out.token + "': dynamics range must be [low, high]");
            out.dynLo = intOr(range[0], 0);
            out.dynHi = intOr(range[1], 127);
            if (out.dynLo < 0 || out.dynHi > 127 || out.dynLo > out.dynHi)
                pr::fail(pr::err::invalidField, "part '" + out.token + "': dynamics range must be 0 <= low <= high <= 127");
        }
    }

    const var expr = profile["expression"];
    if (expr.isObject())
    {
        const var dyn = expr["dynamics"];
        if (dyn.isObject() && dyn["translate"].isObject())
        {
            const var t = dyn["translate"];
            out.dynFrom = intOr(t["from_cc"], 11);
            out.dynTo = intOr(t["to_cc"], 11);
            out.dynForwardOriginal = static_cast<bool>(t["forward_original"]);
            if (out.dynFrom != composerDynamics)
                warnings.add(out.token + ": dynamics.translate.from_cc is " + String(out.dynFrom) + ", composer dynamics is CC11; using CC11");
            out.dynFrom = composerDynamics;
        }
        const var tim = expr["timbre"];
        if (tim.isObject() && tim["owner"].toString() == "composer")
            out.timbreComposerOnly = true;
        const var vib = expr["vibrato"];
        if (vib.isObject() && vib.hasProperty("target"))
            out.vibTo = vib["target"].isObject() ? ccOf(vib["target"], "vibrato") : -1;
    }

    const var mics = profile["mics"];
    if (mics.isObject() && mics["channels"].isArray())
        for (auto& ch : *mics["channels"].getArray())
        {
            const int composer = intOr(ch["composer_cc"], -1);
            if (composer < micFirst || composer > micLast)
                continue;
            const int native = ccOf(ch["native"], "mics.native");
            out.mic[composer] = native;
            if (native < 0)
                warnings.add(out.token + ": mic CC" + String(composer) + " has no native control in the profile; it is dropped");
        }

    const var techs = profile["techniques"];
    if (!techs.isArray())
        pr::fail(pr::err::missingField, "profile of '" + out.token + "' has no techniques[]");
    for (auto& t : *techs.getArray())
    {
        PerformerTechnique pt;
        pt.id = t["id"].toString();
        pt.tokens = splitPath(t["path"].toString());
        pt.support = t["support"].toString().isEmpty() ? String("native") : t["support"].toString();
        pt.overlap = t["overlap"].toString();
        pt.note = t["note"].toString();
        if (const var range = t["range"]; range.isObject())
        {
            pt.noteLow = intOr(range["low"], 0);
            pt.noteHigh = intOr(range["high"], 127);
            if (pt.noteLow < 0 || pt.noteHigh > 127 || pt.noteLow > pt.noteHigh)
                pr::fail(pr::err::invalidField, "technique '" + pt.id + "' of '" + out.token + "' needs range.low <= range.high within 0..127");
        }
        if (pt.tokens.isEmpty())
            pr::fail(pr::err::invalidField, "technique '" + pt.id + "' of '" + out.token + "' has no path");
        const var sel = t["select"];
        pt.method = sel.isObject() ? sel["method"].toString() : String("always");
        if (pt.method.isEmpty())
            pt.method = "always";
        if (pt.method == "keyswitch")
        {
            pt.ksNote = intOr(sel["note"], -1);
            pt.ksVelocity = intOr(sel["velocity"], 127);
            pt.ksBefore = intOr(sel["before"], -1);
            if (pt.ksNote < 0 || pt.ksNote > 127)
                pr::fail(pr::err::invalidField, "keyswitch technique '" + pt.id + "' of '" + out.token + "' needs select.note 0..127");
            if (pt.ksBefore < -1 || pt.ksBefore > 127 || pt.ksVelocity < 1 || pt.ksVelocity > 127)
                pr::fail(pr::err::invalidField, "keyswitch technique '" + pt.id + "' of '" + out.token + "' needs select.before 0..127 and select.velocity 1..127");
        }
        else if (pt.method == "controller")
        {
            pt.ctlNumber = ccOf(sel["target"], "select.target");
            pt.ctlValue = intOr(sel["value"], -1);
            pt.ctlReset = intOr(sel["reset"], 0);
            if (pt.ctlNumber < 0 || pt.ctlValue < 0)
            {
                warnings.add(out.token + ": technique '" + pt.id + "' selects by controller without a CC number and select.value in the profile; treated as unsupported");
                pt.support = "unsupported";
            }
        }
        else if (pt.method != "always")
        {
            if (pt.support != "unsupported")
                warnings.add(out.token + ": technique '" + pt.id + "' uses select.method '" + pt.method + "', which a performer cannot execute; treated as unsupported");
            pt.support = "unsupported";
        }
        out.techniques.push_back(std::move(pt));
    }
    return out;
}

PerformerService::Parsed PerformerService::parse(const var& request) const
{
    Parsed r;
    r.performer.name = pr::requireString(request, "name");
    if (!pr::isValidToken(r.performer.name))
        pr::fail(pr::err::invalidToken, "'name' must match ^[A-Za-z0-9_]{1,64}$");
    const juce::File base = request["baseDir"].toString().isNotEmpty() ? juce::File(request["baseDir"].toString()) : store.directory();
    const var parts = request["parts"];
    if (!parts.isArray() || parts.getArray()->isEmpty())
        pr::fail(pr::err::missingField, "'parts' must be a non-empty array");
    if (parts.getArray()->size() > 32) // note -> part masks are 32-bit
        pr::fail(pr::err::invalidField, "at most 32 parts per performer");
    for (auto& p : *parts.getArray())
    {
        auto part = parsePart(p, base, r.warnings);
        for (auto& q : r.performer.parts)
            if (q.token == part.token)
                pr::fail(pr::err::invalidField, "part '" + part.token + "' is listed twice");
        r.performer.parts.push_back(std::move(part));
    }
    r.performer.leader = pr::optString(request, "leader").value_or(r.performer.parts.front().token);
    bool found = false;
    for (auto& p : r.performer.parts)
        found = found || p.token == r.performer.leader;
    if (!found)
        pr::fail(pr::err::invalidField, "'leader' must be one of the parts");
    r.performer.channel = static_cast<int>(pr::optInt(request, "channel", 1, 16).value_or(1));
    r.performer.defaultTechnique = tokenList(request["default"]);
    if (r.performer.defaultTechnique.isEmpty())
        r.performer.defaultTechnique.add("Ord");
    r.performer.currentTechnique = r.performer.defaultTechnique;

    if (request["init"].isArray())
        for (auto& e : *request["init"].getArray())
        {
            const int c = static_cast<int>(pr::requireInt(e, "controller", 0, 127));
            (void) pr::requireInt(e, "value", 0, 127);
            (void) c;
        }
    r.performer.init = request["init"];
    if (request["extensions"].isArray())
        for (auto& e : *request["extensions"].getArray())
        {
            if (!e.isString() || !pr::isValidToken(e.toString()) || e.toString() == r.performer.name)
                pr::fail(pr::err::invalidField, "'extensions' must list other performer names");
            r.performer.extensions.add(e.toString());
        }
    return r;
}

var PerformerService::partBody(const PerformerPart& part) const
{
    juce::Array<var> techs;
    for (auto& t : part.techniques)
        techs.add(pr::makeObject({ { "id", t.id }, { "path", t.tokens.joinIntoString("_") }, { "support", t.support },
                                   { "method", t.method }, { "overlap", t.overlap } }));
    juce::Array<var> mics;
    for (auto& [composer, native] : part.mic)
        mics.add(pr::makeObject({ { "composerCc", composer }, { "nativeCc", native < 0 ? var() : var(native) } }));
    const auto slot = controller.slotOf(part.token);
    return pr::makeObject({ { "token", part.token }, { "kind", part.sampler ? "sampler" : "instrument" }, { "profile", part.profileId }, { "loaded", slot.has_value() },
                            { "slot", slot ? var(*slot) : var() },
                            { "dynamics", pr::makeObject({ { "fromCc", part.dynFrom }, { "toCc", part.dynTo }, { "forwardOriginal", part.dynForwardOriginal } }) },
                            { "vibratoCc", part.vibTo < 0 ? var() : var(part.vibTo) }, { "mics", mics },
                            { "keyswitch", part.currentKs < 0 ? var() : var(part.currentKs) }, { "heldNotes", part.held },
                            { "output", pr::makeObject({ { "levelOffsetDb", part.levelOffsetDb ? var(*part.levelOffsetDb) : var() },
                                                          { "pair", part.outputPair }, { "width", part.width ? var(*part.width) : var() },
                                                          { "dynamicsRange", var(juce::Array<var>({ var(part.dynLo), var(part.dynHi) })) } }) },
                            { "techniques", techs } });
}

var PerformerService::describeLocked(const Performer& p) const
{
    juce::Array<var> parts;
    for (auto& part : p.parts)
        parts.add(partBody(part));
    StringArray cur = p.currentTechnique, def = p.defaultTechnique;
    int mixed = 0;
    for (auto& part : p.parts)
        if (const auto slot = controller.slotOf(part.token))
            mixed += (part.token != p.leader && engine.mixInto(*slot) >= 0) ? 1 : 0;
    return pr::makeObject({ { "name", p.name }, { "leader", p.leader }, { "channel", p.channel }, { "parts", parts },
                            { "default", def.joinIntoString("_") }, { "current", cur.joinIntoString("_") },
                            { "mixedIntoLeader", mixed } });
}

void PerformerService::applyOutputLocked(const PerformerPart& part, StringArray& warnings)
{
    if (!controller.slotOf(part.token))
        return;
    try
    {
        if (part.levelOffsetDb)
            controller.trimSet(part.token, pr::makeObject({ { "db", *part.levelOffsetDb } }));
        if (part.outputPair != 1 || part.width)
        {
            auto o = pr::makeObject({ { "pair", part.outputPair } });
            if (part.width)
                o.getDynamicObject()->setProperty("width", *part.width);
            const auto r = controller.outputSet(part.token, o);
            if (part.outputPair != 1 && static_cast<int>(r["active"]) != part.outputPair)
                warnings.add(part.token + ": output pair " + String(part.outputPair) + " is not available (engine without --aux-outputs, or the plugin has no such pair); the main output is used");
        }
        if (!part.pluginParams.empty())
        {
            juce::Array<var> values;
            for (auto& [id, v] : part.pluginParams)
                values.add(pr::makeObject({ { "id", id }, { "value", v } }));
            controller.paramsSet(part.token, var(values));
        }
    }
    catch (pr::ProtocolError& e)
    {
        warnings.add(part.token + ": output stage not applied: " + e.error.message);
    }
}

void PerformerService::syncLocked(Performer& p)
{
    const auto leaderSlot = controller.slotOf(p.leader);
    for (auto& part : p.parts)
    {
        const auto slot = controller.slotOf(part.token);
        part.slot = slot ? *slot : -1;
        if (slot && part.timbreComposerOnly)
            engine.setCcDrop(*slot, 0, (std::uint64_t { 0xF } << (90 - 64))); // CC90-93: only the composer's timbre writer
        if (!slot || part.token == p.leader)
            continue;
        engine.setMixInto(*slot, leaderSlot ? *leaderSlot : -1);
    }
    if (leaderSlot)
        engine.setMixInto(*leaderSlot, -1);
}

void PerformerService::sync()
{
    std::lock_guard<std::mutex> lock(mutex);
    for (auto& [n, p] : performers)
        syncLocked(p);
}

Performer& PerformerService::requireLocked(const String& name)
{
    auto it = performers.find(name);
    if (it == performers.end())
        pr::fail(pr::err::invalidField, "unknown performer '" + name + "'");
    return it->second;
}

var PerformerService::define(const var& request)
{
    auto parsed = parse(request);
    parsed.performer.definition = request;
    const auto name = parsed.performer.name;

    // Persist (previous file kept as <name>.performer.<timestamp>.json; nothing is deleted).
    const auto file = store.directory().getChildFile(name + ".performer.json");
    if (store.directory().createDirectory().failed())
        pr::fail(pr::err::internal, "cannot create the state directory");
    if (file.existsAsFile())
        file.copyFileTo(store.directory().getChildFile(name + ".performer." + StateStore::nowIso(true) + ".json"));
    auto def = request;
    if (auto* o = def.getDynamicObject())
        o->removeProperty("cmd"), o->removeProperty("id");
    if (!file.replaceWithText(juce::JSON::toString(def, false)))
        pr::fail(pr::err::internal, "cannot write " + file.getFullPathName());

    std::lock_guard<std::mutex> lock(mutex);
    performers[name] = std::move(parsed.performer);
    auto& p = performers[name];
    syncLocked(p);
    juce::Array<var> missing, warnings;
    for (auto& part : p.parts)
        if (part.slot < 0)
            missing.add(part.token);
    for (auto& w : parsed.warnings)
        warnings.add(w);
    auto body = describeLocked(p);
    auto* o = body.getDynamicObject();
    o->setProperty("path", file.getFullPathName());
    o->setProperty("missingParts", var(missing));
    o->setProperty("warnings", var(warnings));
    return body;
}

var PerformerService::load(const String& name, const std::optional<String>& path)
{
    if (!pr::isValidToken(name) && !path)
        pr::fail(pr::err::invalidToken, "'name' must match ^[A-Za-z0-9_]{1,64}$");
    const juce::File file = path ? juce::File(*path) : store.directory().getChildFile(name + ".performer.json");
    if (!file.existsAsFile())
        pr::fail(pr::err::stateError, "performer file not found: " + file.getFullPathName());
    var def = juce::JSON::parse(file);
    if (!def.isObject())
        pr::fail(pr::err::stateError, "performer file is not a JSON object: " + file.getFullPathName());
    if (!def.hasProperty("name"))
        def.getDynamicObject()->setProperty("name", name);
    if (!def.hasProperty("baseDir")) // relative profilePath values are resolved against the definition file
        def.getDynamicObject()->setProperty("baseDir", file.getParentDirectory().getFullPathName());
    return define(def);
}

var PerformerService::remove(const String& name)
{
    std::lock_guard<std::mutex> lock(mutex);
    auto& p = requireLocked(name);
    for (auto& part : p.parts)
        if (const auto slot = controller.slotOf(part.token))
            engine.setMixInto(*slot, -1);
    performers.erase(name);
    return pr::makeObject({ { "name", name }, { "removed", true } });
}

var PerformerService::list()
{
    std::lock_guard<std::mutex> lock(mutex);
    juce::Array<var> out;
    for (auto& [n, p] : performers)
    {
        syncLocked(p);
        out.add(describeLocked(p));
    }
    return pr::makeObject({ { "performers", var(out) } });
}

var PerformerService::describe(const String& name)
{
    std::lock_guard<std::mutex> lock(mutex);
    auto& p = requireLocked(name);
    syncLocked(p);
    return describeLocked(p);
}

var PerformerService::init(const String& name)
{
    StringArray extensionNames;
    {
        std::lock_guard<std::mutex> lock(mutex);
        extensionNames = requireLocked(name).extensions;
    }
    for (auto& e : extensionNames) // texture libraries extend this performer: initialise them too (one level, so a cycle cannot loop)
    {
        bool plain = false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            const auto it = performers.find(e);
            plain = it != performers.end() && it->second.extensions.isEmpty();
        }
        if (plain)
            init(e);
    }
    var initEvents;
    juce::Array<var> partInit; // raw per-part init CCs (`init_cc`: e.g. Kontakt expression CC11 that the CC11 -> CC1 translation never sends)
    StringArray outputWarnings;
    auto withWarnings = [&](var body) {
        if (!outputWarnings.isEmpty())
        {
            juce::Array<var> w;
            for (auto& x : outputWarnings)
                w.add(x);
            body.getDynamicObject()->setProperty("warnings", var(w));
        }
        return body;
    };
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto& p = requireLocked(name);
        syncLocked(p);
        for (auto& part : p.parts)
        {
            applyOutputLocked(part, outputWarnings); // trim / output pair / width / plugin parameters of the part
            part.currentKs = -1;
            part.ctlState.clear();
            part.gainState = -1;
            part.held = 0;
        }
        p.active.clear();
        p.route.clear();
        p.currentTechnique = p.defaultTechnique;
        initEvents = p.init;
        for (auto& part : p.parts)
            for (auto& [c, v] : part.initCc)
                partInit.add(pr::makeObject({ { "type", "cc" }, { "at", "now" }, { "part", part.token }, { "controller", c }, { "value", v } }));
    }
    const bool anyInit = initEvents.isArray() && !initEvents.getArray()->isEmpty();
    if (!anyInit && partInit.isEmpty())
        return withWarnings(pr::makeObject({ { "name", name }, { "sent", 0 } }));
    juce::Array<var> events = partInit;
    if (anyInit)
      for (auto& e : *initEvents.getArray())
        events.add(pr::makeObject({ { "type", "cc" }, { "at", "now" }, { "controller", e["controller"] }, { "value", e["value"] } }));
    const auto r = scheduleEvents(name, var(events)); // same translation as live events
    return withWarnings(pr::makeObject({ { "name", name }, { "sent", events.size() }, { "accepted", r["accepted"] } }));
}

bool PerformerService::partLoaded(const PerformerPart& part) const { return controller.slotOf(part.token).has_value(); }

PerformerService::Choice PerformerService::choose(const Performer& p, const StringArray& wantedIn, bool loadedOnly, int note) const
{
    StringArray wanted = wantedIn.isEmpty() ? p.currentTechnique : wantedIn;
    auto usable = [&](size_t pi) { return !loadedOnly || partLoaded(p.parts[pi]); };
    auto scoreOf = [&](const PerformerTechnique& t) -> int {
        if (t.support == "unsupported" || (note >= 0 && (note < t.noteLow || note > t.noteHigh)))
            return -1;
        bool subset = true;
        for (auto& tok : t.tokens)
            subset = subset && wanted.contains(tok);
        if (!subset)
            return -1;
        const bool exact = t.tokens.size() == wanted.size();
        return (exact ? 1000 : 0) + t.tokens.size() * 10 + (t.support == "native" ? 1 : 0);
    };

    Choice best;
    int bestScore = -1;
    for (size_t pi = 0; pi < p.parts.size(); ++pi)
        for (size_t ti = 0; ti < p.parts[pi].techniques.size() && usable(pi); ++ti)
        {
            const int s = scoreOf(p.parts[pi].techniques[ti]);
            if (s > bestScore) // strict: ties keep the earlier part / technique
            {
                bestScore = s;
                best.part = static_cast<int>(pi);
                best.technique = static_cast<int>(ti);
                best.exact = s >= 1000;
            }
        }
    if (best.part >= 0)
    {
        for (auto& tok : wanted)
            if (!p.parts[static_cast<size_t>(best.part)].techniques[static_cast<size_t>(best.technique)].tokens.contains(tok))
                best.dropped.add(tok);
        return best;
    }

    // Nothing holds the requested tokens: play the performer's default technique and say so.
    Choice fb;
    fb.fallback = true;
    fb.dropped = wanted;
    for (size_t pi = 0; pi < p.parts.size() && fb.part < 0; ++pi)
        for (size_t ti = 0; ti < p.parts[pi].techniques.size() && usable(pi); ++ti)
        {
            const auto& t = p.parts[pi].techniques[ti];
            bool all = t.support != "unsupported" && (note < 0 || (note >= t.noteLow && note <= t.noteHigh));
            for (auto& tok : t.tokens)
                all = all && p.defaultTechnique.contains(tok);
            if (all && t.tokens.size() == p.defaultTechnique.size())
            {
                fb.part = static_cast<int>(pi);
                fb.technique = static_cast<int>(ti);
                break;
            }
        }
    return fb; // part -1: even the default is missing
}

var PerformerService::scheduleEvents(const String& name, const var& events)
{
    if (!events.isArray())
        pr::fail(events.isVoid() ? pr::err::missingField : pr::err::invalidField, "'events' must be an array");
    if (events.getArray()->size() > 4096)
        pr::fail(pr::err::invalidField, "at most 4096 events per call");

    // Extensions (texture libraries): a note whose technique no part of this performer holds exactly, but a listed extension
    // performer does, goes to that performer, automatically from the technique alone (Owner 2026-12-15). Composer controllers
    // reach the extensions too (one musician). Notes are paired with their noteOff through `route`, in receive order.
    std::vector<std::pair<String, juce::Array<var>>> ext;
    juce::Array<var> own, notes;
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto& p = requireLocked(name);
        if (p.extensions.isEmpty())
        {
            // fall through to the plain path below (unlocked)
        }
        else
        {
            for (auto& e : p.extensions)
                if (performers.find(e) != performers.end())
                    ext.emplace_back(e, juce::Array<var>());
                else
                    notes.add("extension performer '" + e + "' is not defined");
            StringArray current = p.currentTechnique;
            auto extList = [&](const String& n) -> juce::Array<var>& {
                for (auto& [en, list] : ext)
                    if (en == n)
                        return list;
                jassertfalse;
                return ext.front().second;
            };
            for (const auto& ev : *events.getArray())
            {
                String target; // "" = own
                try
                {
                    if (ev.isObject())
                    {
                        const auto type = ev["type"].toString();
                        const int channel = static_cast<int>(pr::optInt(ev, "channel", 1, 16).value_or(p.channel));
                        if (type == "technique")
                        {
                            current = tokenList(ev["technique"]);
                            if (current.isEmpty())
                                current = p.defaultTechnique;
                        }
                        else if (type == "noteOn")
                        {
                            const int n = static_cast<int>(pr::requireInt(ev, "note", 0, 127));
                            const auto wanted = pr::has(ev, "technique") ? tokenList(ev["technique"]) : current;
                            if (!choose(p, wanted, false, n).exact)
                                for (auto& [en, list] : ext)
                                    if (choose(performers.at(en), wanted, false, n).exact)
                                    {
                                        target = en;
                                        break;
                                    }
                            p.route[(channel << 8) | n].push_back(target);
                        }
                        else if (type == "noteOff")
                        {
                            const int n = static_cast<int>(pr::requireInt(ev, "note", 0, 127));
                            auto it = p.route.find((channel << 8) | n);
                            if (it != p.route.end() && !it->second.empty())
                            {
                                target = it->second.front();
                                it->second.erase(it->second.begin());
                                if (it->second.empty())
                                    p.route.erase(it);
                            }
                        }
                        else if (type == "cc" || type == "pitchBend")
                            for (auto& [en, list] : ext)
                                if (!(pr::optString(ev, "part")))
                                    list.add(ev);
                    }
                }
                catch (pr::ProtocolError&)
                {
                    target = {}; // the plain path reports the malformed event
                }
                if (target.isEmpty())
                    own.add(ev);
                else
                    extList(target).add(ev);
            }
        }
    }
    if (ext.empty())
        return scheduleOwn(name, events);

    var body = scheduleOwn(name, var(own));
    juce::Array<var> extended;
    int accepted = static_cast<int>(body["accepted"]);
    for (auto& [en, list] : ext)
    {
        if (list.isEmpty())
            continue;
        try
        {
            const auto r = scheduleOwn(en, var(list));
            accepted += static_cast<int>(r["accepted"]);
            extended.add(pr::makeObject({ { "performer", en }, { "reply", r } }));
        }
        catch (pr::ProtocolError& e)
        {
            extended.add(pr::makeObject({ { "performer", en }, { "code", e.error.code }, { "message", e.error.message } }));
        }
    }
    if (auto* o = body.getDynamicObject())
    {
        o->setProperty("accepted", accepted);
        o->setProperty("extended", var(extended));
        if (!notes.isEmpty())
            o->setProperty("extensionWarnings", var(notes));
    }
    return body;
}

var PerformerService::scheduleOwn(const String& name, const var& events)
{
    if (!events.isArray())
        pr::fail(events.isVoid() ? pr::err::missingField : pr::err::invalidField, "'events' must be an array");
    if (events.getArray()->size() > 4096)
        pr::fail(pr::err::invalidField, "at most 4096 events per call");

    std::lock_guard<std::mutex> lock(mutex);
    auto& p = requireLocked(name);
    syncLocked(p);

    const auto nParts = p.parts.size();
    std::vector<juce::Array<var>> out(nParts);
    juce::Array<var> routed, warnings, errors;
    int ksSent = 0;
    std::map<String, std::optional<SamplerProcessor::Info>> soundCache; // "<sampler token>/<id>" -> info, per call

    auto toAll = [&](const var& ev) {
        for (size_t i = 0; i < nParts; ++i)
            if (!p.parts[i].sampler)
                out[i].add(ev.clone());
    };

    int index = 0;
    for (const auto& ev : *events.getArray())
    {
        try
        {
            if (!ev.isObject())
                pr::fail(pr::err::invalidField, "event must be an object");
            const auto type = pr::requireString(ev, "type");
            const int channel = static_cast<int>(pr::optInt(ev, "channel", 1, 16).value_or(p.channel));

            if (type == "technique")
            {
                p.currentTechnique = tokenList(ev["technique"]);
                if (p.currentTechnique.isEmpty())
                    p.currentTechnique = p.defaultTechnique;
                ++index;
                continue;
            }

            juce::int64 at = 0;
            if (!pr::has(ev, "at"))
                pr::fail(pr::err::missingField, "missing field 'at'");
            if (ev["at"].isString())
            {
                if (ev["at"].toString() != "now")
                    pr::fail(pr::err::invalidField, "'at' must be an integer sample position or \"now\"");
                at = engine.position();
            }
            else
                at = pr::requireInt(ev, "at", 0, std::numeric_limits<juce::int64>::max() / 2);

            if (type == "noteOn")
            {
                const int n = static_cast<int>(pr::requireInt(ev, "note", 0, 127));
                const int vel = static_cast<int>(pr::optInt(ev, "velocity", 0, 127).value_or(100));
                const auto wanted = pr::has(ev, "technique") ? tokenList(ev["technique"]) : StringArray();
                // Loaded parts first: a technique whose part is not loaded (engine instrument limit) plays the best loaded
                // alternative and says which part was missing. With no loaded candidate at all the plain choice stands.
                // A technique whose `range` excludes the note (its samples are silent there) is not a candidate: the best technique that
                // sounds on the note plays, and the reply names the technique that was asked for (`out_of_range`).
                auto c = choose(p, wanted, true, n);
                if (c.part < 0)
                    c = choose(p, wanted, false, n);
                else if (const auto any = choose(p, wanted, false, n); any.part >= 0 && any.part != c.part && !partLoaded(p.parts[static_cast<size_t>(any.part)]))
                    c.unloaded = p.parts[static_cast<size_t>(any.part)].token;
                if (const auto free = choose(p, wanted, false); free.part >= 0 && free.technique >= 0)
                {
                    const auto& ft = p.parts[static_cast<size_t>(free.part)].techniques[static_cast<size_t>(free.technique)];
                    if (n < ft.noteLow || n > ft.noteHigh)
                        c.outOfRange = ft.id;
                }
                if (c.part < 0)
                    pr::fail(pr::err::invalidField, "no part holds technique '" + (wanted.isEmpty() ? p.currentTechnique : wanted).joinIntoString("_")
                                                      + "' and the default technique is not available");
                auto& part = p.parts[static_cast<size_t>(c.part)];
                const auto& tech = part.techniques[static_cast<size_t>(c.technique)];
                auto& o = out[static_cast<size_t>(c.part)];

                // Technique controllers of this part: set the one this technique wants, reset the others.
                std::map<int, int> want;
                for (auto& t : part.techniques)
                    if (t.method == "controller" && t.support != "unsupported")
                        want[t.ctlNumber] = t.ctlReset;
                if (tech.method == "controller")
                    want[tech.ctlNumber] = tech.ctlValue;
                for (auto& [number, value] : want)
                {
                    auto it = part.ctlState.find(number);
                    if (it == part.ctlState.end() || it->second != value)
                    {
                        auto e = cc(channel, number, value);
                        setAt(e, at);
                        o.add(e);
                        part.ctlState[number] = value;
                    }
                }
                if (!part.trimDb.empty() && part.dynTo != composerDynamics)
                {
                    // per-technique level trim: the IRCAM parts take CC11 as part gain (linear), their dynamics come from CC1
                    const auto it = part.trimDb.find(tech.id);
                    const double db = it != part.trimDb.end() ? std::min(it->second, 0.0) : 0.0;
                    const int v = juce::jlimit(1, 127, static_cast<int>(std::lround(127.0 * std::pow(10.0, db / 20.0))));
                    if (part.gainState != v)
                    {
                        auto e = cc(channel, composerDynamics, v);
                        setAt(e, at);
                        o.add(e);
                        part.gainState = v;
                    }
                }
                if (tech.method == "keyswitch" && part.currentKs != tech.ksNote)
                {
                    if (part.held > 0)
                        warnings.add("event " + String(index) + ": keyswitch " + String(tech.ksNote) + " changed on '" + part.token + "' while "
                                     + String(part.held) + " note(s) are sounding (" + tech.overlap + "); keep techniques that change a part's state on their own part");
                    if (tech.ksBefore >= 0 && tech.ksBefore != tech.ksNote && part.currentKs != tech.ksBefore)
                    {
                        // latching scripts (Samplemodeling strings): release the previous articulation with a reset keyswitch first
                        o.add(withKs(note("noteOn", at, channel, tech.ksBefore, tech.ksVelocity)));
                        o.add(withKs(note("noteOff", at, channel, tech.ksBefore, 0)));
                        ++ksSent;
                    }
                    o.add(withKs(note("noteOn", at, channel, tech.ksNote, tech.ksVelocity)));
                    o.add(withKs(note("noteOff", at + 1, channel, tech.ksNote, 0)));
                    part.currentKs = tech.ksNote;
                    ++ksSent;
                }
                const int sent = n + part.transpose;
                if (sent < 0 || sent > 127)
                    pr::fail(pr::err::invalidField, "note " + String(n) + " transposed by " + String(part.transpose) + " on '" + part.token + "' is outside 0..127");
                {
                    auto e = note("noteOn", at, channel, sent, curveVelocity(part.velocityCurve, vel));
                    auto* eo = e.getDynamicObject();
                    eo->setProperty("technique", tech.id);
                    eo->setProperty("path", tech.tokens.joinIntoString("_"));
                    if (c.fallback)
                        eo->setProperty("fallback", true);
                    o.add(e);
                }
                ++part.held;
                const int key = (channel << 8) | n;
                p.active[key].push_back(1u << c.part);

                juce::Array<var> dropped;
                for (auto& d : c.dropped)
                    dropped.add(d);
                routed.add(pr::makeObject({ { "index", index }, { "part", part.token }, { "technique", tech.id }, { "path", tech.tokens.joinIntoString("_") },
                                            { "support", tech.support }, { "exact", c.exact }, { "fallback", c.fallback }, { "dropped", var(dropped) } }));
                if (c.unloaded.isNotEmpty())
                {
                    routed.getReference(routed.size() - 1).getDynamicObject()->setProperty("unloaded", c.unloaded);
                    warnings.add("event " + String(index) + ": part '" + c.unloaded + "' (holds the technique) is not loaded; played '" + tech.id + "' on '" + part.token + "'");
                }
                if (c.outOfRange.isNotEmpty())
                {
                    routed.getReference(routed.size() - 1).getDynamicObject()->setProperty("out_of_range", c.outOfRange);
                    warnings.add("event " + String(index) + ": technique '" + c.outOfRange + "' does not sound on note " + String(n) + "; played '" + tech.id + "' on '" + part.token + "'");
                }
                if (!c.dropped.isEmpty())
                    warnings.add("event " + String(index) + ": tokens not played: " + c.dropped.joinIntoString(", "));
            }
            else if (type == "noteOff")
            {
                const int n = static_cast<int>(pr::requireInt(ev, "note", 0, 127));
                const int vel = static_cast<int>(pr::optInt(ev, "velocity", 0, 127).value_or(0));
                const int key = (channel << 8) | n;
                std::uint32_t mask = 0;
                auto it = p.active.find(key);
                if (it != p.active.end() && !it->second.empty())
                {
                    mask = it->second.front(); // oldest first: pairs with the earliest unreleased noteOn
                    it->second.erase(it->second.begin());
                    if (it->second.empty())
                        p.active.erase(it);
                }
                else
                {
                    mask = (nParts >= 32 ? 0xffffffffu : ((1u << nParts) - 1u)); // unknown note: release everywhere (not on the sampler)
                    for (size_t i = 0; i < nParts; ++i)
                        if (p.parts[i].sampler)
                            mask &= ~(1u << i);
                    warnings.add("event " + String(index) + ": noteOff for a note this performer did not start; sent to every part");
                }
                for (size_t i = 0; i < nParts; ++i)
                    if (mask & (1u << i))
                    {
                        out[i].add(note("noteOff", at, channel, std::clamp(n + p.parts[i].transpose, 0, 127), vel));
                        p.parts[i].held = std::max(0, p.parts[i].held - 1);
                    }
            }
            else if (type == "cc")
            {
                const int c = static_cast<int>(pr::requireInt(ev, "controller", 0, 127));
                const int v = static_cast<int>(pr::requireInt(ev, "value", 0, 127));
                const auto only = pr::optString(ev, "part");
                for (size_t i = 0; i < nParts; ++i)
                {
                    const auto& part = p.parts[i];
                    if (only && *only != part.token)
                        continue;
                    if (part.sampler && !only)
                        continue; // composer controllers mean nothing to the sampler
                    auto emit = [&](int number) { auto e = cc(channel, number, v); setAt(e, at); out[i].add(e); };
                    if (only)
                        emit(c); // addressed to one part: raw control, no translation
                    else if (c == composerDynamics)
                    {
                        if (part.dynLo != 0 || part.dynHi != 127)
                        {
                            // composer 0..127 -> the part's useful range of its dynamics CC (Liikkuva: CC1 40..127)
                            const int mapped = part.dynLo + static_cast<int>(std::lround(static_cast<double>(v) * (part.dynHi - part.dynLo) / 127.0));
                            auto e = cc(channel, part.dynTo, mapped);
                            setAt(e, at);
                            out[i].add(e);
                            if (part.dynForwardOriginal && part.dynTo != composerDynamics)
                                emit(composerDynamics);
                            continue;
                        }
                        emit(part.dynTo);
                        if (part.dynForwardOriginal && part.dynTo != composerDynamics)
                            emit(composerDynamics);
                    }
                    else if (c == composerVibrato)
                    {
                        if (part.vibTo >= 0)
                            emit(part.vibTo);
                    }
                    else if (c >= micFirst && c <= micLast)
                    {
                        auto it = part.mic.find(c);
                        if (it != part.mic.end() && it->second >= 0)
                            emit(it->second);
                    }
                    else
                        emit(c);
                }
            }
            else if (type == "pitchBend")
            {
                const int v = static_cast<int>(pr::requireInt(ev, "value", 0, 16383));
                auto e = pr::makeObject({ { "type", "pitchBend" }, { "channel", channel }, { "value", v } });
                setAt(e, at);
                toAll(e);
            }
            else if (type == "partGain")
            {
                // Output gain ramp of a part, sample-accurate: `{"type":"partGain","at":N,"gain_db":<=12 | null | "-inf","ramp_ms"?:0..1000,"part"?:token}`.
                // Without `part`: every instrument part (not the sampler layer). The ramp starts at `at` and runs `ramp_ms` (default 0 = a step).
                const auto only = pr::optString(ev, "part");
                const double rampMs = pr::optNumber(ev, "ramp_ms").value_or(0.0);
                if (rampMs < 0.0 || rampMs > 1000.0)
                    pr::fail(pr::err::invalidField, "'ramp_ms' must be 0..1000");
                const auto ramp = static_cast<int>(std::lround(rampMs * 0.001 * engine.sampleRate()));
                bool any = false;
                for (size_t i = 0; i < nParts; ++i)
                {
                    const auto& part = p.parts[i];
                    if (only ? *only != part.token : part.sampler)
                        continue;
                    auto e = pr::makeObject({ { "type", "gain" }, { "at", at }, { "ramp", ramp } });
                    e.getDynamicObject()->setProperty("gain_db", ev["gain_db"]);
                    out[i].add(e);
                    any = true;
                }
                if (!any)
                    pr::fail(pr::err::invalidField, "performer '" + p.name + "' has no part" + (only ? " '" + *only + "'" : String()) + " for partGain");
            }
            else if (type == "sound" || type == "soundStop")
            {
                // Audio layer: `{"type":"sound","at":N,"id":"<sound id>","part"?:"<sampler token>","gain_db"?:<=0,"until"?:N}`.
                const auto id = pr::requireString(ev, "id");
                int pi = -1;
                const auto want = pr::optString(ev, "part");
                for (size_t i = 0; i < nParts && pi < 0; ++i)
                    if (p.parts[i].sampler && (!want || *want == p.parts[i].token))
                        pi = static_cast<int>(i);
                if (pi < 0)
                    pr::fail(pr::err::invalidField, "performer '" + p.name + "' has no sampler part" + (want ? " '" + *want + "'" : String()));
                auto& part = p.parts[static_cast<size_t>(pi)];
                const auto key = part.token + "/" + id;
                auto cached = soundCache.find(key);
                if (cached == soundCache.end())
                {
                    std::optional<SamplerProcessor::Info> found;
                    const bool ok = controller.withProcessor(part.token, [&](juce::AudioProcessor& proc) {
                        if (auto* s = dynamic_cast<SamplerProcessor*>(&proc))
                            found = s->info(id);
                    });
                    if (!ok)
                        pr::fail(pr::err::notLoaded, "no instrument loaded for sampler part '" + part.token + "'");
                    cached = soundCache.emplace(key, found).first;
                }
                if (!cached->second)
                    pr::fail(pr::err::invalidField, "unknown sound '" + id + "' on '" + part.token + "'");
                const auto& info = *cached->second;
                int vel = static_cast<int>(pr::optInt(ev, "velocity", 1, 127).value_or(127));
                if (const auto db = pr::optNumber(ev, "gain_db"))
                {
                    if (*db > 0.0)
                        pr::fail(pr::err::invalidField, "'gain_db' must be <= 0 (boost with sampler.sound.set)");
                    vel = juce::jlimit(1, 127, static_cast<int>(std::lround(127.0 * std::pow(10.0, *db / 20.0))));
                }
                auto& o = out[static_cast<size_t>(pi)];
                // `fade_ms` (0.5..1000): the length of the stopping fade of this event (default: the sound's release, at least 5 ms).
                const auto fadeMs = pr::optNumber(ev, "fade_ms");
                if (fadeMs && (*fadeMs < 0.5 || *fadeMs > 1000.0))
                    pr::fail(pr::err::invalidField, "'fade_ms' must be 0.5..1000");
                auto stopNote = [&](juce::int64 when) {
                    auto e = note("noteOff", when, info.channel, info.note, 1); // velocity 1 = stop with a release fade
                    if (fadeMs)
                        e.getDynamicObject()->setProperty("fade_us", static_cast<int>(std::lround(*fadeMs * 1000.0)));
                    return e;
                };
                if (type == "soundStop")
                    o.add(stopNote(at)); // `soundStop`: stop with a release fade, no noteOn
                else
                {
                    auto e = note("noteOn", at, info.channel, info.note, vel);
                    if (const auto off = pr::optInt(ev, "offset", 0, (1 << 28) - 1))
                        if (*off > 0)
                            e.getDynamicObject()->setProperty("offset", static_cast<int>(*off)); // start this many frames into the sound
                    o.add(e);
                }
                if (type == "soundStop")
                {
                }
                else if (pr::has(ev, "until"))
                {
                    const auto until = pr::requireInt(ev, "until", at + 1, std::numeric_limits<juce::int64>::max() / 2);
                    o.add(stopNote(until));
                }
                else
                    o.add(note("noteOff", at + 1, info.channel, info.note, 0)); // bookkeeping only: the one-shot plays on
                routed.add(pr::makeObject({ { "index", index }, { "part", part.token }, { "sound", id }, { "channel", info.channel },
                                            { "note", info.note }, { "velocity", vel } }));
            }
            else
                pr::fail(pr::err::invalidField, "'type' must be noteOn, noteOff, cc, pitchBend, partGain, sound, soundStop or technique");
        }
        catch (pr::ProtocolError& e)
        {
            e.error.message = "events[" + String(index) + "]: " + e.error.message;
            throw;
        }
        ++index;
    }

    int accepted = 0;
    for (size_t i = 0; i < nParts; ++i)
    {
        if (out[i].isEmpty())
            continue;
        try
        {
            const auto r = controller.scheduleEvents(p.parts[i].token, var(out[i]));
            accepted += static_cast<int>(r["accepted"]);
        }
        catch (pr::ProtocolError& e)
        {
            errors.add(pr::makeObject({ { "part", p.parts[i].token }, { "code", e.error.code }, { "message", e.error.message } }));
        }
    }

    auto body = pr::makeObject({ { "accepted", accepted }, { "routed", var(routed) }, { "keyswitches", ksSent } });
    if (!warnings.isEmpty())
        body.getDynamicObject()->setProperty("warnings", var(warnings));
    if (!errors.isEmpty())
        body.getDynamicObject()->setProperty("errors", var(errors));
    return body;
}

} // namespace delta
