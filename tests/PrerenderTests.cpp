// Prerender support (delta-workstation docs/specs/DELTA_WORKSTATION_PRERENDER_SPEC_20261213.md): background capture, summed
// capture sources, sampler start offset and stopping fade, output gain ramp events and the performer `partGain` event.
#include "Rig.h"
#include <catch2/catch_approx.hpp>
#include <cmath>

using namespace dtest;

namespace
{
juce::File writeRamp(const juce::File& dir, const juce::String& name, int frames)
{
    auto file = dir.getChildFile(name);
    juce::WavAudioFormat fmt;
    std::unique_ptr<juce::OutputStream> out(new juce::FileOutputStream(file));
    auto w = fmt.createWriterFor(out, juce::AudioFormatWriterOptions {}
                                          .withSampleRate(48000.0)
                                          .withNumChannels(2)
                                          .withBitsPerSample(32)
                                          .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    REQUIRE(w != nullptr);
    juce::AudioBuffer<float> b(2, frames);
    for (int i = 0; i < frames; ++i)
    {
        b.setSample(0, i, 0.1f + 0.0005f * static_cast<float>(i));
        b.setSample(1, i, -(0.1f + 0.0005f * static_cast<float>(i)));
    }
    REQUIRE(w->writeFromAudioSampleBuffer(b, 0, frames));
    w.reset();
    return file;
}

float srcL(int i) { return 0.1f + 0.0005f * static_cast<float>(i); }

struct Wav { std::vector<float> L, R; bool ok = false; };
Wav readWav(const juce::File& f)
{
    Wav w;
    juce::WavAudioFormat fmt;
    std::unique_ptr<juce::AudioFormatReader> reader(fmt.createReaderFor(new juce::FileInputStream(f), true));
    if (reader == nullptr)
        return w;
    w.ok = true;
    const auto n = static_cast<int>(reader->lengthInSamples);
    juce::AudioBuffer<float> buf(2, std::max(1, n));
    reader->read(&buf, 0, n, 0, true, true);
    w.L.assign(buf.getReadPointer(0), buf.getReadPointer(0) + n);
    w.R.assign(buf.getReadPointer(1), buf.getReadPointer(1) + n);
    return w;
}

/** Sampler `S` with the ramp sound "ramp" (1000 frames) in channel 1, note 0. */
struct SamplerRig
{
    Rig r;
    SamplerRig()
    {
        REQUIRE(isOk(r.send(R"({"id":1,"cmd":"instrument.load","token":"S","plugin":{"format":"internal","fileOrIdentifier":"delta.sampler"}})")));
        const auto f = writeRamp(r.tmp.dir, "ramp.wav", 1000);
        REQUIRE(isOk(r.send(R"({"id":2,"cmd":"sampler.sound.load","token":"S","id":"ramp","path":")" + f.getFullPathName().replace("\\", "\\\\") + "\"}")));
    }
    juce::var events(const juce::String& list) { return r.send(R"({"id":3,"cmd":"events.schedule","token":"S","events":[)" + list + "]}"); }
};

juce::String noteOn(juce::int64 at, const juce::String& extra = {})
{
    return R"({"at":)" + juce::String(at) + R"(,"type":"noteOn","channel":1,"note":0,"velocity":127)" + extra + "}";
}
} // namespace

