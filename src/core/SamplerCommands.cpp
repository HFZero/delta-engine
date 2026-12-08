// sampler.sound.* commands (docs/SAMPLER.md). Run on the socket thread; the processor is reached with Controller::withProcessor.
#include "SamplerCommands.h"
#include "SamplerProcessor.h"
#include <limits>

namespace delta
{

using juce::String;
using juce::var;
namespace pr = protocol;

namespace
{
String requireSoundId(const var& p)
{
    const auto id = pr::requireString(p, "id");
    if (id.isEmpty() || id.length() > 64 || !id.containsOnly("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-"))
        pr::fail(pr::err::invalidField, "'id' must match ^[A-Za-z0-9_.-]{1,64}$");
    return id;
}

/** Settings fields present in a request (parsed and range-checked on the socket thread). */
struct Patch
{
    std::optional<double> gainDb, semitones, attackMs, releaseMs;
    std::optional<bool> reverse;
    std::optional<juce::int64> start, end;
    bool any() const { return gainDb || semitones || attackMs || releaseMs || reverse || start || end; }
    void apply(SamplerProcessor::Settings& s) const
    {
        if (gainDb) s.gainDb = static_cast<float>(*gainDb);
        if (semitones) s.semitones = static_cast<float>(*semitones);
        if (attackMs) s.attackMs = static_cast<float>(*attackMs);
        if (releaseMs) s.releaseMs = static_cast<float>(*releaseMs);
        if (reverse) s.reverse = *reverse;
        if (start) s.startFrame = *start;
        if (end) s.endFrame = *end;
    }
};

Patch parsePatch(const var& p)
{
    Patch out;
    auto num = [&](const char* key, double lo, double hi, std::optional<double>& dst) {
        if (const auto v = pr::optNumber(p, key))
        {
            if (*v < lo || *v > hi)
                pr::fail(pr::err::invalidField, String("'") + key + "' must be in " + String(lo) + ".." + String(hi));
            dst = *v;
        }
    };
    num("gain_db", -200.0, 24.0, out.gainDb);
    num("semitones", -48.0, 48.0, out.semitones);
    num("attack_ms", 0.0, 60000.0, out.attackMs);
    num("release_ms", 0.0, 60000.0, out.releaseMs);
    out.reverse = pr::optBool(p, "reverse");
    if (pr::has(p, "start"))
        out.start = pr::requireInt(p, "start", 0, std::numeric_limits<juce::int64>::max() / 2);
    if (pr::has(p, "end")) // -1 = to the end of the sound
        out.end = pr::requireInt(p, "end", -1, std::numeric_limits<juce::int64>::max() / 2);
    return out;
}

/** Runs fn on the sampler of `token` (message thread). */
void withSampler(Controller& c, const String& token, const std::function<void(SamplerProcessor&)>& fn)
{
    bool isSampler = true;
    const bool loaded = c.withProcessor(token, [&](juce::AudioProcessor& proc) {
        if (auto* s = dynamic_cast<SamplerProcessor*>(&proc))
            fn(*s);
        else
            isSampler = false;
    });
    if (!loaded)
        pr::fail(pr::err::notLoaded, "no instrument loaded for token '" + token + "'");
    if (!isSampler)
        pr::fail(pr::err::invalidField, "token '" + token + "' is not a delta.sampler instrument");
}
} // namespace

var handleSamplerCommand(Controller& controller, const String& cmd, const var& p)
{
    const auto token = pr::requireToken(p);

    if (cmd == "sampler.sound.load")
    {
        const auto id = requireSoundId(p);
        const auto path = pr::requireString(p, "path");
        const juce::File file(path);
        if (!juce::File::isAbsolutePath(path))
            pr::fail(pr::err::invalidField, "'path' must be absolute");
        const auto patch = parsePatch(p);
        String error;
        auto sound = SamplerProcessor::readSound(file, error); // file I/O here, never on the message / audio thread
        if (sound == nullptr)
            pr::fail(pr::err::invalidField, error);
        std::optional<SamplerProcessor::Info> info;
        withSampler(controller, token, [&](SamplerProcessor& s) {
            // an existing id keeps its slot and settings (the given fields are merged); a new id starts from the defaults
            const auto existing = s.info(id);
            auto settings = existing ? existing->settings : SamplerProcessor::Settings {};
            patch.apply(settings);
            info = s.setSound(id, std::move(sound), settings);
            if (info && existing && patch.any())
            {
                s.updateSettings(id, settings);
                info = s.info(id);
            }
        });
        if (!info)
            pr::fail(pr::err::tooManyInstruments, "all " + String(SamplerProcessor::numSlots) + " sampler slots are in use");
        auto body = samplerInfoVar(*info);
        body.getDynamicObject()->setProperty("token", token);
        body.getDynamicObject()->setProperty("engineRate", controller.sampleRate());
        return body;
    }

    if (cmd == "sampler.sound.set")
    {
        const auto id = requireSoundId(p);
        const auto patch = parsePatch(p);
        std::optional<SamplerProcessor::Info> info;
        withSampler(controller, token, [&](SamplerProcessor& s) {
            info = s.info(id);
            if (!info)
                return;
            auto st = info->settings;
            patch.apply(st);
            s.updateSettings(id, st);
            info = s.info(id);
        });
        if (!info)
            pr::fail(pr::err::invalidField, "unknown sound '" + id + "' on '" + token + "'");
        auto body = samplerInfoVar(*info);
        body.getDynamicObject()->setProperty("token", token);
        return body;
    }

    if (cmd == "sampler.sound.remove")
    {
        const auto id = requireSoundId(p);
        bool removed = false;
        withSampler(controller, token, [&](SamplerProcessor& s) { removed = s.removeSound(id); });
        if (!removed)
            pr::fail(pr::err::invalidField, "unknown sound '" + id + "' on '" + token + "'");
        return pr::makeObject({ { "token", token }, { "id", id }, { "removed", true } });
    }

    if (cmd == "sampler.sound.list")
    {
        juce::Array<var> sounds;
        int voices = 0;
        withSampler(controller, token, [&](SamplerProcessor& s) {
            for (auto& i : s.list())
                sounds.add(samplerInfoVar(i));
            voices = s.activeVoices();
        });
        return pr::makeObject({ { "token", token }, { "sounds", var(sounds) }, { "activeVoices", voices } });
    }

    pr::fail(pr::err::unknownCommand, "unknown command '" + cmd + "'");
}

} // namespace delta
