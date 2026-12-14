#include "EngineSettings.h"

namespace delta
{

EngineSettings EngineSettings::load(const juce::File& file, juce::String* error)
{
    EngineSettings s;
    if (!file.existsAsFile())
        return s;
    const auto v = juce::JSON::parse(file);
    if (!v.isObject())
    {
        if (error != nullptr)
            *error = "engine settings file is not a JSON object: " + file.getFullPathName();
        return s;
    }
    if (v.hasProperty("bufferSize") && static_cast<int>(v["bufferSize"]) >= 16 && static_cast<int>(v["bufferSize"]) <= 4096)
        s.bufferSize = static_cast<int>(v["bufferSize"]);
    if (v.hasProperty("renderThreads") && static_cast<int>(v["renderThreads"]) >= 1 && static_cast<int>(v["renderThreads"]) <= 16)
        s.renderThreads = static_cast<int>(v["renderThreads"]);
    return s;
}

juce::String EngineSettings::save(const juce::File& file) const
{
    auto* o = new juce::DynamicObject();
    if (bufferSize)
        o->setProperty("bufferSize", *bufferSize);
    if (renderThreads)
        o->setProperty("renderThreads", *renderThreads);
    const auto text = juce::JSON::toString(juce::var(o), false);
    if (!file.getParentDirectory().createDirectory())
        return "cannot create " + file.getParentDirectory().getFullPathName();
    const auto tmp = file.getSiblingFile(file.getFileName() + ".tmp");
    if (!tmp.replaceWithText(text))
        return "cannot write " + tmp.getFullPathName();
    if (!tmp.moveFileTo(file))
        return "cannot replace " + file.getFullPathName();
    return {};
}

} // namespace delta