TEST_CASE("sampler: noteOn offset starts inside the sound with a fade-in", "[prerender][sampler]")
{
    SamplerRig s;
    REQUIRE(isOk(s.events(noteOn(256, R"(,"offset":100)"))));
    std::vector<float> L, R;
    s.r.render(2048, L, R);
    CHECK(firstNonZero(L) == 256);
    const int fade = static_cast<int>(std::lround(0.007 * 48000.0));
    for (int k = 0; k < 1100; ++k)
    {
        const float env = k < fade ? static_cast<float>(k + 1) / static_cast<float>(fade) : 1.0f;
        if (k < 900)
            REQUIRE(L[static_cast<size_t>(256 + k)] == Catch::Approx(srcL(100 + k) * env).margin(2e-4));
        else
            REQUIRE(L[static_cast<size_t>(256 + k)] == 0.0f); // 900 frames remain after the offset
    }
    // Without the offset field nothing changes (no fade-in, starts at frame 0).
    SamplerRig plain;
    REQUIRE(isOk(plain.events(noteOn(256))));
    std::vector<float> L2, R2;
    plain.r.render(1024, L2, R2);
    CHECK(L2[256] == Catch::Approx(srcL(0)).margin(1e-6));
}

TEST_CASE("sampler: an offset beyond the sound plays nothing and does not break the next note", "[prerender][sampler]")
{
    SamplerRig s;
    REQUIRE(isOk(s.events(noteOn(100, R"(,"offset":5000)") + "," + noteOn(600))));
    std::vector<float> L, R;
    s.r.render(2048, L, R);
    CHECK(firstNonZero(L) == 600);
    CHECK(L[600] == Catch::Approx(srcL(0)).margin(1e-6)); // the marker of the first note did not leak into the second
}

TEST_CASE("sampler: noteOff fade_us sets the length of the stopping fade", "[prerender][sampler]")
{
    SamplerRig s;
    REQUIRE(isOk(s.events(noteOn(0) + R"(,{"at":500,"type":"noteOff","channel":1,"note":0,"velocity":1,"fade_us":3000})")));
    std::vector<float> L, R;
    s.r.render(1024, L, R);
    const int fade = 144; // 3 ms at 48 kHz
    CHECK(L[499] == Catch::Approx(srcL(499)).margin(1e-6));
    CHECK(L[500 + 20] < L[500] * 1.01f * srcL(520) / srcL(500)); // already fading
    CHECK(L[500 + fade + 2] == 0.0f);
    CHECK(L[500 + fade / 2] > 0.0f);
}

TEST_CASE("engine: gain event ramps the instrument output sample-accurately", "[prerender][gain]")
{
    SamplerRig s;
    REQUIRE(isOk(s.events(noteOn(0))));
    REQUIRE(isOk(s.events(R"({"at":300,"type":"gain","gain_db":"-inf","ramp":100},{"at":700,"type":"gain","gain_db":0,"ramp":0})")));
    std::vector<float> L, R;
    s.r.render(1000, L, R);
    CHECK(L[299] == Catch::Approx(srcL(299)).margin(1e-6));
    for (int j = 0; j < 100; ++j)
        REQUIRE(L[static_cast<size_t>(300 + j)] == Catch::Approx(srcL(300 + j) * (1.0f - static_cast<float>(j + 1) / 100.0f)).margin(1e-5));
    for (int i = 400; i < 700; ++i)
        REQUIRE(L[static_cast<size_t>(i)] == 0.0f);
    CHECK(L[700] == Catch::Approx(srcL(700)).margin(1e-6)); // step back to unity
    CHECK(L[999] == Catch::Approx(srcL(999)).margin(1e-6));
}

TEST_CASE("engine: gain event across a block boundary keeps ramping", "[prerender][gain]")
{
    SamplerRig s;
    REQUIRE(isOk(s.events(noteOn(0))));
    REQUIRE(isOk(s.events(R"({"at":100,"type":"gain","gain_db":null,"ramp":100})"))); // 100..199 crosses the 128 boundary
    std::vector<float> L, R;
    s.r.render(400, L, R);
    for (int j = 0; j < 100; ++j)
        REQUIRE(L[static_cast<size_t>(100 + j)] == Catch::Approx(srcL(100 + j) * (1.0f - static_cast<float>(j + 1) / 100.0f)).margin(1e-5));
    CHECK(L[250] == 0.0f);
    CHECK(errCode(s.events(R"({"at":0,"type":"gain","gain_db":"loud"})")) == "invalid_field");
}

