#include "Params.h"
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

std::shared_ptr<const ParamTable> ParamTable::build(juce::AudioProcessor& processor)
{
    auto t = std::make_shared<ParamTable>();
    const auto& params = processor.getParameters();
    for (int i = 0; i < params.size(); ++i)
    {
        auto id = parameterId(params[i], i);
        if (t->byId.count(id) != 0)
            id = juce::String(i); // duplicate id from a plugin: fall back to the index, which is unique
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

juce::var describeParameter(juce::AudioProcessor& processor, const ParamTable& table, int index)
{
    auto* p = processor.getParameters()[index];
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

ParamWatcher::ParamWatcher(juce::AudioProcessor& p)
    : proc(p),
      dirty(new std::atomic<std::uint64_t>[capacity / 64]),
      latest(new std::atomic<float>[capacity])
{
    for (int i = 0; i < capacity / 64; ++i)
        dirty[i].store(0);
    for (int i = 0; i < capacity; ++i)
        latest[i].store(0.0f);
    proc.addListener(this);
    attachListeners();
    cached = ParamTable::build(proc);
    builtGen = infoGen.load();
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

std::shared_ptr<const ParamTable> ParamWatcher::table(bool forceRebuild)
{
    const auto gen = infoGen.load();
    if (forceRebuild || gen != builtGen)
    {
        builtGen = gen;
        attachListeners();
        auto t = ParamTable::build(proc);
        std::lock_guard<std::mutex> lock(tableMutex);
        cached = std::move(t);
    }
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
