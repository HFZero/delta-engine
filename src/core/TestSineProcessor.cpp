#include <limits>
#include "TestSineProcessor.h"
#include <cmath>
#include <cstring>

namespace delta
{

namespace { constexpr std::uint32_t stateMagic = 0x31535444; /* "DTS1" little-endian */ }

TestSineProcessor::TestSineProcessor()
    : AudioProcessor(BusesProperties()
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Aux", juce::AudioChannelSet::stereo(), false)) // off unless the host enables it
{
    addParameter(gain = new juce::AudioParameterFloat(juce::ParameterID { "gain", 1 }, "Gain",
                                                      juce::NormalisableRange<float>(0.0f, 1.0f), 0.5f));
    addParameter(detune = new juce::AudioParameterFloat(juce::ParameterID { "detune", 1 }, "Detune",
                                                        juce::NormalisableRange<float>(-100.0f, 100.0f), 0.0f,
                                                        juce::AudioParameterFloatAttributes().withLabel("cents")));
    addParameter(octave = new juce::AudioParameterChoice(juce::ParameterID { "octave", 1 }, "Octave",
                                                         juce::StringArray { "Normal", "Up 1", "Up 2" }, 0));
    addParameter(mute = new juce::AudioParameterBool(juce::ParameterID { "mute", 1 }, "Mute", false));
    volume.fill(1.0f);
    expression.fill(1.0f);
}

void TestSineProcessor::refreshParameterList()
{
    juce::AudioProcessorParameterGroup tree;
    auto* g = new juce::AudioParameterFloat(juce::ParameterID { "gain", 1 }, "Gain", juce::NormalisableRange<float>(0.0f, 1.0f), 0.5f);
    auto* d = new juce::AudioParameterFloat(juce::ParameterID { "detune", 1 }, "Detune", juce::NormalisableRange<float>(-100.0f, 100.0f), 0.0f,
                                            juce::AudioParameterFloatAttributes().withLabel("cents"));
    auto* o = new juce::AudioParameterChoice(juce::ParameterID { "octave", 1 }, "Octave", juce::StringArray { "Normal", "Up 1", "Up 2" }, 0);
    auto* m = new juce::AudioParameterBool(juce::ParameterID { "mute", 1 }, "Mute", false);
    tree.addChild(std::unique_ptr<juce::AudioProcessorParameter>(g), std::unique_ptr<juce::AudioProcessorParameter>(d),
                  std::unique_ptr<juce::AudioProcessorParameter>(o), std::unique_ptr<juce::AudioProcessorParameter>(m));
    if (nextSet.load() == 1)
        tree.addChild(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "tone", 1 }, "Tone",
                                                                  juce::NormalisableRange<float>(0.0f, 1.0f), 0.5f));
    {
        std::lock_guard<std::mutex> lock(parameterLock); // held only for the swap, never while notifying
        gain = g; detune = d; octave = o; mute = m;
        setParameterTree(std::move(tree)); // destroys the previous parameter objects
    }
    updateHostDisplay(ChangeDetails().withParameterInfoChanged(true));
}

void TestSineProcessor::prepareToPlay(double sampleRate, int)
{
    sr = sampleRate;
    attackInc = static_cast<float>(1.0 / (0.002 * sr));   // 2 ms attack
    releaseDec = static_cast<float>(1.0 / (0.020 * sr));  // 20 ms release
    for (auto& v : voices)
        v = Voice {};
    pitchBend.fill(0.0f);
    volume.fill(1.0f);
    expression.fill(1.0f);
}

void TestSineProcessor::startVoice(int channel, int note, float velocity)
{
    Voice* target = nullptr;
    for (auto& v : voices)
        if (!v.active) { target = &v; break; }
    if (target == nullptr) // steal the oldest
    {
        target = &voices[0];
        for (auto& v : voices)
            if (v.age < target->age) target = &v;
    }
    *target = Voice {};
    target->active = true;
    target->note = note;
    target->channel = channel;
    target->velocity = velocity;
    target->age = ++ageCounter;
}

