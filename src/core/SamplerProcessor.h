// Built-in sampler "delta.sampler": plays frozen sounds (audio files) triggered by MIDI notes. docs/SAMPLER.md.
//
// A *sound* is a stereo audio file held in memory (read on a non-real-time thread). The sampler has 2048 *slots*
// (16 channels * 128 notes); `sampler.sound.load` puts a sound into a free slot and tells the caller which channel/note
// triggers it. A noteOn on that channel/note starts the sound (one-shot); noteOn velocity scales the amplitude linearly
// (127 = unity). noteOff with velocity >= 1 stops the voice with a release fade; noteOff with velocity 0 is ignored
// (the engine's note bookkeeping); CC 120 / CC 123 stop every voice of the channel.
//
// Per-slot live controls (atomics, any thread): gain, tuning (semitones, "like tape": speed and pitch change together),
// reverse, start / end (frames of the source), attack / release fades. Gain is read every block (ramped); the others
// are read when a voice starts, so a change applies to the notes started after it.
//
// Real-time rules: processBlock never allocates, locks or waits. Sounds are published to the audio thread with an atomic
// pointer; a replaced / removed sound stays alive for `retireMs` and until no voice uses it.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace delta
{

/** One frozen sound: float stereo data at `sourceRate` (the file's rate; playback compensates). Immutable once published. */
struct SamplerSound
{
    juce::AudioBuffer<float> data;      // 2 channels (mono files are duplicated)
    double sourceRate = 48000.0;
    juce::String path;
    std::atomic<int> users { 0 };       // voices currently reading it (audio thread inc / dec)
    juce::int64 frames() const { return data.getNumSamples(); }
};

class SamplerProcessor final : public juce::AudioProcessor
{
public:
    static constexpr const char* identifier = "delta.sampler";
    static constexpr int numSlots = 16 * 128;
    static constexpr int numVoices = 32;
    static constexpr double maxSoundSeconds = 600.0;
    static constexpr int retireMs = 3000;

    SamplerProcessor();
    ~SamplerProcessor() override;

    const juce::String getName() const override { return "Delta Sampler"; }
    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    /** State = magic 'DSM1' only: sounds belong to the audio version store (DELTA), not to the instrument state. */
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void*, int) override {}

    // ---- non-real-time API (message or socket thread; serialised by an internal mutex) -------------------------
    /** Reads `file` (WAV / AIFF) into a sound. nullptr + `error` on failure. */
    static std::unique_ptr<SamplerSound> readSound(const juce::File& file, juce::String& error);

    struct Settings
    {
        float gainDb = 0.0f;
        float semitones = 0.0f;
        bool reverse = false;
        juce::int64 startFrame = 0;
        juce::int64 endFrame = -1;      // -1 = end of the sound
        float attackMs = 0.0f;
        float releaseMs = 0.0f;
    };
    struct Info
    {
        juce::String id;
        int slot = 0;
        int channel = 1;                // 1..16
        int note = 0;                   // 0..127
        juce::String path;
        juce::int64 frames = 0;
        double sourceRate = 0.0;
        Settings settings;
    };

    /** Puts `sound` under `id` (replacing the sound of an existing id, keeping its slot and settings). Returns the info,
        or nullopt when all slots are used. `initial` applies to a NEW id only. */
    std::optional<Info> setSound(const juce::String& id, std::unique_ptr<SamplerSound> sound, const std::optional<Settings>& initial);
    bool removeSound(const juce::String& id);
    /** Updates the given settings of `id`; false if unknown. Values are clamped to valid ranges. */
    bool updateSettings(const juce::String& id, const Settings& s);
    std::optional<Info> info(const juce::String& id) const;
    std::vector<Info> list() const;
    int soundCount() const;
    /** Voices sounding right now (audio thread writes; any thread reads). */
    int activeVoices() const { return voicesNow.load(std::memory_order_relaxed); }

private:
    struct Slot
    {
        std::atomic<SamplerSound*> sound { nullptr };
        std::atomic<float> gain { 1.0f };
        std::atomic<float> semitones { 0.0f };
        std::atomic<bool> reverse { false };
        std::atomic<juce::int64> startFrame { 0 };
        std::atomic<juce::int64> endFrame { -1 };
        std::atomic<float> attackMs { 0.0f };
        std::atomic<float> releaseMs { 0.0f };
    };
    struct Voice
    {
        bool active = false;
        int slot = 0;
        int channel = 0;                // 0..15
        int note = 0;
        SamplerSound* sound = nullptr;
        double pos = 0.0;               // source frame position (fractional)
        double step = 1.0;              // source frames per output frame, signed (negative = reverse)
        juce::int64 regionStart = 0, regionEnd = 0; // [start, end) in source frames
        float velGain = 1.0f;
        float lastGain = 1.0f;          // slot gain at the end of the previous segment (ramp start)
        float attackInc = 0.0f;         // envelope step per output frame (0 = no attack fade)
        float attackEnv = 1.0f;
        double releaseFrames = 0.0;     // output frames of the tail fade (0 = none)
        bool stopping = false;
        float stopGain = 1.0f;
        float stopDec = 0.0f;
        std::uint64_t age = 0;
    };

    void startVoice(int channel, int note, int velocity, juce::int64 offsetFrames = 0);
    void stopNote(int channel, int note, juce::int64 fadeUs = 0);
    void stopChannel(int channel);
    void killVoice(Voice& v) noexcept;
    void renderRange(float* l, float* r, int start, int end) noexcept;
    void collectRetiredLocked(bool all);
    void retireLocked(std::unique_ptr<SamplerSound> s);
    static Settings readSlot(const Slot& s);

    std::array<Slot, numSlots> slots;
    std::array<Voice, numVoices> voices;
    std::uint64_t ageCounter = 0;
    juce::int64 pendingFadeUs = 0;  // likewise for the stopping fade of the next stopping noteOff
    juce::int64 pendingOffset = 0; // set by a start-offset marker, consumed by the next noteOn (audio thread only)
    double sr = 48000.0;
    std::atomic<int> voicesNow { 0 };

    mutable std::mutex admin;                                        // guards the maps below (non real-time threads)
    std::map<juce::String, int> idToSlot;
    std::vector<std::unique_ptr<SamplerSound>> owned;                // sounds published in slots
    struct Retired { std::unique_ptr<SamplerSound> sound; juce::int64 atMs; };
    std::vector<Retired> retired;
};

/** Result of `SamplerProcessor::Info` as protocol JSON. */
juce::var samplerInfoVar(const SamplerProcessor::Info& i);

} // namespace delta
