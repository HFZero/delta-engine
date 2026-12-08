// Built-in sampler (delta.sampler): sound.load / set / remove / list, playback, performer `sound` events.
#include "Rig.h"
#include <catch2/catch_approx.hpp>
#include <cmath>

using namespace dtest;

namespace
{
/** Stereo 32-bit float WAV: L[i] = 0.1 + 0.0005 i, R[i] = -L[i]. */
juce::File writeRamp(const juce::File& dir, const juce::String& name, int frames, double rate = 48000.0)
{
    auto file = dir.getChildFile(name);
    juce::WavAudioFormat fmt;
    std::unique_ptr<juce::OutputStream> out(new juce::FileOutputStream(file));
    auto w = fmt.createWriterFor(out, juce::AudioFormatWriterOptions {}
                                          .withSampleRate(rate)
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

juce::var loadSampler(Rig& r, const juce::String& token)
{
    return r.send(R"({"id":1,"cmd":"instrument.load","token":")" + token
                  + R"(","plugin":{"format":"internal","fileOrIdentifier":"delta.sampler"}})");
}

juce::var loadSound(Rig& r, const juce::String& token, const juce::String& id, const juce::File& f, const juce::String& extra = {})
{
    return r.send(R"({"id":2,"cmd":"sampler.sound.load","token":")" + token + R"(","id":")" + id + R"(","path":")"
                  + f.getFullPathName().replace("\\", "\\\\") + "\"" + extra + "}");
}

juce::var play(Rig& r, const juce::String& token, const juce::var& sound, juce::int64 at, int velocity = 127, int offVelocity = 0, juce::int64 offAt = -1)
{
    const int ch = static_cast<int>(sound["channel"]), note = static_cast<int>(sound["note"]);
    auto ev = R"([{"at":)" + juce::String(at) + R"(,"type":"noteOn","channel":)" + juce::String(ch) + R"(,"note":)" + juce::String(note)
              + R"(,"velocity":)" + juce::String(velocity) + "}";
    if (offAt >= 0)
        ev += R"(,{"at":)" + juce::String(offAt) + R"(,"type":"noteOff","channel":)" + juce::String(ch) + R"(,"note":)" + juce::String(note)
              + R"(,"velocity":)" + juce::String(offVelocity) + "}";
    ev += "]";
    return r.send(R"({"id":3,"cmd":"events.schedule","token":")" + token + R"(","events":)" + ev + "}");
}
} // namespace

TEST_CASE("sampler: loads a sound, plays it sample-exact and stops at the end", "[sampler]")
{
    Rig r;
    REQUIRE(isOk(loadSampler(r, "S")));
    const auto f = writeRamp(r.tmp.dir, "ramp.wav", 1000);
    const auto sound = loadSound(r, "S", "ramp", f);
    REQUIRE(isOk(sound));
    CHECK(static_cast<int>(sound["frames"]) == 1000);
    CHECK(static_cast<int>(sound["channel"]) == 1);
    CHECK(static_cast<int>(sound["note"]) == 0);
    REQUIRE(isOk(play(r, "S", sound, 256)));

    std::vector<float> L, R;
    r.render(2048, L, R);
    CHECK(firstNonZero(L) == 256);
    for (int i = 0; i < 1000; ++i)
    {
        REQUIRE(L[static_cast<size_t>(256 + i)] == Catch::Approx(srcL(i)).margin(1e-6));
        REQUIRE(R[static_cast<size_t>(256 + i)] == Catch::Approx(-srcL(i)).margin(1e-6));
    }
    CHECK(L[256 + 1000] == 0.0f);
    CHECK(L[2047] == 0.0f);
}

