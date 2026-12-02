#include "PluginLoader.h"
#include "Protocol.h"
#include "TestSineProcessor.h"

namespace delta
{

using juce::String;
using juce::var;

String normaliseFormat(const String& f)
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

static juce::AudioPluginFormat* findFormat(juce::AudioPluginFormatManager& formats, const String& name);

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

    auto* format = findFormat(formats, ref.format);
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

static juce::AudioPluginFormat* findFormat(juce::AudioPluginFormatManager& formats, const String& name)
{
    for (int i = 0; i < formats.getNumFormats(); ++i)
        if (formats.getFormat(i)->getName().equalsIgnoreCase(name))
            return formats.getFormat(i);
    return nullptr;
}

static var describeVar(const juce::PluginDescription& d)
{
    return PluginRef { d.pluginFormatName, d.fileOrIdentifier, d.name, d.manufacturerName,
                       d.createIdentifierString() }.toVar();
}

static var internalVar()
{
    return PluginRef { "internal", TestSineProcessor::identifier, "Delta Test Sine", "DELTA",
                       TestSineProcessor::identifier }.toVar();
}

juce::Array<var> PluginLoader::describe(const PluginRef& refIn, String& error)
{
    juce::Array<var> result;
    const auto fmt = normaliseFormat(refIn.format);

    if (fmt == "internal")
    {
        if (refIn.fileOrIdentifier == TestSineProcessor::identifier)
            result.add(internalVar());
        else
            error = "unknown internal instrument '" + refIn.fileOrIdentifier + "'";
        return result;
    }

    auto* format = findFormat(formats, fmt);
    if (format == nullptr)
    {
        error = "plugin format '" + fmt + "' is not available in this build";
        return result;
    }

    juce::OwnedArray<juce::PluginDescription> found;
    format->findAllTypesForFile(found, refIn.fileOrIdentifier);
    for (auto* d : found)
        result.add(describeVar(*d));
    if (result.isEmpty())
        error = "no plugin found at '" + refIn.fileOrIdentifier + "' (" + fmt + ")";
    return result;
}

juce::Array<var> PluginLoader::scan(const juce::StringArray& formatNames, const juce::StringArray& paths,
                                    bool pathsGiven)
{
    juce::Array<var> result;
    result.add(internalVar());

    for (auto& rawName : formatNames)
    {
        const auto name = normaliseFormat(rawName);
        auto* format = findFormat(formats, name);
        if (format == nullptr || !format->canScanForPlugins())
            continue;

        juce::StringArray identifiers;
        if (!pathsGiven)
            identifiers = format->searchPathsForPlugins(format->getDefaultLocationsToSearch(), true, false);
        else
            for (auto& p : paths)
            {
                if (format->fileMightContainThisPluginType(p))
                {
                    identifiers.add(p);
                    continue;
                }
                const juce::File dir(p);
                if (!dir.isDirectory())
                    continue;
                if (name == "AudioUnit")
                {
                    // AudioUnit's own folder search ignores the folder and enumerates every system AU;
                    // look for bundles in the given folder ourselves.
                    juce::Array<juce::File> bundles;
                    dir.findChildFiles(bundles, juce::File::findFilesAndDirectories, true, "*.component");
                    for (auto& b : bundles)
                        identifiers.add(b.getFullPathName());
                }
                else
                    identifiers.addArray(format->searchPathsForPlugins(juce::FileSearchPath(p), true, false));
            }
        identifiers.removeDuplicates(false);

        for (auto& id : identifiers)
        {
            juce::OwnedArray<juce::PluginDescription> found;
            format->findAllTypesForFile(found, id);
            for (auto* d : found)
                result.add(describeVar(*d));
        }
    }
    return result;
}

} // namespace delta
