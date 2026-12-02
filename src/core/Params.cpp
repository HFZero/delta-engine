#include "Params.h"
#include "Engine.h"
#include "Protocol.h"

namespace delta
{

namespace pr = protocol;

static juce::String parameterId(juce::AudioProcessorParameter* p, int index)
{
    if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(p))
        if (withId->paramID.isNotEmpty())
            return withId->paramID;
    return juce::String(index);
}

std::shared_ptr<const ParamTable> ParamTable::empty(std::uint32_t generation)
{
    auto t = std::make_shared<ParamTable>();
    t->generation = generation;
    return t;
}

std::shared_ptr<const ParamTable> ParamTable::build(juce::AudioProcessor& processor, std::uint32_t generation)
{
    auto t = std::make_shared<ParamTable>();
    t->generation = generation;
    const auto& params = processor.getParameters();
    for (int i = 0; i < params.size(); ++i)
    {
        auto id = parameterId(params[i], i);
        if (t->byId.count(id) != 0)
            id = juce::String(i); // duplicate id from a plugin: fall back to the index, which is unique
        t->params.push_back(params[i]);
        t->ids.push_back(id);
        t->byId[id] = i;
    }
    return t;
}

static const char* categoryName(juce::AudioProcessorParameter::Category c)
{
    using C = juce::AudioProcessorParameter;
    switch (c)
    {
        case C::inputGain: return "inputGain";
        case C::outputGain: return "outputGain";
        case C::inputMeter: return "inputMeter";
        case C::outputMeter: return "outputMeter";
        case C::compressorLimiterGainReductionMeter: return "compressorLimiterGainReductionMeter";
        case C::expanderGateGainReductionMeter: return "expanderGateGainReductionMeter";
        case C::analysisMeter: return "analysisMeter";
        case C::otherMeter: return "otherMeter";
        case C::genericParameter:
        default: return "generic";
    }
}

juce::var describeParameter(const ParamTable& table, int index)
{
    auto* p = table.params[static_cast<size_t>(index)];
    const float v = p->getValue();
    return pr::makeObject({ { "index", index },
                            { "id", table.ids[static_cast<size_t>(index)] },
                            { "name", p->getName(128) },
                            { "label", p->getLabel() },
                            { "defaultValue", static_cast<double>(p->getDefaultValue()) },
                            { "value", static_cast<double>(v) },
                            { "text", p->getText(v, 128) },
                            { "numSteps", p->getNumSteps() },
                            { "isDiscrete", p->isDiscrete() },
                            { "isBoolean", p->isBoolean() },
                            { "automatable", p->isAutomatable() },
                            { "category", categoryName(p->getCategory()) } });
}

ParamWatcher::ParamWatcher(Engine& e, Instrument& i)
    : engine(e),
      inst(i),
      proc(i.processor()),
      dirty(new std::atomic<std::uint64_t>[capacity / 64]),
      latest(new std::atomic<float>[capacity])
{
    for (int k = 0; k < capacity / 64; ++k)
        dirty[k].store(0);
    for (int k = 0; k < capacity; ++k)
        latest[k].store(0.0f);
    cached = inst.paramTableOwner(); // built by the Instrument and already published
    lastGen = cached->generation;
    builtGen = infoGen.load();
    proc.addListener(this);
    attachListeners();
}

ParamWatcher::~ParamWatcher()
{
    proc.removeListener(this);
    for (auto* p : proc.getParameters())
        p->removeListener(this);
}

void ParamWatcher::attachListeners()
{
    // remove-then-add: a no-op remove for parameters we never attached, and no duplicates for ones we did.
    // (Parameters that a refresh destroyed are not in the list any more and are never touched.)
    for (auto* p : proc.getParameters())
    {
        p->removeListener(this);
        p->addListener(this);
    }
}

void ParamWatcher::rebuild(bool emptyFirst)
{
    std::lock_guard<std::recursive_mutex> guard(rebuildMutex);
    rebuilding = true;
    if (emptyFirst)
        engine.publishParamTable(inst, ParamTable::empty(++lastGen)); // audio thread no longer touches the old objects
    builtGen = infoGen.load();
    attachListeners();
    auto t = ParamTable::build(proc, ++lastGen);
    engine.publishParamTable(inst, t);
    {
        std::lock_guard<std::mutex> lock(tableMutex);
        cached = std::move(t);
    }
    rebuilding = false;
}

std::shared_ptr<const ParamTable> ParamWatcher::refresh()
{
    {
        std::lock_guard<std::recursive_mutex> guard(rebuildMutex);
        rebuilding = true;
        engine.publishParamTable(inst, ParamTable::empty(++lastGen));
        proc.refreshParameterList(); // the plugin may destroy and recreate its parameter objects here
        rebuilding = false;
        rebuild(false);
    }
    return currentTable();
}

void ParamWatcher::rebuildIfChanged()
{
    std::lock_guard<std::recursive_mutex> guard(rebuildMutex);
    if (infoGen.load() != builtGen)
        rebuild(true);
}

std::shared_ptr<const ParamTable> ParamWatcher::table()
{
    rebuildIfChanged();
    return currentTable();
}

std::shared_ptr<const ParamTable> ParamWatcher::currentTable() const
{
    std::lock_guard<std::mutex> lock(tableMutex);
    return cached;
}

void ParamWatcher::parameterValueChanged(int index, float newValue)
{
    if (index < 0 || index >= capacity)
        return;
    latest[index].store(newValue, std::memory_order_relaxed);
    dirty[index / 64].fetch_or(std::uint64_t(1) << (index % 64), std::memory_order_release);
    anyDirty.store(true, std::memory_order_release);
}

void ParamWatcher::audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails& details)
{
    if (!details.parameterInfoChanged)
        return;
    infoGen.fetch_add(1);
    infoPending.store(true);
    // On the message thread react at once (nothing to wait for: the plugin has already changed its list, so the
    // audio thread must stop using the old snapshot now). Otherwise the controller's poll thread hops to the
    // message thread within ~20 ms, and table() rebuilds on demand in the meantime.
    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    if (mm != nullptr && mm->isThisTheMessageThread() && !rebuilding)
        rebuild(true);
}

bool ParamWatcher::collect(std::vector<Change>& out)
{
    if (anyDirty.exchange(false, std::memory_order_acquire))
        for (int w = 0; w < capacity / 64; ++w)
        {
            auto bits = dirty[w].exchange(0, std::memory_order_acquire);
            while (bits != 0)
            {
                const int b = __builtin_ctzll(bits);
                bits &= bits - 1;
                const int idx = w * 64 + b;
                out.push_back({ idx, latest[idx].load(std::memory_order_relaxed) });
            }
        }
    return infoPending.exchange(false);
}

} // namespace delta