TEST_CASE("performer: partGain ramps the instrument parts, not the sampler layer", "[prerender][performer]")
{
    Rig r;
    REQUIRE(isOk(r.load("A")));
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"instrument.load","token":"A_au","plugin":{"format":"internal","fileOrIdentifier":"delta.sampler"}})")));
    const auto f = writeRamp(r.tmp.dir, "ramp.wav", 1000);
    REQUIRE(isOk(r.send(R"({"id":2,"cmd":"sampler.sound.load","token":"A_au","id":"frozen","path":")" + f.getFullPathName().replace("\\", "\\\\") + "\"}")));
    REQUIRE(isOk(r.send(R"({"id":1,"cmd":"performer.define","name":"p","leader":"A","parts":[
        {"token":"A","profile":{"profile_id":"a","techniques":[{"id":"ord","path":"Ord","support":"native","select":{"method":"always"}}]}},
        {"token":"A_au","kind":"sampler"}]})")));
    // The plugin part plays a note; the sampler layer plays the sound; the plugin is silenced at 600 and the sound faded in by its offset.
    REQUIRE(isOk(r.send(R"({"id":4,"cmd":"performer.events.schedule","name":"p","events":[
        {"at":0,"type":"noteOn","channel":1,"note":69,"velocity":100},
        {"at":600,"type":"partGain","gain_db":"-inf","ramp_ms":0},
        {"at":200,"type":"sound","id":"frozen","offset":10,"fade_ms":3}]})")));
    std::vector<float> L, R;
    r.render(1500, L, R);
    // Reference: the same without partGain.
    Rig ref;
    REQUIRE(isOk(ref.load("A")));
    REQUIRE(isOk(ref.send(R"({"id":1,"cmd":"instrument.load","token":"A_au","plugin":{"format":"internal","fileOrIdentifier":"delta.sampler"}})")));
    REQUIRE(isOk(ref.send(R"({"id":2,"cmd":"sampler.sound.load","token":"A_au","id":"frozen","path":")" + f.getFullPathName().replace("\\", "\\\\") + "\"}")));
    REQUIRE(isOk(ref.send(R"({"id":1,"cmd":"performer.define","name":"p","leader":"A","parts":[
        {"token":"A","profile":{"profile_id":"a","techniques":[{"id":"ord","path":"Ord","support":"native","select":{"method":"always"}}]}},
        {"token":"A_au","kind":"sampler"}]})")));
    REQUIRE(isOk(ref.send(R"({"id":4,"cmd":"performer.events.schedule","name":"p","events":[
        {"at":0,"type":"noteOn","channel":1,"note":69,"velocity":100},
        {"at":200,"type":"sound","id":"frozen","offset":10,"fade_ms":3}]})")));
    std::vector<float> L0, R0;
    ref.render(1500, L0, R0);
    for (int i = 0; i < 600; ++i)
        REQUIRE(L[static_cast<size_t>(i)] == L0[static_cast<size_t>(i)]);
    // After 600 the plugin part is gone; what is left is the sampler layer = the reference minus the plugin (the sound ends at 200 + 990).
    bool differs = false;
    for (int i = 600; i < 1190; ++i)
        differs = differs || L[static_cast<size_t>(i)] != L0[static_cast<size_t>(i)];
    CHECK(differs);
    CHECK(errCode(r.send(R"({"id":5,"cmd":"performer.events.schedule","name":"p","events":[{"at":0,"type":"partGain","gain_db":0,"part":"nope"}]})")) == "invalid_field");
}

