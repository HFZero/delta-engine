#include "SamplerProcessor.h"
#include "Protocol.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace delta
{

namespace
{
constexpr std::uint32_t stateMagic = 0x314d5344; // "DSM1" little-endian

inline float dbToLin(float db) noexcept { return db <= -120.0f ? 0.0f : std::pow(10.0f, db / 20.0f); }
inline float linToDb(float lin) noexcept { return lin <= 1.0e-6f ? -200.0f : 20.0f * std::log10(lin); }

/** 4-point Hermite interpolation; t = 0 returns y1 exactly. */
inline float hermite(float y0, float y1, float y2, float y3, float t) noexcept
{
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + y1;
}

inline float fetch(const float* d, juce::int64 frames, double p) noexcept
{
    const auto i = static_cast<juce::int64>(std::floor(p));
    const float t = static_cast<float>(p - static_cast<double>(i));
    auto at = [&](juce::int64 k) { return d[std::clamp<juce::int64>(k, 0, frames - 1)]; };
    return hermite(at(i - 1), at(i), at(i + 1), at(i + 2), t);
}
} // namespace

SamplerProcessor::SamplerProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true))
{
}

SamplerProcessor::~SamplerProcessor()
{
    std::lock_guard<std::mutex> lock(admin);
    for (auto& s : slots)
        s.sound.store(nullptr);
    owned.clear();
    retired.clear();
}

void SamplerProcessor::prepareToPlay(double sampleRate, int)
{
    sr = sampleRate;
    for (auto& v : voices)
        if (v.active)
            killVoice(v);
    voicesNow.store(0, std::memory_order_relaxed);
}

void SamplerProcessor::getStateInformation(juce::MemoryBlock& dest)
{
    std::uint8_t bytes[4];
    std::memcpy(bytes, &stateMagic, 4);
    dest.append(bytes, sizeof(bytes));
}

// ---- audio thread ----------------------------------------------------------------------------------------------

void SamplerProcessor::killVoice(Voice& v) noexcept
{
    if (v.sound != nullptr)
        v.sound->users.fetch_sub(1, std::memory_order_release);
    v.sound = nullptr;
    v.active = false;
}

void SamplerProcessor::startVoice(int channel, int note, int velocity, juce::int64 offsetFrames)
{
    if (velocity <= 0)
        return;
    const int slotIndex = channel * 128 + note;
    auto& slot = slots[static_cast<size_t>(slotIndex)];
    SamplerSound* sound = slot.sound.load(std::memory_order_acquire);
    if (sound == nullptr || sound->frames() < 1)
        return;

    const auto frames = sound->frames();
    const auto s = std::clamp<juce::int64>(slot.startFrame.load(std::memory_order_relaxed), 0, frames);
    const auto endRaw = slot.endFrame.load(std::memory_order_relaxed);
    const auto e = endRaw < 0 ? frames : std::clamp<juce::int64>(endRaw, 0, frames);
    if (e <= s)
        return;

    Voice* v = nullptr;
    for (auto& c : voices)
        if (!c.active) { v = &c; break; }
    if (v == nullptr)
    {
        v = &voices[0];
        for (auto& c : voices)
            if (c.age < v->age)
                v = &c;
        killVoice(*v);
    }

    const double ratio = sound->sourceRate / sr * std::pow(2.0, static_cast<double>(slot.semitones.load(std::memory_order_relaxed)) / 12.0);
    const bool rev = slot.reverse.load(std::memory_order_relaxed);
    const float attackMs = slot.attackMs.load(std::memory_order_relaxed);
    const float releaseMs = slot.releaseMs.load(std::memory_order_relaxed);

    sound->users.fetch_add(1, std::memory_order_acq_rel);
    v->active = true;
    v->slot = slotIndex;
    v->channel = channel;
    v->note = note;
    v->sound = sound;
    v->regionStart = s;
    v->regionEnd = e;
    v->step = rev ? -ratio : ratio;
    const double skip = static_cast<double>(std::max<juce::int64>(0, offsetFrames)) * ratio; // start offset: output frames -> source frames
    v->pos = rev ? static_cast<double>(e - 1) - skip : static_cast<double>(s) + skip;
    v->velGain = static_cast<float>(std::min(velocity, 127)) / 127.0f;
    v->lastGain = slot.gain.load(std::memory_order_relaxed);
    // Starting inside the sound (offset > 0) always fades in over at least 7 ms (no click from the cut).
    const float attackEff = offsetFrames > 0 ? std::max(attackMs, 7.0f) : attackMs;
    v->attackEnv = attackEff > 0.0f ? 0.0f : 1.0f;
    v->attackInc = attackEff > 0.0f ? static_cast<float>(1.0 / (static_cast<double>(attackEff) * 0.001 * sr)) : 0.0f;
    v->releaseFrames = static_cast<double>(releaseMs) * 0.001 * sr;
    v->stopping = false;
    v->stopGain = 1.0f;
    v->stopDec = 0.0f;
    v->age = ++ageCounter;
}

