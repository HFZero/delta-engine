// Templates: a named list of Registry tokens with how to load each ("one template as data").
// File: <stateDir>/templates/<name>.template.json. Loading runs on a worker thread that loads the
// instruments one by one (each load hops to the message thread on its own, so other socket clients and
// the audio thread are never blocked for the whole template).
#pragma once
#include "Acoustics.h"
#include "Master.h"
#include "Controller.h"
#include "EventHub.h"
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace delta
{

class TemplateService
{
public:
    TemplateService(Controller& controller, StateStore& store, EventHub* hub = nullptr);
    ~TemplateService();

    /** Optional: templates then carry the "acoustics" block (hall, mix, mode, balance, source placements). */
    void setAcoustics(AcousticsService* a) { acoustics = a; }
    /** Optional: templates then also carry the "master" block (gain, limiter). */
    void setMaster(MasterService* m) { master = m; }

    juce::File directory() const { return store.directory().getChildFile("templates"); }
    juce::File fileFor(const juce::String& name) const { return directory().getChildFile(name + ".template.json"); }

    // Each returns the reply body; failures throw protocol::ProtocolError.
    juce::var save(const juce::String& name, const std::optional<juce::StringArray>& tokens, bool overwrite);
    /** Starts the background load and returns at once with {jobId, name, total}. */
    juce::var load(const juce::String& name);
    juce::var status(const juce::String& jobId) const;
    juce::var list() const;

    /** Engine start option `--template <name>`: starts the load. Returns an error message, or empty on success. */
    juce::String startAtLaunch(const juce::String& name, juce::String* jobId = nullptr);

    /** Stops after the instrument currently loading and joins all workers. */
    void cancelAll();

    static bool isValidName(const juce::String& name);

private:
    struct Item
    {
        juce::String token;
        PluginRef plugin;
        juce::String stateToken; // empty = none
        std::optional<bool> onTop;
        juce::var initEvents; // void = none in the template (the token's stored init events are used)
        int initDelayMs = 0;
    };
    struct ItemResult
    {
        juce::String token;
        juce::String status; // loaded | skipped | failed
        juce::String reason;
        juce::String state;  // applied | none | "" (skipped / failed before load)
        juce::String init;   // applied | none | "" (skipped / failed before load)
        double loadMs = 0.0;
        std::int64_t rssBytes = 0;
    };
    struct Job
    {
        juce::String id, name;
        std::vector<Item> items;
        bool running = true;
        int done = 0;
        juce::String current;
        std::vector<ItemResult> results;
        juce::var acoustics;           // the template's "acoustics" block (void = none)
        juce::String acousticsResult;  // "" = none, "applied", or "failed: ..."
        juce::var master;              // the template's "master" block (void = none)
        juce::String masterResult;     // "" = none, "applied", or "failed: ..."
        double startMs = 0.0, endMs = 0.0;
        std::int64_t rssBytes = 0;
    };

    std::vector<Item> parse(const juce::String& name, juce::var* acousticsBlock = nullptr, juce::var* masterBlock = nullptr) const; // throws template_error
    void applyAcoustics(Job& job);
    void applyMaster(Job& job);
    juce::var snapshotLocked(const Job& j, bool full) const;
    void publishLocked(const Job& j);
    void run(std::shared_ptr<Job> job);
    ItemResult loadOne(const Item& item);

    Controller& controller;
    StateStore& store;
    EventHub* hub;
    AcousticsService* acoustics = nullptr;
    MasterService* master = nullptr;

    mutable std::mutex mutex;
    std::map<juce::String, std::shared_ptr<Job>> jobs;
    std::vector<juce::String> jobOrder;
    std::vector<std::thread> workers;
    std::mutex runMutex; // one template loads at a time
    std::atomic<bool> cancelled { false };
    int nextJob = 1;
};

} // namespace delta
