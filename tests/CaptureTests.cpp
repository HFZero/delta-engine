#include "AllocCounter.h"
#include "Rig.h"
#include <atomic>
#include <thread>

using namespace dtest;

namespace
{
juce::String noteOnAt(const juce::String& token, juce::int64 at, int note = 69)
{
    return R"({"id":1,"cmd":"events.schedule","token":")" + token + R"(","events":[{"at":)" + juce::String(at)
           + R"(,"type":"noteOn","channel":1,"note":)" + juce::String(note) + R"(,"velocity":100}]})";
}

juce::String noteOffAt(const juce::String& token, juce::int64 at, int note = 69)
{
    return R"({"id":1,"cmd":"events.schedule","token":")" + token + R"(","events":[{"at":)" + juce::String(at)
           + R"(,"type":"noteOff","channel":1,"note":)" + juce::String(note) + "}]}";
}

struct Wav
{
    std::vector<float> L, R;
    bool isFloat = false;
    int channels = 0;
    double rate = 0;
    bool ok = false;
};

Wav readWav(const juce::File& f)
{
    Wav w;
    juce::WavAudioFormat fmt;
    std::unique_ptr<juce::AudioFormatReader> reader(fmt.createReaderFor(new juce::FileInputStream(f), true));
    if (reader == nullptr)
        return w;
    w.ok = true;
    w.isFloat = reader->usesFloatingPointData;
    w.channels = static_cast<int>(reader->numChannels);
    w.rate = reader->sampleRate;
    const auto n = static_cast<int>(reader->lengthInSamples);
    juce::AudioBuffer<float> buf(2, std::max(1, n));
    reader->read(&buf, 0, n, 0, true, true);
    w.L.assign(buf.getReadPointer(0), buf.getReadPointer(0) + n);
    w.R.assign(buf.getReadPointer(1), buf.getReadPointer(1) + n);
    return w;
}

juce::String startCmd(const juce::File& path, const juce::String& extra = {})
{
    return R"({"id":1,"cmd":"capture.start","path":")" + path.getFullPathName().replace("\\", "\\\\") + "\"" + extra + "}";
}

const char* stopCmd = R"({"id":1,"cmd":"capture.stop"})";
} // namespace

TEST_CASE("capture: master file is sample-aligned with the engine position", "[capture]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    const auto file = rig.tmp.dir.getChildFile("master.wav");

    auto started = rig.send(startCmd(file, R"(,"at":0)"));
    REQUIRE(isOk(started));
    CHECK(static_cast<juce::int64>(started["startPosition"]) == 0);
    CHECK(started["format"].toString() == "wav-float32");
    CHECK(static_cast<int>(started["channels"]) == 2);
    CHECK(static_cast<int>(started["files"].size()) == 1);
    CHECK(started["files"][0]["source"].toString() == "master");
    CHECK(rig.send(R"({"id":1,"cmd":"engine.status"})")["capturing"] == juce::var(true));

    const juce::int64 at = 1000 + 37;
    REQUIRE(isOk(rig.send(noteOnAt("T", at))));
    std::vector<float> L, R;
    rig.render(4000, L, R);

    auto stopped = rig.send(stopCmd);
    REQUIRE(isOk(stopped));
    CHECK(stopped["capturing"] == juce::var(false));
    CHECK(static_cast<juce::int64>(stopped["startPosition"]) == 0);
    CHECK(static_cast<juce::int64>(stopped["endPosition"]) == 4000);
    CHECK(static_cast<juce::int64>(stopped["frames"]) == 4000);
    CHECK(static_cast<juce::int64>(stopped["droppedFrames"]) == 0);
    CHECK(stopped["files"][0]["frames"] == juce::var(4000));
    CHECK_FALSE(stopped.hasProperty("error"));
    CHECK(rig.send(R"({"id":1,"cmd":"engine.status"})")["capturing"] == juce::var(false));

    const auto w = readWav(file);
    REQUIRE(w.ok);
    CHECK(w.isFloat);
    CHECK(w.channels == 2);
    CHECK(w.rate == 48000.0);
    REQUIRE(w.L.size() == 4000);
    CHECK(firstNonZero(w.L) == at);
    CHECK(w.L == L);
    CHECK(w.R == R);
}

