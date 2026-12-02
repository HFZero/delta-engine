// Shared test fixtures: a complete headless engine stack (no device, no plugins, no display).
#pragma once
#include "core/Controller.h"
#include "core/Dispatcher.h"
#include <catch2/catch_test_macros.hpp>
#include <vector>

namespace dtest
{

struct TempDir
{
    juce::File dir;
    TempDir()
    {
        dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                  .getNonexistentChildFile("delta-engine-test-", "", false);
        dir.createDirectory();
    }
    ~TempDir() { dir.deleteRecursively(); }
};

struct Rig
{
    TempDir tmp;
    delta::Engine engine;
    delta::StateStore store;
    delta::PluginLoader loader;
    delta::Controller controller;
    delta::Dispatcher dispatcher;

    explicit Rig(double sampleRate = 48000.0, int blockSize = 128)
        : store(tmp.dir.getChildFile("state")),
          controller(engine, store, loader, [](const std::function<void()>& f) { f(); }),
          dispatcher(controller)
    {
        engine.prepare(sampleRate, blockSize);
    }

    juce::var send(const juce::String& json)
    {
        return juce::JSON::parse(dispatcher.handleLine(json).replyLine);
    }

    juce::var load(const juce::String& token)
    {
        return send(R"({"id":1,"cmd":"instrument.load","token":")" + token
                    + R"(","plugin":{"format":"internal","fileOrIdentifier":"delta.test.sine"}})");
    }

    /** Renders `total` samples in blocks of `block`, appending to L / R. */
    void render(int total, std::vector<float>& L, std::vector<float>& R, int block = 128)
    {
        std::vector<float> l(static_cast<size_t>(block)), r(static_cast<size_t>(block));
        float* ch[2] = { l.data(), r.data() };
        for (int done = 0; done < total;)
        {
            const int n = std::min(block, total - done);
            engine.process(ch, 2, n);
            L.insert(L.end(), l.begin(), l.begin() + n);
            R.insert(R.end(), r.begin(), r.begin() + n);
            done += n;
        }
    }
};

inline int firstNonZero(const std::vector<float>& v)
{
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] != 0.0f)
            return static_cast<int>(i);
    return -1;
}

inline bool isOk(const juce::var& reply) { return static_cast<bool>(reply["ok"]); }
inline juce::String errCode(const juce::var& reply) { return reply["error"]["code"].toString(); }

} // namespace dtest
