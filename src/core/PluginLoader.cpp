#include "PluginLoader.h"
#include "Protocol.h"
#include "TestSineProcessor.h"

namespace delta
{

using juce::String;
using juce::var;

static String normaliseFormat(const String& f)
{
    if (f.equalsIgnoreCase("internal")) return "internal";
    if (f.equalsIgnoreCase("VST3")) return "VST3";
    if (f.equalsIgnoreCase("AU") || f.equalsIgnoreCase("AudioUnit")) return "AudioUnit";
    return f;
}

var PluginRef::toVar() const
{
    return protocol::makeObject({ { "format", format }, { "fileOrIdentifier", fileOrIdentifier },
                                  { "name", name }, { "manufacturer", manufacturer }, { "uid", uid } });
}

PluginRef PluginRef::fromVar(const var& v)
{
    if (!v.isObject())
        protocol::fail(protocol::err::invalidField, "'plugin' must be an object");
    PluginRef r;
    r.format = normaliseFormat(protocol::requireString(v, "format"));
    r.fileOrIdentifier = protocol::requireString(v, "fileOrIdentifier");
    r.name = protocol::optString(v, "name").value_or(String());
    r.manufacturer = protocol::optString(v, "manufacturer").value_or(String());
    r.uid = protocol::optString(v, "uid").value_or(String());
    if (r.fileOrIdentifier.isEmpty())
        protocol::fail(protocol::err::invalidField, "'plugin.fileOrIdentifier' must not be empty");
    return r;
}

PluginLoader::PluginLoader()
{
    juce::addDefaultFormatsToManager(formats);
}

std::unique_ptr<juce::AudioProcessor> PluginLoader::create(PluginRef& ref, double sampleRate, int blockSize,
                                                           String& error)
{
    ref.format = normaliseFormat(ref.format);

    if (ref.format == "internal")
    {
        if (ref.fileOrIdentifier != TestSineProcessor::identifier)
        {
            error = "unknown internal instrument '" + ref.fileOrIdentifier + "'";
            return nullptr;
        }
        ref.name = "Delta Test Sine";
        ref.manufacturer = "DELTA";
        ref.uid = TestSineProcessor::identifier;
        return std::make_unique<TestSineProcessor>();
    }

    juce::AudioPluginFormat* format = nullptr;
    for (int i = 0; i < formats.getNumFormats(); ++i)
        if (formats.getFormat(i)->getName().equalsIgnoreCase(ref.format))
            format = formats.getFormat(i);

    if (format == nullptr)
    {
        error = "plugin format '" + ref.format + "' is not available in this build";
        return nullptr;
    }

    juce::OwnedArray<juce::PluginDescription> found;
    format->findAllTypesForFile(found, ref.fileOrIdentifier);
    if (found.isEmpty())
    {
        error = "no plugin found at '" + ref.fileOrIdentifier + "' (" + ref.format + ")";
        return nullptr;
    }

    const juce::PluginDescription* chosen = nullptr;
    if (ref.name.isNotEmpty())
        for (auto* d : found)
            if (d->name == ref.name) { chosen = d; break; }
    if (chosen == nullptr)
        for (auto* d : found)
            if (d->isInstrument) { chosen = d; break; }
    if (chosen == nullptr)
        chosen = found.getFirst();

    String createError;
    auto instance = formats.createPluginInstance(*chosen, sampleRate, blockSize, createError);
    if (instance == nullptr)
    {
        error = createError.isNotEmpty() ? createError : String("plugin instantiation failed");
        return nullptr;
    }

    ref.name = chosen->name;
    ref.manufacturer = chosen->manufacturerName;
    ref.uid = chosen->createIdentifierString();
    return instance;
}

juce::Array<var> PluginLoader::scan(const juce::StringArray& paths)
{
    juce::Array<var> result;

    result.add(PluginRef { "internal", TestSineProcessor::identifier, "Delta Test Sine", "DELTA",
                           TestSineProcessor::identifier }.toVar());

    for (int i = 0; i < formats.getNumFormats(); ++i)
    {
        auto* format = formats.getFormat(i);
        if (!format->canScanForPlugins())
            continue;

        juce::StringArray identifiers;
        if (paths.isEmpty())
            identifiers = format->searchPathsForPlugins(format->getDefaultLocationsToSearch(), true, false);
        else
            for (auto& p : paths)
            {
                if (format->fileMightContainThisPluginType(p))
                    identifiers.add(p);
                else
                    identifiers.addArray(format->searchPathsForPlugins(juce::FileSearchPath(p), true, false));
            }
        identifiers.removeDuplicates(false);

        for (auto& id : identifiers)
        {
            juce::OwnedArray<juce::PluginDescription> found;
            format->findAllTypesForFile(found, id);
            for (auto* d : found)
                result.add(PluginRef { d->pluginFormatName, d->fileOrIdentifier, d->name, d->manufacturerName,
                                       d->createIdentifierString() }.toVar());
        }
    }
    return result;
}

} // namespace delta