TEST_CASE("capture: `at` inside a block starts mid-chunk", "[capture]")
{
    Rig rig(48000.0, 128);
    REQUIRE(isOk(rig.load("T")));
    REQUIRE(isOk(rig.send(noteOnAt("T", 0))));
    const auto file = rig.tmp.dir.getChildFile("mid.wav");
    auto started = rig.send(startCmd(file, R"(,"at":300)"));
    REQUIRE(isOk(started));
    CHECK(static_cast<juce::int64>(started["startPosition"]) == 300);

    std::vector<float> L, R;
    rig.render(1000, L, R);
    auto stopped = rig.send(stopCmd);
    REQUIRE(isOk(stopped));
    CHECK(static_cast<juce::int64>(stopped["startPosition"]) == 300);
    CHECK(static_cast<juce::int64>(stopped["endPosition"]) == 1000);

    const auto w = readWav(file);
    REQUIRE(w.L.size() == 1000 - 300);
    CHECK(w.L[0] == L[300]);
    for (size_t k = 0; k < w.L.size(); ++k)
        REQUIRE(w.L[k] == L[300 + k]);
}

TEST_CASE("capture: start without `at` waits for the audio thread", "[capture]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    rig.engine.setRunning(true);
    std::atomic<bool> stop { false };
    std::thread audio([&] {
        std::vector<float> l(64), r(64);
        float* ch[2] = { l.data(), r.data() };
        while (!stop)
        {
            rig.engine.process(ch, 2, 64);
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    });

    const auto file = rig.tmp.dir.getChildFile("wait.wav");
    auto started = rig.send(startCmd(file));
    REQUIRE(isOk(started));
    const auto start = static_cast<juce::int64>(started["startPosition"]);
    CHECK(start >= 0);
    CHECK(start % 64 == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    auto status = rig.send(R"({"id":1,"cmd":"capture.status"})");
    CHECK(status["capturing"] == juce::var(true));
    CHECK(static_cast<juce::int64>(status["endPosition"]) > start);
    auto stopped = rig.send(stopCmd);
    stop = true;
    audio.join();
    REQUIRE(isOk(stopped));

    const auto w = readWav(file);
    CHECK(static_cast<juce::int64>(w.L.size()) == static_cast<juce::int64>(stopped["frames"]));
    CHECK(w.L.size() > 0);
}

TEST_CASE("capture: engine not rendering fails after 2 s and leaves no files", "[capture]")
{
    Rig rig;
    const auto file = rig.tmp.dir.getChildFile("never.wav");
    auto reply = rig.send(startCmd(file));
    CHECK_FALSE(isOk(reply));
    CHECK(errCode(reply) == "capture_error");
    CHECK_FALSE(file.exists());
    CHECK(rig.send(R"({"id":1,"cmd":"capture.status"})")["capturing"] == juce::var(false));
}

TEST_CASE("capture: per-token files", "[capture]")
{
    // A single token: `path` is the file; only that instrument is in it.
    {
        Rig rig;
        REQUIRE(isOk(rig.load("A")));
        REQUIRE(isOk(rig.load("B")));
        const auto file = rig.tmp.dir.getChildFile("a.wav");
        REQUIRE(isOk(rig.send(startCmd(file, R"(,"tokens":["A"],"at":0)"))));
        rig.send(noteOnAt("A", 500));
        rig.send(noteOffAt("A", 1000));
        rig.send(noteOnAt("B", 3000, 72));
        std::vector<float> L, R;
        rig.render(5000, L, R);
        REQUIRE(isOk(rig.send(stopCmd)));

        const auto w = readWav(file);
        REQUIRE(w.L.size() == 5000);
        CHECK(firstNonZero(w.L) == 500);
        float late = 0;
        for (size_t i = 3000; i < w.L.size(); ++i)
            late = std::max(late, std::abs(w.L[i]));
        CHECK(late == 0.0f); // B sounds in the master, not in A's file
        float master = 0;
        for (size_t i = 3000; i < L.size(); ++i)
            master = std::max(master, std::abs(L[i]));
        CHECK(master > 0.1f);
    }
    // master + tokens: a directory.
    {
        Rig rig;
        REQUIRE(isOk(rig.load("A")));
        REQUIRE(isOk(rig.load("B")));
        const auto dir = rig.tmp.dir.getChildFile("out");
        auto started = rig.send(startCmd(dir, R"(,"master":true,"tokens":["A"],"at":0)"));
        REQUIRE(isOk(started));
        CHECK(static_cast<int>(started["files"].size()) == 2);
        rig.send(noteOnAt("A", 500));
        rig.send(noteOffAt("A", 1000));
        rig.send(noteOnAt("B", 3000, 72));
        std::vector<float> L, R;
        rig.render(5000, L, R);
        REQUIRE(isOk(rig.send(stopCmd)));

        const auto master = readWav(dir.getChildFile("master.wav"));
        const auto a = readWav(dir.getChildFile("A.wav"));
        REQUIRE(master.L.size() == 5000);
        REQUIRE(a.L.size() == 5000);
        CHECK(master.L == L);
        CHECK(firstNonZero(a.L) == 500);
        CHECK(a.L[3500] == 0.0f);
        CHECK(master.L[3500] != 0.0f);
        CHECK_FALSE(dir.getChildFile("B.wav").exists());
    }
}

TEST_CASE("capture: the render path does not allocate while capturing", "[capture][realtime]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));
    REQUIRE(isOk(rig.load("B")));
    REQUIRE(isOk(rig.send(startCmd(rig.tmp.dir.getChildFile("cap"), R"(,"master":true,"tokens":["A","B"],"at":0)"))));

    std::vector<float> l(128), r(128);
    float* ch[2] = { l.data(), r.data() };
    for (int i = 0; i < 4; ++i) rig.engine.process(ch, 2, 128); // warm-up

    juce::String events = "[";
    for (int i = 0; i < 100; ++i)
        events << (i ? "," : "") << R"({"at":)" << juce::String(512 + i * 3) << R"(,"type":"noteOn","channel":1,"note":)"
               << juce::String(40 + (i % 40)) << R"(,"velocity":90})";
    events << "]";
    for (auto* tok : { "A", "B" })
        REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"events.schedule","token":")" + juce::String(tok) + R"(","events":)" + events + "}")));
    {
        ScopedAllocTracking guard;
        for (int i = 0; i < 40; ++i)
            rig.engine.process(ch, 2, 128);
        CHECK(guard.count() == 0);
    }
    CHECK(firstNonZero(l) != -1);
    auto stopped = rig.send(stopCmd);
    REQUIRE(isOk(stopped));
    CHECK(static_cast<juce::int64>(stopped["droppedFrames"]) == 0);
}

