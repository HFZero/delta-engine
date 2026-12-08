// Built-in test instrument "delta.test.sine": polyphonic sine with a simple envelope.
// Lets the whole engine be tested without third-party plugins.
//
// Rendering contract (relied on by the tests): a note-on at sample offset k produces its first
// non-zero output sample at exactly offset k (the envelope is advanced before the sample is
// computed and the oscillator starts at 90 degrees).
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <mutex>

namespace delta
{

class TestSineProcessor final : public juce::AudioProcessor
{
public:
    static constexpr const char* identifier = "delta.test.sine";
    static constexpr int numVoices = 16;

    TestSineProcessor();

    const juce::String getName() const override { return "Delta Test Sine"; }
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

    /** State = 8 bytes: magic 'DTS1' + little-endian float gain. Deterministic. */
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    /** Test hook: which parameter set the next refreshParameterList() builds. 0 = gain, detune, octave, mute
        (the default); 1 = the same four ids followed by "tone" (new objects every time, old ones destroyed). */
    void setNextParameterSet(int set) { nextSet = set; }
    /** Rebuilds the parameter tree from scratch, destroying the previous parameter objects (like UVI Workstation
        does on a preset load). Message thread. */
    void refreshParameterList() override;

    /** Test hook (process-wide): 0 = off, 1 = write a NaN, 2 = write an inf into the first output sample of every block. */
    static std::atomic<int>& poisonMode() { static std::atomic<int> m { 0 }; return m; }

    float getGain() const { return gain->get(); }
    void setGain(float g) { *gain = g; }

private:
    struct Voice
    {
        bool active = false;
        bool releasing = false;
        int note = 0;
        int channel = 0;
        float velocity = 0.0f;
        double phase = 0.25; // 90 degrees: first sample is non-zero
        float env = 0.0f;
        std::uint64_t age = 0;
    };

    void handleMidi(const juce::MidiMessage&);
    void startVoice(int channel, int note, float velocity);
    void renderRange(juce::AudioBuffer<float>&, int start, int end);

    // Parameters (ids "gain", "detune", "octave", "mute"): continuous, continuous with a unit, discrete (3 choices), boolean.
    juce::AudioParameterFloat* gain = nullptr;
    juce::AudioParameterFloat* detune = nullptr; // cents, -100..100
    juce::AudioParameterChoice* octave = nullptr; // "Normal", "Up 1", "Up 2"
    juce::AudioParameterBool* mute = nullptr;
    std::atomic<int> nextSet { 0 };
    std::mutex parameterLock; // test instrument only: guards the member pointers against refreshParameterList()
    std::array<Voice, numVoices> voices;
    std::array<float, 16> pitchBend {}; // semitones, per channel
    std::array<float, 16> volume {};    // CC7, 0..1, per channel
    std::array<float, 16> expression {}; // CC11, 0..1, per channel (like a modelled instrument: 0 = silent)
    double sr = 48000.0;
    float attackInc = 0.01f, releaseDec = 0.001f;
    std::uint64_t ageCounter = 0;
};

} // namespace delta
