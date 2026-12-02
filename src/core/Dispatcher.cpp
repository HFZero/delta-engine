#include "Dispatcher.h"

namespace delta
{

using juce::String;
using juce::var;
namespace pr = protocol;

var Dispatcher::dispatch(const pr::Request& req, bool& shutdown)
{
    const auto& p = req.params;
    const auto& cmd = req.cmd;

    if (cmd == "engine.status")
        return controller.status();

    if (cmd == "engine.shutdown")
    {
        shutdown = true;
        return pr::makeObject({ { "shuttingDown", true } });
    }

    if (cmd == "plugins.scan")
    {
        auto stringArray = [&](const char* field, juce::StringArray& out) {
            const var v = p[field];
            if (!v.isArray())
                pr::fail(pr::err::invalidField, String("'") + field + "' must be an array of strings");
            for (auto& item : *v.getArray())
            {
                if (!item.isString())
                    pr::fail(pr::err::invalidField, String("'") + field + "' must be an array of strings");
                out.add(item.toString());
            }
        };

        juce::StringArray formats, paths;
        if (pr::has(p, "formats"))
        {
            stringArray("formats", formats);
            for (auto& f : formats)
            {
                f = normaliseFormat(f);
                if (f != "VST3" && f != "AudioUnit" && f != "internal")
                    pr::fail(pr::err::invalidField, "'formats' entries must be VST3, AudioUnit (or AU)");
            }
        }
        else
            formats.add("VST3"); // AudioUnit is scanned only when asked for explicitly

        const bool pathsGiven = pr::has(p, "paths");
        if (pathsGiven)
            stringArray("paths", paths);

        ScanOptions options;
        options.formats = formats;
        options.paths = paths;
        options.pathsGiven = pathsGiven;
        options.timeoutMs = static_cast<int>(pr::optInt(p, "timeoutMs", 100, 3600000).value_or(defaultScanTimeoutMs));
        options.rescanBlocked = pr::optBool(p, "rescanBlocked").value_or(false);
        options.pauseMs = static_cast<int>(pr::optInt(p, "pauseMs", 0, 60000).value_or(defaultScanPauseMs));
        if (pr::has(p, "scanPriority"))
        {
            const auto sp = p["scanPriority"].toString();
            if (sp != "background" && sp != "normal")
                pr::fail(pr::err::invalidField, "scanPriority must be \"background\" or \"normal\"");
            options.backgroundPriority = sp == "background";
        }
        const bool wait = pr::optBool(p, "wait").value_or(false);
        const int waitTimeoutMs = static_cast<int>(pr::optInt(p, "waitTimeoutMs", 100, 86400000).value_or(300000));
        return controller.scan(options, wait, waitTimeoutMs);
    }

    if (cmd == "plugins.scan.status")
        return controller.scanStatus(pr::requireString(p, "scanId"));

    if (cmd == "plugins.describe")
    {
        PluginRef ref;
        ref.format = normaliseFormat(pr::requireString(p, "format"));
        ref.fileOrIdentifier = pr::requireString(p, "fileOrIdentifier");
        if (ref.fileOrIdentifier.isEmpty())
            pr::fail(pr::err::invalidField, "'fileOrIdentifier' must not be empty");
        return controller.describe(ref,
            static_cast<int>(pr::optInt(p, "timeoutMs", 100, 3600000).value_or(defaultScanTimeoutMs)),
            pr::optBool(p, "rescanBlocked").value_or(false));
    }

    if (cmd == "instrument.list")
        return controller.list();

    if (cmd == "instrument.load")
    {
        const auto token = pr::requireToken(p);
        if (!pr::has(p, "plugin"))
            pr::fail(pr::err::missingField, "missing field 'plugin'");
        return controller.load(token, PluginRef::fromVar(p["plugin"]),
            static_cast<int>(pr::optInt(p, "scanTimeoutMs", 100, 3600000).value_or(defaultScanTimeoutMs)));
    }

    if (cmd == "instrument.unload")
        return controller.unload(pr::requireToken(p));

    if (cmd == "instrument.show")
    {
        const auto token = pr::requireToken(p);
        const auto onTop = pr::optBool(p, "onTop");
        const auto x = pr::optInt(p, "x", -100000, 100000);
        const auto y = pr::optInt(p, "y", -100000, 100000);
        if (x.has_value() != y.has_value())
            pr::fail(pr::err::invalidField, "'x' and 'y' must be given together");
        std::optional<std::pair<int, int>> pos;
        if (x.has_value())
            pos = std::make_pair(static_cast<int>(*x), static_cast<int>(*y));
        return controller.show(token, onTop, pos);
    }

    if (cmd == "instrument.hide")
        return controller.hide(pr::requireToken(p));

    if (cmd == "instrument.state.save")
        return controller.saveState(pr::requireToken(p));

    if (cmd == "instrument.state.restore")
        return controller.restoreState(pr::requireToken(p));

    if (cmd == "events.schedule")
    {
        const auto token = pr::requireToken(p);
        return controller.scheduleEvents(token, p.hasProperty("events") ? p["events"] : var());
    }

    pr::fail(pr::err::unknownCommand, "unknown command '" + cmd + "'");
}

HandlerResult Dispatcher::handleLine(const String& line)
{
    pr::Request req;
    if (auto err = pr::parseRequest(line, req))
        return { pr::toLine(pr::errorReply(req.id, *err)), false };

    bool shutdown = false;
    try
    {
        const var body = dispatch(req, shutdown);
        return { pr::toLine(pr::okReply(req.id, body)), shutdown };
    }
    catch (const pr::ProtocolError& e)
    {
        return { pr::toLine(pr::errorReply(req.id, e.error)), false };
    }
    catch (const std::exception& e)
    {
        return { pr::toLine(pr::errorReply(req.id, { pr::err::internal, e.what() })), false };
    }
}

} // namespace delta