TEST_CASE("sampler: reverse, tuning an octave down, gain and region", "[sampler]")
{
    Rig r;
    REQUIRE(isOk(loadSampler(r, "S")));
    const auto f = writeRamp(r.tmp.dir, "ramp.wav", 1000);
    const auto rev = loadSound(r, "S", "rev", f, R"(,"reverse":true)");
    REQUIRE(isOk(rev));
    CHECK(static_cast<bool>(rev["reverse"]));
    const auto down = loadSound(r, "S", "down", f, R"(,"semitones":-12)");
    const auto quiet = loadSound(r, "S", "quiet", f, R"(,"gain_db":-6.0206)");
    const auto region = loadSound(r, "S", "region", f, R"(,"start":100,"end":200)");
    REQUIRE(isOk(down));
    REQUIRE(isOk(quiet));
    REQUIRE(isOk(region));
    CHECK(static_cast<int>(down["note"]) == 1); // each id takes the next free slot

    SECTION("reverse")
    {
        REQUIRE(isOk(play(r, "S", rev, 0)));
        std::vector<float> L, R;
        r.render(1200, L, R);
        for (int i = 0; i < 1000; ++i)
            REQUIRE(L[static_cast<size_t>(i)] == Catch::Approx(srcL(999 - i)).margin(1e-6));
        CHECK(L[1000] == 0.0f);
    }
    SECTION("octave down plays at half speed and lasts twice as long")
    {
        REQUIRE(isOk(play(r, "S", down, 0)));
        std::vector<float> L, R;
        r.render(2200, L, R);
        for (int k = 0; k < 900; ++k)
            REQUIRE(L[static_cast<size_t>(2 * k)] == Catch::Approx(srcL(k)).margin(1e-5)); // even output frames land on source frames
        CHECK(L[1999] != 0.0f);
        CHECK(L[2001] == 0.0f);
    }
    SECTION("gain")
    {
        REQUIRE(isOk(play(r, "S", quiet, 0)));
        std::vector<float> L, R;
        r.render(200, L, R);
        CHECK(L[10] == Catch::Approx(srcL(10) * 0.5f).margin(1e-5));
    }
    SECTION("velocity scales linearly")
    {
        REQUIRE(isOk(play(r, "S", rev, 0, 64)));
        std::vector<float> L, R;
        r.render(20, L, R);
        CHECK(L[0] == Catch::Approx(srcL(999) * 64.0f / 127.0f).margin(1e-5));
    }
    SECTION("start / end select a region")
    {
        REQUIRE(isOk(play(r, "S", region, 0)));
        std::vector<float> L, R;
        r.render(300, L, R);
        CHECK(L[0] == Catch::Approx(srcL(100)).margin(1e-6));
        CHECK(L[99] == Catch::Approx(srcL(199)).margin(1e-6));
        CHECK(L[100] == 0.0f);
    }
}

TEST_CASE("sampler: sound.set changes a slot live, noteOff velocity 1 stops with a fade", "[sampler]")
{
    Rig r;
    REQUIRE(isOk(loadSampler(r, "S")));
    const auto f = writeRamp(r.tmp.dir, "ramp.wav", 4800);
    const auto sound = loadSound(r, "S", "a", f);
    REQUIRE(isOk(sound));

    auto set = r.send(R"({"id":4,"cmd":"sampler.sound.set","token":"S","id":"a","reverse":true,"gain_db":-12})");
    REQUIRE(isOk(set));
    CHECK(static_cast<bool>(set["reverse"]));
    CHECK(static_cast<double>(set["gain_db"]) == Catch::Approx(-12.0).margin(0.01));
    CHECK(isOk(r.send(R"({"id":5,"cmd":"sampler.sound.set","token":"S","id":"a","reverse":false,"gain_db":0})")));
    CHECK(errCode(r.send(R"({"id":6,"cmd":"sampler.sound.set","token":"S","id":"a","gain_db":99})")) == "invalid_field");
    CHECK(errCode(r.send(R"({"id":7,"cmd":"sampler.sound.set","token":"S","id":"nope","gain_db":0})")) == "invalid_field");

    // velocity 0 noteOff is bookkeeping: the one-shot keeps playing
    REQUIRE(isOk(play(r, "S", sound, 0, 127, 0, 10)));
    std::vector<float> L, R;
    r.render(1000, L, R);
    CHECK(L[999] != 0.0f);

    // CC123 stops every voice of the channel with a 5 ms fade (240 frames at 48 kHz)
    REQUIRE(isOk(r.send(R"({"id":11,"cmd":"events.schedule","token":"S","events":[{"at":1000,"type":"cc","channel":1,"controller":123,"value":0}]})")));
    std::vector<float> L2, R2;
    r.render(1000, L2, R2);
    CHECK(L2[10] != 0.0f);
    CHECK(L2[500] == 0.0f);
    CHECK(L2[999] == 0.0f);

    // noteOff with velocity 1 stops one sound with a fade
    const auto b = loadSound(r, "S", "b", f);
    REQUIRE(isOk(b));
    REQUIRE(isOk(play(r, "S", b, 2000, 127, 1, 2100)));
    std::vector<float> L3, R3;
    r.render(1000, L3, R3);
    CHECK(L3[50] != 0.0f);
    CHECK(L3[100 + 300] == 0.0f);
    CHECK(L3[999] == 0.0f);

    const auto list = r.send(R"({"id":8,"cmd":"sampler.sound.list","token":"S"})");
    REQUIRE(isOk(list));
    CHECK(list["sounds"].size() == 2);
    CHECK(isOk(r.send(R"({"id":9,"cmd":"sampler.sound.remove","token":"S","id":"a"})")));
    CHECK(errCode(r.send(R"({"id":10,"cmd":"sampler.sound.remove","token":"S","id":"a"})")) == "invalid_field");
}