void SamplerProcessor::stopNote(int channel, int note, juce::int64 fadeUs)
{
    for (auto& v : voices)
        if (v.active && v.channel == channel && v.note == note && !v.stopping)
        {
            const double fadeMs = fadeUs > 0 ? static_cast<double>(fadeUs) * 0.001
                                              : std::max(5.0, static_cast<double>(slots[static_cast<size_t>(v.slot)].releaseMs.load(std::memory_order_relaxed)));
            v.stopping = true;
            v.stopDec = static_cast<float>(1.0 / (fadeMs * 0.001 * sr));
        }
}

void SamplerProcessor::stopChannel(int channel)
{
    for (auto& v : voices)
        if (v.active && v.channel == channel && !v.stopping)
        {
            v.stopping = true;
            v.stopDec = static_cast<float>(1.0 / (5.0 * 0.001 * sr));
        }
}

void SamplerProcessor::renderRange(float* l, float* r, int start, int end) noexcept
{
    const int len = end - start;
    if (len <= 0)
        return;
    for (auto& v : voices)
    {
        if (!v.active)
            continue;
        const auto& slot = slots[static_cast<size_t>(v.slot)];
        const float gainNow = slot.gain.load(std::memory_order_relaxed);
        const float gInc = (gainNow - v.lastGain) / static_cast<float>(len);
        float g = v.lastGain;
        const auto frames = v.sound->frames();
        const float* dl = v.sound->data.getReadPointer(0);
        const float* dr = v.sound->data.getReadPointer(1);
        const double absStep = std::abs(v.step);
        const bool rev = v.step < 0.0;
        for (int i = start; i < end; ++i)
        {
            if (v.pos < static_cast<double>(v.regionStart) || v.pos >= static_cast<double>(v.regionEnd))
            {
                killVoice(v);
                break;
            }
            float env = 1.0f;
            if (v.attackEnv < 1.0f)
            {
                v.attackEnv = std::min(1.0f, v.attackEnv + v.attackInc);
                env = v.attackEnv;
            }
            if (v.releaseFrames > 0.0)
            {
                const double remainingSrc = rev ? (v.pos - static_cast<double>(v.regionStart) + 1.0) : (static_cast<double>(v.regionEnd) - v.pos);
                const double remainingOut = remainingSrc / absStep;
                if (remainingOut < v.releaseFrames)
                    env *= static_cast<float>(remainingOut / v.releaseFrames);
            }
            if (v.stopping)
            {
                v.stopGain -= v.stopDec;
                if (v.stopGain <= 0.0f)
                {
                    killVoice(v);
                    break;
                }
                env *= v.stopGain;
            }
            g += gInc;
            const float k = env * g * v.velGain;
            l[i] += fetch(dl, frames, v.pos) * k;
            r[i] += fetch(dr, frames, v.pos) * k;
            v.pos += v.step;
        }
        if (v.active)
            v.lastGain = gainNow;
    }
}

void SamplerProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    const int total = buffer.getNumSamples();
    if (buffer.getNumChannels() < 1)
        return;
    float* l = buffer.getWritePointer(0);
    float* r = buffer.getNumChannels() > 1 ? buffer.getWritePointer(1) : l;
    // A mono output buffer would double the sound; the engine always hosts this processor with two channels.

    int cursor = 0;
    for (const auto meta : midi)
    {
        const int at = std::clamp(meta.samplePosition, 0, total);
        renderRange(l, r, cursor, at);
        cursor = std::max(cursor, at);
        // Start-offset marker (see sysexOffsetMarker): read from the raw bytes, a MidiMessage copy of a sysex allocates.
        if (meta.numBytes == 9 && meta.data[0] == 0xF0 && meta.data[1] == 0x7D && (meta.data[2] == 0x44 || meta.data[2] == 0x45) && meta.data[7] == 0x00)
        {
            (meta.data[2] == 0x44 ? pendingOffset : pendingFadeUs) = static_cast<juce::int64>(meta.data[3]) | (static_cast<juce::int64>(meta.data[4]) << 7)
                            | (static_cast<juce::int64>(meta.data[5]) << 14) | (static_cast<juce::int64>(meta.data[6]) << 21);
            continue;
        }
        const auto m = meta.getMessage();
        const int ch = m.getChannel() - 1;
        if (ch < 0 || ch > 15)
            continue;
        if (m.isNoteOn())
        {
            startVoice(ch, m.getNoteNumber(), m.getVelocity(), pendingOffset);
            pendingOffset = 0;
        }
        else if (m.isNoteOff())
        {
            if (m.getVelocity() >= 1) // velocity 0 = bookkeeping noteOff of a one-shot
            {
                stopNote(ch, m.getNoteNumber(), pendingFadeUs);
                pendingFadeUs = 0;
            }
        }
        else if (m.isController() && (m.getControllerNumber() == 120 || m.getControllerNumber() == 123))
            stopChannel(ch);
    }
    renderRange(l, r, cursor, total);

    int n = 0;
    for (auto& v : voices)
        n += v.active ? 1 : 0;
    voicesNow.store(n, std::memory_order_relaxed);
}

