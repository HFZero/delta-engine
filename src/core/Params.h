// Deep parameter access for hosted instruments: id <-> index table, JSON description, and the watcher that
// reports changes made from the plugin's own GUI.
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

    static std::shared_ptr<const ParamTable> build(juce::AudioProcessor& processor);
    int find(const juce::String& id) const
    {
        auto it = byId.find(id);
        return it == byId.end() ? -1 : it->second;
    }
};

/** `{index,id,name,label,defaultValue,value,text,numSteps,isDiscrete,isBoolean,automatable,category}` */
juce::var describeParameter(juce::AudioProcessor& processor, const ParamTable& table, int index);

class ParamWatcher final : private juce::AudioProcessorListener, private juce::AudioProcessorParameter::Listener
{
public:
    static constexpr int capacity = 16384; // parameters beyond this index are not watched

    explicit ParamWatcher(juce::AudioProcessor& processor);
    ~ParamWatcher() override;

    /** Message thread. The id table, rebuilt (and listeners re-attached) when the parameter info changed since
        the last call or when `forceRebuild`. */
    std::shared_ptr<const ParamTable> table(bool forceRebuild = false);
    /** Any thread: the table as last built (never null). May lag a parameter-info change until table() runs. */
    std::shared_ptr<const ParamTable> currentTable() const;

    struct Change { int index; float value; };
    /** Poll thread. Moves the changes seen since the last call (latest value per parameter) to `out`.
        Returns true if the plugin reported a parameter-info change since the last call. */
    bool collect(std::vector<Change>& out);

    juce::AudioProcessor& processor() { return proc; }

private:
    void parameterValueChanged(int index, float newValue) override;
    void parameterGestureChanged(int, bool) override {}
    void audioProcessorParameterChanged(juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails& details) override;
    void attachListeners();

    juce::AudioProcessor& proc;
    mutable std::mutex tableMutex;
    std::shared_ptr<const ParamTable> cached;
    std::uint64_t builtGen = 0;

    std::atomic<std::uint64_t> infoGen { 1 };
    std::atomic<bool> infoPending { false };
    std::atomic<bool> anyDirty { false };
    std::unique_ptr<std::atomic<std::uint64_t>[]> dirty;
    std::unique_ptr<std::atomic<float>[]> latest;
};

} // namespace delta