void TestSineProcessor::handleMidi(const juce::MidiMessage& m)
{
    const int ch = m.getChannel() - 1;
    if (m.isNoteOn())
        startVoice(ch, m.getNoteNumber(), m.getFloatVelocity());
    else if (m.isNoteOff())
    {
        for (auto& v : voices)
            if (v.active && !v.releasing && v.note == m.getNoteNumber() && v.channel == ch)
                v.releasing = true;
    }
    else if (m.isPitchWheel())
        pitchBend[static_cast<size_t>(ch)] = (static_cast<float>(m.getPitchWheelValue()) - 8192.0f) / 8192.0f * 2.0f;
    else if (m.isController() && m.getControllerNumber() == 7)
        volume[static_cast<size_t>(ch)] = static_cast<float>(m.getControllerValue()) / 127.0f;
    else if (m.isController() && m.getControllerNumber() == 11)
        expression[static_cast<size_t>(ch)] = static_cast<float>(m.getControllerValue()) / 127.0f;
    else if (m.isAllNotesOff() || m.isAllSoundOff())
        for (auto& v : voices) v.releasing = v.active;
}

void TestSineProcessor::renderRange(juce::AudioBuffer<float>& buffer, int start, int end)
{
    if (start >= end)
        return;
    float g;
    double pitchScale;
    {
        std::lock_guard<std::mutex> lock(parameterLock); // never contended outside the refresh test
        g = mute->get() ? 0.0f : gain->get();
        pitchScale = std::pow(2.0, detune->get() / 1200.0) * static_cast<double>(1 << octave->getIndex());
    }
    auto* left = buffer.getWritePointer(0);
    auto* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer(1) : nullptr;

    for (auto& v : voices)
    {
        if (!v.active)
            continue;
        const auto ch = static_cast<size_t>(v.channel);
        const double freq = 440.0 * std::pow(2.0, (v.note - 69 + pitchBend[ch]) / 12.0);
        const double inc = freq * pitchScale / sr;
        const float amp = g * v.velocity * volume[ch] * expression[ch];

        for (int i = start; i < end; ++i)
        {
            if (v.releasing)
            {
                v.env -= releaseDec;
                if (v.env <= 0.0f) { v.active = false; break; }
            }
            else if (v.env < 1.0f)
                v.env = std::min(1.0f, v.env + attackInc); // advanced BEFORE use: first sample > 0

            const float s = static_cast<float>(std::sin(juce::MathConstants<double>::twoPi * v.phase)) * v.env * amp;
            v.phase += inc;
            if (v.phase >= 1.0) v.phase -= 1.0;

            left[i] += s;
            if (right != nullptr) right[i] += s;
        }
    }
}

void TestSineProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();

    int cursor = 0;
    const int total = buffer.getNumSamples();
    for (const auto meta : midi)
    {
        const int at = std::clamp(meta.samplePosition, 0, total);
        renderRange(buffer, cursor, at);
        cursor = std::max(cursor, at);
        handleMidi(meta.getMessage());
    }
    renderRange(buffer, cursor, total);
    // Aux output (only when enabled): the main signal at half level, so tests can tell the pairs apart.
    if (buffer.getNumChannels() >= 4)
        for (int c = 2; c < 4; ++c)
        {
            buffer.copyFrom(c, 0, buffer, c - 2, 0, total);
            buffer.applyGain(c, 0, total, 0.5f);
        }
    if (const int mode = poisonMode().load(std::memory_order_relaxed); mode != 0 && total > 0)
        buffer.setSample(0, 0, mode == 1 ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity());
}

void TestSineProcessor::getStateInformation(juce::MemoryBlock& dest)
{
    const float g = gain->get();
    std::uint8_t bytes[8];
    std::memcpy(bytes, &stateMagic, 4);
    std::memcpy(bytes + 4, &g, 4);
    dest.append(bytes, sizeof(bytes));
}

void TestSineProcessor::setStateInformation(const void* data, int size)
{
    if (size != 8)
        return;
    std::uint32_t magic = 0;
    float g = 0.0f;
    std::memcpy(&magic, data, 4);
    std::memcpy(&g, static_cast<const std::uint8_t*>(data) + 4, 4);
    if (magic == stateMagic)
        *gain = g;
}

} // namespace delta