// ---- non-real-time API ---------------------------------------------------------------------------------------------

std::unique_ptr<SamplerSound> SamplerProcessor::readSound(const juce::File& file, juce::String& error)
{
    if (!file.existsAsFile())
    {
        error = "file not found: " + file.getFullPathName();
        return nullptr;
    }
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr)
    {
        error = "cannot read audio from " + file.getFullPathName();
        return nullptr;
    }
    if (reader->sampleRate <= 0.0 || reader->lengthInSamples < 1)
    {
        error = "empty audio file: " + file.getFullPathName();
        return nullptr;
    }
    if (static_cast<double>(reader->lengthInSamples) > maxSoundSeconds * reader->sampleRate)
    {
        error = "sound longer than " + juce::String(static_cast<int>(maxSoundSeconds)) + " s";
        return nullptr;
    }
    auto sound = std::make_unique<SamplerSound>();
    const auto n = static_cast<int>(reader->lengthInSamples);
    sound->data.setSize(2, n);
    sound->data.clear();
    if (!reader->read(&sound->data, 0, n, 0, true, true))
    {
        error = "read failed: " + file.getFullPathName();
        return nullptr;
    }
    if (reader->numChannels == 1)
        sound->data.copyFrom(1, 0, sound->data, 0, 0, n);
    sound->sourceRate = reader->sampleRate;
    sound->path = file.getFullPathName();
    return sound;
}

SamplerProcessor::Settings SamplerProcessor::readSlot(const Slot& s)
{
    Settings out;
    out.gainDb = linToDb(s.gain.load());
    out.semitones = s.semitones.load();
    out.reverse = s.reverse.load();
    out.startFrame = s.startFrame.load();
    out.endFrame = s.endFrame.load();
    out.attackMs = s.attackMs.load();
    out.releaseMs = s.releaseMs.load();
    return out;
}

static void applySettings(std::atomic<float>& gain, std::atomic<float>& semis, std::atomic<bool>& rev,
                          std::atomic<juce::int64>& start, std::atomic<juce::int64>& end, std::atomic<float>& att,
                          std::atomic<float>& rel, const SamplerProcessor::Settings& s)
{
    gain.store(dbToLin(std::clamp(s.gainDb, -200.0f, 24.0f)));
    semis.store(std::clamp(s.semitones, -48.0f, 48.0f));
    rev.store(s.reverse);
    start.store(std::max<juce::int64>(0, s.startFrame));
    end.store(s.endFrame < 0 ? -1 : s.endFrame);
    att.store(std::clamp(s.attackMs, 0.0f, 60000.0f));
    rel.store(std::clamp(s.releaseMs, 0.0f, 60000.0f));
}

void SamplerProcessor::retireLocked(std::unique_ptr<SamplerSound> s)
{
    retired.push_back({ std::move(s), static_cast<juce::int64>(juce::Time::getMillisecondCounter()) });
}

void SamplerProcessor::collectRetiredLocked(bool all)
{
    const auto now = static_cast<juce::int64>(juce::Time::getMillisecondCounter());
    retired.erase(std::remove_if(retired.begin(), retired.end(), [&](const Retired& r) {
                      return all || (now - r.atMs > retireMs && r.sound->users.load(std::memory_order_acquire) == 0);
                  }),
                  retired.end());
}