TEST_CASE("capture: background slot runs beside the user's capture and sums instruments", "[prerender][capture]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(rig.load("B")));
    const auto userFile = rig.tmp.dir.getChildFile("user.wav");
    const auto bgDir = rig.tmp.dir.getChildFile("bg");
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"capture.start","path":")" + userFile.getFullPathName().replace("\\", "\\\\") + R"(","at":0})")));
    auto bg = rig.send(R"({"id":2,"cmd":"capture.start","background":true,"path":")" + bgDir.getFullPathName().replace("\\", "\\\\")
                       + R"(","tokens":["A","B"],"sums":[{"name":"AB","tokens":["A","B"]}],"at":0})");
    REQUIRE(isOk(bg));
    CHECK(static_cast<int>(bg["files"].size()) == 3);
    auto st = rig.send(R"({"id":3,"cmd":"engine.status"})");
    CHECK(st["capturing"] == juce::var(true));
    CHECK(st["backgroundCapturing"] == juce::var(true));
    // A second capture of the same kind is refused; the other slot is unaffected.
    CHECK(errCode(rig.send(R"({"id":4,"cmd":"capture.start","background":true,"path":")" + rig.tmp.dir.getChildFile("bg2.wav").getFullPathName().replace("\\", "\\\\") + R"("})")) == "capture_active");
    CHECK(errCode(rig.send(R"({"id":4,"cmd":"capture.start","path":")" + rig.tmp.dir.getChildFile("u2.wav").getFullPathName().replace("\\", "\\\\") + R"("})")) == "capture_active");

    REQUIRE(isOk(rig.send(R"({"id":5,"cmd":"events.schedule","token":"A","events":[{"at":100,"type":"noteOn","channel":1,"note":60,"velocity":100}]})")));
    REQUIRE(isOk(rig.send(R"({"id":5,"cmd":"events.schedule","token":"B","events":[{"at":300,"type":"noteOn","channel":1,"note":67,"velocity":100}]})")));
    std::vector<float> L, R;
    rig.render(3000, L, R);

    // The user's capture stops first and does not end the background one.
    auto userStop = rig.send(R"({"id":6,"cmd":"capture.stop"})");
    REQUIRE(isOk(userStop));
    CHECK(rig.send(R"({"id":7,"cmd":"engine.status"})")["backgroundCapturing"] == juce::var(true));
    CHECK(rig.send(R"({"id":7,"cmd":"capture.status","background":true})")["capturing"] == juce::var(true));
    std::vector<float> L2, R2;
    rig.render(500, L2, R2);
    auto bgStop = rig.send(R"({"id":8,"cmd":"capture.stop","background":true})");
    REQUIRE(isOk(bgStop));
    CHECK(static_cast<juce::int64>(bgStop["droppedFrames"]) == 0);
    CHECK(static_cast<juce::int64>(bgStop["frames"]) == 3500);
    CHECK(errCode(rig.send(R"({"id":9,"cmd":"capture.stop","background":true})")) == "capture_error");

    const auto a = readWav(bgDir.getChildFile("A.wav"));
    const auto b = readWav(bgDir.getChildFile("B.wav"));
    const auto ab = readWav(bgDir.getChildFile("AB.wav"));
    REQUIRE((a.ok && b.ok && ab.ok));
    REQUIRE(ab.L.size() == 3500);
    CHECK(firstNonZero(a.L) == 100);
    CHECK(firstNonZero(b.L) == 300);
    for (size_t i = 0; i < ab.L.size(); ++i)
    {
        REQUIRE(ab.L[i] == Catch::Approx(a.L[i] + b.L[i]).margin(1e-6));
        REQUIRE(ab.R[i] == Catch::Approx(a.R[i] + b.R[i]).margin(1e-6));
    }
    const auto user = readWav(userFile);
    REQUIRE(user.L.size() == 3000);

    CHECK(errCode(rig.send(R"({"id":10,"cmd":"capture.start","background":true,"path":")" + rig.tmp.dir.getChildFile("x.wav").getFullPathName().replace("\\", "\\\\")
                           + R"(","sums":[{"name":"AB","tokens":["A","nope"]}]})")) == "not_loaded");
}
