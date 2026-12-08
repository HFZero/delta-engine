#include "PluginLoader.h"
#include "Protocol.h"
#include "SamplerProcessor.h"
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

std::unique_ptr<juce::AudioProcessor> PluginLoader::create(PluginRef& ref, const juce::PluginDescription* desc,
                                                           double sampleRate, int blockSize, String& error)
{
    ref.format = normaliseFormat(ref.format);

    if (ref.format == "internal")
    {
        if (ref.fileOrIdentifier == SamplerProcessor::identifier)
        {
            ref.name = "Delta Sampler";
            ref.manufacturer = "DELTA";
            ref.uid = SamplerProcessor::identifier;
            return std::make_unique<SamplerProcessor>();
        }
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

    if (desc == nullptr)
    {
        error = "no plugin description for '" + ref.fileOrIdentifier + "'";
        return nullptr;
    }
    if (findFormat(formats, ref.format) == nullptr)
    {
        error = "plugin format '" + ref.format + "' is not available in this build";
        return nullptr;
    }

    String createError;
    auto instance = testHooks.createInstance ? testHooks.createInstance(*desc)
                                             : formats.createPluginInstance(*desc, sampleRate, blockSize, createError);
    if (instance == nullptr)
    {
        error = createError.isNotEmpty() ? createError : String("plugin instantiation failed");
        return nullptr;
    }

    ref.name = desc->name;
    ref.manufacturer = desc->manufacturerName;
    ref.uid = desc->createIdentifierString();
    return instance;
}

bool PluginLoader::describeInProcess(const String& format, const String& file,
                                     std::vector<juce::PluginDescription>& out, String& error)
{
    if (testHooks.describe)
        return testHooks.describe(format, file, out, error);
    auto* fmt = findFormat(formats, format);
    if (fmt == nullptr)
    {
        error = "plugin format '" + format + "' is not available in this build";
        return false;
    }
    juce::OwnedArray<juce::PluginDescription> found;
    fmt->findAllTypesForFile(found, file);
    for (auto* d : found)
        out.push_back(*d);
    if (out.empty())
    {
        error = "no plugin found at '" + file + "' (" + format + ")";
        return false;
    }
    return true;
}

static juce::AudioPluginFormat* findFormat(juce::AudioPluginFormatManager& formats, const String& name)
{
    for (int i = 0; i < formats.getNumFormats(); ++i)
        if (formats.getFormat(i)->getName().equalsIgnoreCase(name))
            return formats.getFormat(i);
    return nullptr;
}

var internalPluginVar()
{
    return PluginRef { "internal", TestSineProcessor::identifier, "Delta Test Sine", "DELTA",
                       TestSineProcessor::identifier }.toVar();
}

} // namespace delta
