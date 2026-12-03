// Shared test fixtures: a complete headless engine stack (no device, no plugins, no display).
#pragma once
#include "core/Acoustics.h"
#include "core/AppMode.h"
#include "core/Controller.h"
#include "core/Dispatcher.h"
#include "core/Performer.h"
#include "core/PluginScanService.h"
#include "core/TemplateService.h"
#include <catch2/catch_test_macros.hpp>
#include <map>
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

/** Window host that only records what it was asked to do (no display). */
struct FakeWindows final : delta::IWindowHost
{
    struct Call { std::optional<std::pair<int, int>> topLeft; bool onTop = false; };
    std::vector<Call> shows;
    std::map<juce::String, std::pair<int, int>> pos; // live or remembered
    std::map<juce::String, bool> shown;

    juce::Result show(const juce::String& token, juce::AudioProcessor&, bool onTop,
                      std::optional<std::pair<int, int>> topLeft) override
    {
        shows.push_back({ topLeft, onTop });
        if (topLeft)
            pos[token] = *topLeft;
        else if (!shown[token])
            pos[token] = { 640, 360 }; // "centred"
        top[token] = onTop;
        shown[token] = true;
        emit(token, true);
        return juce::Result::ok();
    }
    void hide(const juce::String& token) override
    {
        const bool was = shown[token];
        shown[token] = false;
        if (was)
            emit(token, false);
    }
    void setListener(std::function<void(const delta::WindowEvent&)> l) override { listener = std::move(l); }
    std::function<void(const delta::WindowEvent&)> listener;
    std::map<juce::String, bool> top;

    void emit(const juce::String& token, bool visible)
    {
        if (listener)
            listener({ token, visible, top[token], geometry(token).value() });
    }
    int frameWidth = 1010, frameHeight = 700;
    delta::ScreenRect screen { 0, 0, 1920, 1055 };
    std::optional<delta::WindowGeometry> geometry(const juce::String& token) const override
    {
        auto it = pos.find(token);
        if (it == pos.end())
            return std::nullopt;
        return delta::WindowGeometry { it->second.first, it->second.second, frameWidth, frameHeight, screen };
    }
    /** The user dragged the window (what the real host reports after its 200 ms debounce). */
    void simulateUserMove(const juce::String& token, int x, int y) { pos[token] = { x, y }; emit(token, true); }
    /** The user pressed the close button. */
    void simulateUserClose(const juce::String& token) { hide(token); }
    bool isShown(const juce::String& token) const override
    {
        auto it = shown.find(token);
        return it != shown.end() && it->second;
    }
    std::optional<std::pair<int, int>> lastTopLeft(const juce::String& token) const override
    {
        auto it = pos.find(token);
        return it == pos.end() ? std::nullopt : std::make_optional(it->second);
    }
};

struct Rig
{
    TempDir tmp;
    delta::Engine engine;
    delta::StateStore store;
    delta::PluginLoader loader;
    delta::PluginScanService scanService;
    delta::EventHub hub;
    delta::Controller controller;
    delta::TemplateService templates;
    delta::AcousticsService acoustics;
    delta::MasterService master;
    std::vector<bool> appModeCalls; // what the fake platform switch was asked for
    delta::AppModeService appMode;
    delta::PerformerService performers;
    delta::Dispatcher dispatcher;

    /** `stateDir` (optional) reuses an existing state directory, e.g. to simulate an engine restart. */
    explicit Rig(double sampleRate = 48000.0, int blockSize = 128, delta::IWindowHost* windows = nullptr,
                 const juce::File& stateDir = {})
        : store(stateDir == juce::File() ? tmp.dir.getChildFile("state") : stateDir),
          scanService(tmp.dir.getChildFile("state").getChildFile("plugin-cache.json"), juce::File(DELTA_TEST_SCANNER)),
          hub(engine),
          controller(engine, store, loader, scanService, [](const std::function<void()>& f) { f(); }, windows),
          templates(controller, store, &hub),
          acoustics(engine, controller, store),
          master(engine.master(), store),
          appMode([](const std::function<void()>& f) { f(); }, [this](bool regular) { appModeCalls.push_back(regular); }),
          performers(engine, controller, store),
          dispatcher(controller, &hub, &templates, &acoustics, &master, &appMode, &performers)
    {
        templates.setAcoustics(&acoustics);
        templates.setMaster(&master);
        acoustics.configure({}); // the delta-acoustics checkout the tests were built with (if any)
        controller.setEventHub(&hub);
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