TEST_CASE("capture: errors", "[capture]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("A")));

    SECTION("existing file is never overwritten")
    {
        const auto file = rig.tmp.dir.getChildFile("exists.wav");
        file.replaceWithText("precious");
        auto reply = rig.send(startCmd(file, R"(,"at":0)"));
        CHECK_FALSE(isOk(reply));
        CHECK(errCode(reply) == "file_exists");
        CHECK(file.loadFileAsString() == "precious");
        CHECK(rig.send(R"({"id":1,"cmd":"capture.status"})")["capturing"] == juce::var(false));
    }
    SECTION("one existing file in a directory capture creates nothing")
    {
        const auto dir = rig.tmp.dir.getChildFile("d");
        dir.createDirectory();
        dir.getChildFile("A.wav").replaceWithText("x");
        auto reply = rig.send(startCmd(dir, R"(,"master":true,"tokens":["A"],"at":0)"));
        CHECK(errCode(reply) == "file_exists");
        CHECK_FALSE(dir.getChildFile("master.wav").exists());
        CHECK(dir.getChildFile("A.wav").loadFileAsString() == "x");
    }
    SECTION("second start, stop when idle, unknown token, bad path")
    {
        CHECK(errCode(rig.send(stopCmd)) == "capture_error");
        CHECK(errCode(rig.send(startCmd(rig.tmp.dir.getChildFile("x.wav"), R"(,"tokens":["Nope"],"at":0)"))) == "not_loaded");
        CHECK(errCode(rig.send(R"({"id":1,"cmd":"capture.start","path":"relative.wav"})")) == "invalid_field");
        CHECK(errCode(rig.send(startCmd(rig.tmp.dir.getChildFile("missing-dir").getChildFile("x.wav"), R"(,"at":0)"))) == "capture_error");
        CHECK(errCode(rig.send(startCmd(rig.tmp.dir.getChildFile("x.wav"), R"(,"master":false,"at":0)"))) == "invalid_field");

        REQUIRE(isOk(rig.send(startCmd(rig.tmp.dir.getChildFile("one.wav"), R"(,"at":0)"))));
        CHECK(errCode(rig.send(startCmd(rig.tmp.dir.getChildFile("two.wav"), R"(,"at":0)"))) == "capture_active");
        CHECK_FALSE(rig.tmp.dir.getChildFile("two.wav").exists());
        REQUIRE(isOk(rig.send(stopCmd)));
        CHECK(errCode(rig.send(stopCmd)) == "capture_error");
    }
}