TEST_CASE("sampler: errors", "[sampler]")
{
    Rig r;
    REQUIRE(isOk(loadSampler(r, "S")));
    REQUIRE(isOk(r.load("T")));
    const auto f = writeRamp(r.tmp.dir, "ramp.wav", 100);
    CHECK(errCode(loadSound(r, "T", "a", f)) == "invalid_field");       // not a sampler
    CHECK(errCode(loadSound(r, "X", "a", f)) == "not_loaded");
    CHECK(errCode(loadSound(r, "S", "a b", f)) == "invalid_field");     // bad id
    CHECK(errCode(loadSound(r, "S", "a", r.tmp.dir.getChildFile("missing.wav"))) == "invalid_field");
    CHECK(errCode(r.send(R"({"id":1,"cmd":"sampler.sound.load","token":"S","id":"a","path":"relative.wav"})")) == "invalid_field");
}

TEST_CASE("sampler: a replaced sound keeps its slot", "[sampler]")
{
    Rig r;
    REQUIRE(isOk(loadSampler(r, "S")));
    const auto a = loadSound(r, "S", "a", writeRamp(r.tmp.dir, "a.wav", 100));
    const auto b = loadSound(r, "S", "b", writeRamp(r.tmp.dir, "b.wav", 100));
    const auto a2 = loadSound(r, "S", "a", writeRamp(r.tmp.dir, "a2.wav", 200));
    REQUIRE(isOk(a2));
    CHECK(static_cast<int>(a2["slot"]) == static_cast<int>(a["slot"]));
    CHECK(static_cast<int>(b["slot"]) != static_cast<int>(a["slot"]));
    CHECK(static_cast<int>(a2["frames"]) == 200);
}

TEST_CASE("performer: audio layer plays `sound` events through the same output", "[sampler][performer]")
{
    Rig r;
    REQUIRE(isOk(r.load("A")));
    REQUIRE(isOk(loadSampler(r, "A_au")));
    const auto f = writeRamp(r.tmp.dir, "ramp.wav", 500);
    REQUIRE(isOk(loadSound(r, "A_au", "frozen", f)));
    auto d = r.send(R"({"id":1,"cmd":"performer.define","name":"p","leader":"A","parts":[
        {"token":"A","profile":{"profile_id":"a","techniques":[{"id":"ord","path":"Ord","support":"native","select":{"method":"always"}}]}},
        {"token":"A_au","kind":"sampler"}]})");
    REQUIRE(isOk(d));
    CHECK(d["parts"][1]["kind"].toString() == "sampler");

    auto reply = r.send(R"({"id":2,"cmd":"performer.events.schedule","name":"p","events":[
        {"at":100,"type":"sound","id":"frozen"},
        {"at":100,"type":"cc","controller":11,"value":90}]})");
    REQUIRE(isOk(reply));
    CHECK(reply["routed"][0]["part"].toString() == "A_au");
    CHECK(reply["routed"][0]["sound"].toString() == "frozen");

    std::vector<float> L, R;
    r.render(800, L, R);
    CHECK(firstNonZero(L) == 100); // the modelled part A (test sine, no note) is silent; the sampler plays at 100
    CHECK(L[100] == Catch::Approx(srcL(0)).margin(1e-5));

    CHECK(errCode(r.send(R"({"id":3,"cmd":"performer.events.schedule","name":"p","events":[{"at":0,"type":"sound","id":"nope"}]})")) == "invalid_field");
    auto gain = r.send(R"({"id":4,"cmd":"performer.events.schedule","name":"p","events":[{"at":2000,"type":"sound","id":"frozen","gain_db":-6,"until":2100}]})");
    REQUIRE(isOk(gain));
    CHECK(static_cast<int>(gain["routed"][0]["velocity"]) == 64);
    auto stop = r.send(R"({"id":5,"cmd":"performer.events.schedule","name":"p","events":[{"at":2200,"type":"soundStop","id":"frozen"}]})");
    REQUIRE(isOk(stop));
    CHECK(static_cast<int>(stop["accepted"]) == 1);
}
