// Deep parameter access for hosted instruments: id <-> index table, JSON description, and the watcher that
// reports changes made from the plugin's own GUI.
//
// Parameter-table snapshots
//   A ParamTable is an immutable snapshot: ids, id -> index map, the parameter objects and a generation. It is built on
//   the message thread and published to the audio thread with an atomic pointer swap (Engine::publishParamTable).
//   The audio thread only dereferences the published snapshot. A scheduled param event carries the generation it was
//   resolved against and is dropped (counters.paramEventsStale) when the published generation differs.
//
// Threading
//   message thread : ParamWatcher construction / destruction, table(), refresh()
//   any thread     : the JUCE listener callbacks (they only touch preallocated atomics: no allocation, no locks)
//   poll thread    : collect() (non-real-time; drains the atomics)
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace delta
{

/** Parameter ids (VST3 parameter id / AU parameter id as a string; the index as a string when the plugin gives none). */
struct ParamTable
{
    std::vector<juce::String> ids;           // by index
    std::map<juce::String, int> byId;
    std::vector<juce::AudioProcessorParameter*> params; // by index; valid only while this snapshot is the published one
    std::uint32_t generation = 0;

    /** Message thread. Reads the processor's current parameter list. */
    static std::shared_ptr<const ParamTable> build(juce::AudioProcessor& processor, std::uint32_t generation);
    /** A snapshot with no parameters (published while a plugin rebuilds its parameter list). */
    static std::shared_ptr<const ParamTable> empty(std::uint32_t generation);
    int find(const juce::String& id) const
    {
        auto it = byId.find(id);
        return it == byId.end() ? -1 : it->second;
    }
};

/** (the parameter object comes from the snapshot, not from the processor)
    `{index,id,name,label,defaultValue,value,text,numSteps,isDiscrete,isBoolean,automatable,category}` */
juce::var describeParameter(const ParamTable& table, int index);

class Engine;
class Instrument;

class ParamWatcher final : private juce::AudioProcessorListener, private juce::AudioProcessorParameter::Listener
{
public:
    static constexpr int capacity = 16384; // parameters beyond this index are not watched

    /** Takes over the instrument's initial snapshot. The instrument must outlive the watcher. */
    ParamWatcher(Engine& engine, Instrument& instrument);
    ~ParamWatcher() override;

    /** Message thread. The current snapshot, rebuilt and published first if the parameter info changed since the last
        call (normally already done by rebuildIfChanged()). */
    std::shared_ptr<const ParamTable> table();
    /** Message thread. Asks the plugin to rebuild its parameter list (`refreshParameterList`) safely: publishes an
        empty snapshot, waits for the audio thread to leave its block, lets the plugin refresh, publishes the new one. */
    std::shared_ptr<const ParamTable> refresh();
    /** Message thread. Rebuilds and publishes if the plugin reported a parameter-info change (cheap no-op otherwise). */
    void rebuildIfChanged();
    /** Any thread: the plugin changed its parameter info since the table was built (table() would rebuild). */
    bool tableStale() const { return infoGen.load() != builtGen.load(); }
    /** Any thread: the table as last published (never null). */
    std::shared_ptr<const ParamTable> currentTable() const;

    struct Change { int index; float value; };
    /** Poll thread. Moves the changes seen since the last call (latest value per parameter) to `out`.
        Returns true if the plugin reported a parameter-info change since the last call. */
    bool collect(std::vector<Change>& out);

    /** Any thread: a parameter-info change was reported and not yet reported by collect(). */
    bool infoChangePending() const { return infoPending.load(); }

    juce::AudioProcessor& processor() { return proc; }

private:
    void parameterValueChanged(int index, float newValue) override;
    void parameterGestureChanged(int, bool) override {}
    void audioProcessorParameterChanged(juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails& details) override;
    void attachListeners();
    /** Message thread. emptyFirst: retract the old snapshot from the audio thread before touching the plugin's list. */
    void rebuild(bool emptyFirst);

    Engine& engine;
    Instrument& inst;
    juce::AudioProcessor& proc;
    std::uint32_t lastGen = 0;  // message thread
    bool rebuilding = false;    // message thread
    std::recursive_mutex rebuildMutex; // serialises refresh/rebuild (one thread in production; tests run inline)
    mutable std::mutex tableMutex;
    std::shared_ptr<const ParamTable> cached;
    std::atomic<std::uint64_t> builtGen { 0 };

    std::atomic<std::uint64_t> infoGen { 1 };
    std::atomic<bool> infoPending { false };
    std::atomic<bool> anyDirty { false };
    std::unique_ptr<std::atomic<std::uint64_t>[]> dirty;
    std::unique_ptr<std::atomic<float>[]> latest;
};

} // namespace delta