TEST_CASE("capture: overflow keeps the timeline aligned", "[capture]")
{
    Rig rig(48000.0, 128);
    REQUIRE(isOk(rig.load("T")));
    rig.controller.setCaptureRingFrames(512);
    const auto file = rig.tmp.dir.getChildFile("overflow.wav");
    REQUIRE(isOk(rig.send(startCmd(file, R"(,"at":0)"))));
    REQUIRE(isOk(rig.send(noteOnAt("T", 0))));

    rig.controller.setCaptureWriterPaused(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(30)); // let a drain in flight finish
    std::vector<float> L, R;
    rig.render(4096, L, R);
    rig.controller.setCaptureWriterPaused(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    rig.render(1024, L, R); // pays the gap
    rig.controller.setCaptureWriterPaused(true);
    rig.render(1024, L, R); // may leave an unpaid gap at stop
    auto stopped = rig.send(stopCmd);
    REQUIRE(isOk(stopped));

    const auto start = static_cast<juce::int64>(stopped["startPosition"]);
    const auto end = static_cast<juce::int64>(stopped["endPosition"]);
    CHECK(end == 6144);
    CHECK(static_cast<juce::int64>(stopped["droppedFrames"]) > 0);
    const auto w = readWav(file);
    CHECK(static_cast<juce::int64>(w.L.size()) == end - start);
    CHECK(static_cast<juce::int64>(stopped["files"][0]["frames"]) == end - start);
    // The first blocks that fit are intact and in place.
    for (size_t i = 0; i < 256; ++i)
        REQUIRE(w.L[i] == L[i]);
}

TEST_CASE("capture: unloading a captured instrument continues as silence", "[capture]")
{
    Rig rig(48000.0, 128);
    REQUIRE(isOk(rig.load("T")));
    REQUIRE(isOk(rig.send(noteOnAt("T", 0))));
    const auto file = rig.tmp.dir.getChildFile("t.wav");
    REQUIRE(isOk(rig.send(startCmd(file, R"(,"tokens":["T"],"at":0)"))));

    std::vector<float> L, R;
    rig.render(1024, L, R);
    REQUIRE(isOk(rig.send(R"({"id":1,"cmd":"instrument.unload","token":"T"})")));
    rig.render(1024, L, R);
    auto stopped = rig.send(stopCmd);
    REQUIRE(isOk(stopped));
    CHECK(static_cast<juce::int64>(stopped["frames"]) == 2048);

    const auto w = readWav(file);
    REQUIRE(w.L.size() == 2048);
    CHECK(w.L[1000] != 0.0f);
    for (size_t i = 1024; i < w.L.size(); ++i)
        REQUIRE(w.L[i] == 0.0f);
    for (size_t i = 0; i < 1024; ++i)
        REQUIRE(w.L[i] == L[i]);
}

TEST_CASE("capture: unloadAll finalises a running capture", "[capture]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    const auto file = rig.tmp.dir.getChildFile("shutdown.wav");
    REQUIRE(isOk(rig.send(startCmd(file, R"(,"at":0)"))));
    std::vector<float> L, R;
    rig.render(512, L, R);
    rig.controller.unloadAll();
    CHECK(rig.send(R"({"id":1,"cmd":"capture.status"})")["capturing"] == juce::var(false));
    CHECK(readWav(file).L.size() == 512);
}

TEST_CASE("capture: outputPairs records an instrument's aux output pair (engine --aux-outputs)", "[capture]")
{
    Rig rig;
    rig.engine.setAuxOutputs(true); // like --aux-outputs; must be set before the instrument is loaded
    REQUIRE(isOk(rig.load("T")));
    const auto dir = rig.tmp.dir.getChildFile("aux");

    auto started = rig.send(startCmd(dir, R"(,"at":0,"tokens":["T"],"master":true,"outputPairs":3)"));
    REQUIRE(isOk(started));
    REQUIRE(static_cast<int>(started["files"].size()) == 4); // master, T, T.out2, T.out3
    CHECK(started["files"][2]["source"].toString() == "T.out2");

    REQUIRE(isOk(rig.send(noteOnAt("T", 256))));
    std::vector<float> L, R;
    rig.render(4096, L, R);
    REQUIRE(isOk(rig.send(stopCmd)));

    const auto main = readWav(dir.getChildFile("T.wav"));
    const auto aux = readWav(dir.getChildFile("T.out2.wav"));
    const auto none = readWav(dir.getChildFile("T.out3.wav"));
    const auto master = readWav(dir.getChildFile("master.wav"));
    REQUIRE((main.ok && aux.ok && none.ok && master.ok));
    REQUIRE(aux.L.size() == main.L.size());
    float peakMain = 0, peakAux = 0, peakNone = 0, maxErr = 0, peakMaster = 0;
    for (size_t i = 0; i < main.L.size(); ++i)
    {
        peakMain = std::max(peakMain, std::abs(main.L[i]));
        peakAux = std::max({ peakAux, std::abs(aux.L[i]), std::abs(aux.R[i]) });
        peakNone = std::max({ peakNone, std::abs(none.L[i]), std::abs(none.R[i]) });
        maxErr = std::max(maxErr, std::abs(aux.L[i] - 0.5f * main.L[i]));
        peakMaster = std::max(peakMaster, std::abs(master.L[i]));
    }
    CHECK(peakMain > 0.01f);
    CHECK(peakAux > 0.005f);
    CHECK(maxErr < 1e-6f);
    CHECK(peakNone == 0.0f);          // the test instrument has no third pair: silence
    CHECK(peakMaster < 1.05f * peakMain); // aux is not mixed to the master (it would add half the level)
}

TEST_CASE("capture: without --aux-outputs an aux pair is silence", "[capture]")
{
    Rig rig;
    REQUIRE(isOk(rig.load("T")));
    const auto dir = rig.tmp.dir.getChildFile("noaux");
    REQUIRE(isOk(rig.send(startCmd(dir, R"(,"at":0,"tokens":["T"],"outputPairs":2)"))));
    REQUIRE(isOk(rig.send(noteOnAt("T", 256))));
    std::vector<float> L, R;
    rig.render(2048, L, R);
    REQUIRE(isOk(rig.send(stopCmd)));
    const auto aux = readWav(dir.getChildFile("T.out2.wav"));
    REQUIRE(aux.ok);
    float peak = 0;
    for (auto v : aux.L) peak = std::max(peak, std::abs(v));
    CHECK(peak == 0.0f);
    CHECK(errCode(rig.send(startCmd(rig.tmp.dir.getChildFile("bad"), R"(,"tokens":["T"],"outputPairs":9)"))) == "invalid_field");
}
