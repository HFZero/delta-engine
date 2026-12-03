#include "AppMode.h"
#include "Protocol.h"

namespace delta
{

namespace pr = protocol;

void AppModeService::applyPlatform(bool regular)
{
#if JUCE_MAC
    juce::Process::setDockIconVisible(regular);
#else
    juce::ignoreUnused(regular);
#endif
}

AppModeService::AppModeService(MainThreadRunner r, Applier a)
    : runner(std::move(r)), applier(a ? std::move(a) : Applier(&AppModeService::applyPlatform))
{
}

juce::String AppModeService::mode() const
{
    std::lock_guard<std::mutex> lock(mutex);
    return regularMode ? "regular" : "accessory";
}

juce::var AppModeService::body() const
{
    return pr::makeObject({ { "appMode", mode() }, { "native", nativeSupported } });
}

bool AppModeService::setFromString(const juce::String& m)
{
    const auto s = m.trim().toLowerCase();
    if (s != "regular" && s != "accessory")
        return false;
    const bool regular = s == "regular";
    runner([this, regular] {
        applier(regular);
        std::lock_guard<std::mutex> lock(mutex);
        regularMode = regular;
    });
    return true;
}

juce::var AppModeService::set(const juce::var& params)
{
    const auto m = pr::requireString(params, "mode");
    if ((m != "regular" && m != "accessory") || !setFromString(m))
        pr::fail(pr::err::invalidField, "\"mode\" must be \"regular\" or \"accessory\"");
    return body();
}

} // namespace delta