std::optional<SamplerProcessor::Info> SamplerProcessor::setSound(const juce::String& id, std::unique_ptr<SamplerSound> sound,
                                                                  const std::optional<Settings>& initial)
{
    std::lock_guard<std::mutex> lock(admin);
    collectRetiredLocked(false);
    int slotIndex = -1;
    bool fresh = false;
    if (auto it = idToSlot.find(id); it != idToSlot.end())
        slotIndex = it->second;
    else
    {
        for (int i = 0; i < numSlots; ++i)
            if (slots[static_cast<size_t>(i)].sound.load() == nullptr)
            {
                // a slot whose sound is still being retired has a null pointer too, but it was taken out of idToSlot: fine to reuse
                slotIndex = i;
                break;
            }
        if (slotIndex < 0)
            return std::nullopt;
        fresh = true;
        idToSlot[id] = slotIndex;
    }
    auto& slot = slots[static_cast<size_t>(slotIndex)];
    if (fresh)
        applySettings(slot.gain, slot.semitones, slot.reverse, slot.startFrame, slot.endFrame, slot.attackMs, slot.releaseMs,
                      initial.value_or(Settings {}));
    SamplerSound* raw = sound.get();
    owned.push_back(std::move(sound));
    SamplerSound* old = slot.sound.exchange(raw, std::memory_order_acq_rel);
    if (old != nullptr)
        for (auto it = owned.begin(); it != owned.end(); ++it)
            if (it->get() == old)
            {
                retireLocked(std::move(*it));
                owned.erase(it);
                break;
            }
    Info out;
    out.id = id;
    out.slot = slotIndex;
    out.channel = slotIndex / 128 + 1;
    out.note = slotIndex % 128;
    out.path = raw->path;
    out.frames = raw->frames();
    out.sourceRate = raw->sourceRate;
    out.settings = readSlot(slot);
    return out;
}

bool SamplerProcessor::removeSound(const juce::String& id)
{
    std::lock_guard<std::mutex> lock(admin);
    auto it = idToSlot.find(id);
    if (it == idToSlot.end())
        return false;
    auto& slot = slots[static_cast<size_t>(it->second)];
    SamplerSound* old = slot.sound.exchange(nullptr, std::memory_order_acq_rel);
    idToSlot.erase(it);
    for (auto o = owned.begin(); o != owned.end(); ++o)
        if (o->get() == old)
        {
            retireLocked(std::move(*o));
            owned.erase(o);
            break;
        }
    collectRetiredLocked(false);
    return true;
}

bool SamplerProcessor::updateSettings(const juce::String& id, const Settings& s)
{
    std::lock_guard<std::mutex> lock(admin);
    auto it = idToSlot.find(id);
    if (it == idToSlot.end())
        return false;
    auto& slot = slots[static_cast<size_t>(it->second)];
    applySettings(slot.gain, slot.semitones, slot.reverse, slot.startFrame, slot.endFrame, slot.attackMs, slot.releaseMs, s);
    return true;
}

std::optional<SamplerProcessor::Info> SamplerProcessor::info(const juce::String& id) const
{
    std::lock_guard<std::mutex> lock(admin);
    auto it = idToSlot.find(id);
    if (it == idToSlot.end())
        return std::nullopt;
    const auto& slot = slots[static_cast<size_t>(it->second)];
    const auto* snd = slot.sound.load();
    Info out;
    out.id = id;
    out.slot = it->second;
    out.channel = it->second / 128 + 1;
    out.note = it->second % 128;
    if (snd != nullptr)
    {
        out.path = snd->path;
        out.frames = snd->frames();
        out.sourceRate = snd->sourceRate;
    }
    out.settings = readSlot(slot);
    return out;
}

std::vector<SamplerProcessor::Info> SamplerProcessor::list() const
{
    std::vector<juce::String> ids;
    {
        std::lock_guard<std::mutex> lock(admin);
        for (auto& [id, slot] : idToSlot)
            ids.push_back(id);
    }
    std::vector<Info> out;
    for (auto& id : ids)
        if (auto i = info(id))
            out.push_back(*i);
    std::sort(out.begin(), out.end(), [](const Info& a, const Info& b) { return a.slot < b.slot; });
    return out;
}

int SamplerProcessor::soundCount() const
{
    std::lock_guard<std::mutex> lock(admin);
    return static_cast<int>(idToSlot.size());
}

juce::var samplerInfoVar(const SamplerProcessor::Info& i)
{
    namespace pr = protocol;
    const double sr = i.sourceRate > 0.0 ? i.sourceRate : 1.0;
    return pr::makeObject({ { "id", i.id }, { "slot", i.slot }, { "channel", i.channel }, { "note", i.note },
                            { "path", i.path }, { "frames", i.frames }, { "sourceRate", i.sourceRate },
                            { "seconds", static_cast<double>(i.frames) / sr },
                            { "gain_db", static_cast<double>(i.settings.gainDb) }, { "semitones", static_cast<double>(i.settings.semitones) },
                            { "reverse", i.settings.reverse }, { "start", i.settings.startFrame },
                            { "end", i.settings.endFrame }, { "attack_ms", static_cast<double>(i.settings.attackMs) },
                            { "release_ms", static_cast<double>(i.settings.releaseMs) } });
}

} // namespace delta
