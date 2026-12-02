#include "Dispatcher.h"
#include <limits>

namespace delta
{

using juce::String;
using juce::var;
namespace pr = protocol;

var Dispatcher::dispatch(const pr::Request& req, bool& shutdown, const std::shared_ptr<EventSink>& connection,
                         std::function<void()>& afterReply)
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

    if (cmd == "engine.subscribe" || cmd == "engine.unsubscribe")
    {
        if (hub == nullptr || connection == nullptr)
            pr::fail(pr::err::invalidRequest, cmd + " needs a socket connection");
        const var v = p["topics"];
        if (!pr::has(p, "topics"))
            pr::fail(pr::err::missingField, "missing field 'topics'");
        if (!v.isArray())
            pr::fail(pr::err::invalidField, "'topics' must be an array of topic names");
        unsigned mask = 0;
        for (auto& item : *v.getArray())
        {
            if (item == var("played")) mask |= topic::played;
            else if (item == var("instruments")) mask |= topic::instruments;
            else if (item == var("template")) mask |= topic::templates;
            else if (item == var("windows")) mask |= topic::windows;
            else if (item == var("params")) mask |= topic::params;
            else pr::fail(pr::err::invalidField, "unknown topic (known: \"played\", \"instruments\", \"template\", \"windows\", \"params\")");
        }
        unsigned result = 0;
        if (cmd == "engine.subscribe")
        {
            const bool newInstruments = (mask & topic::instruments) != 0;
            result = hub->subscribe(connection, mask);
            if (newInstruments)
                afterReply = [h = hub, connection] { h->sendInstrumentsTo(connection); };
        }
        else
            result = hub->unsubscribe(connection, mask);
        return pr::makeObject({ { "topics", EventHub::topicNames(result) } });
    }

    auto parseOverrides = [&]() {
        std::vector<TimeoutOverride> out;
        if (!pr::has(p, "timeoutOverrides"))
            return out;
        const var v = p["timeoutOverrides"];
        const char* bad = "'timeoutOverrides' must be an array of {format?, pathContains?, timeoutMs} objects";
        if (!v.isArray())
            pr::fail(pr::err::invalidField, bad);
        for (auto& item : *v.getArray())
        {
            if (!item.isObject() || !item.hasProperty("timeoutMs"))
                pr::fail(pr::err::invalidField, bad);
            TimeoutOverride o;
            if (item.hasProperty("format"))
                o.format = normaliseFormat(item["format"].toString());
            if (item.hasProperty("pathContains"))
                o.pathContains = item["pathContains"].toString();
            const auto t = pr::optInt(item, "timeoutMs", 100, 3600000);
            if (!t)
                pr::fail(pr::err::invalidField, bad);
            o.timeoutMs = static_cast<int>(*t);
            out.push_back(o);
        }
        return out;
    };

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
        options.timeoutOverrides = parseOverrides();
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
            resolveScanTimeout(static_cast<int>(pr::optInt(p, "timeoutMs", 100, 3600000).value_or(defaultScanTimeoutMs)),
                               parseOverrides(), ref.format, ref.fileOrIdentifier),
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
            static_cast<int>(pr::optInt(p, "scanTimeoutMs", 100, 3600000).value_or(defaultScanTimeoutMs)),
            pr::optBool(p, "allowInProcessDescribe").value_or(false));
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

    if (cmd == "instrument.params.list")
        return controller.paramsList(pr::requireToken(p), pr::optBool(p, "refresh").value_or(false));

    if (cmd == "instrument.params.get")
        return controller.paramsGet(pr::requireToken(p), p["ids"]);

    if (cmd == "instrument.params.set")
        return controller.paramsSet(pr::requireToken(p), p["values"]);

    if (cmd == "instrument.params.fromText")
        return controller.paramsFromText(pr::requireToken(p), p["items"]);

    if (cmd == "instrument.state.save")
        return controller.saveState(pr::requireToken(p));

    if (cmd == "instrument.state.restore")
        return controller.restoreState(pr::requireToken(p), pr::optBool(p, "allowInProcessDescribe").value_or(false));

    if (cmd.startsWith("template."))
    {
        if (templates == nullptr)
            pr::fail(pr::err::invalidRequest, cmd + " is not available on this engine instance");
        if (cmd == "template.list")
            return templates->list();
        if (cmd == "template.status")
            return templates->status(pr::requireString(p, "jobId"));
        if (cmd == "template.load")
            return templates->load(pr::requireString(p, "name"));
        if (cmd == "template.save")
        {
            const auto name = pr::requireString(p, "name");
            std::optional<juce::StringArray> tokens;
            if (pr::has(p, "tokens"))
            {
                const var tv = p["tokens"];
                if (!tv.isArray())
                    pr::fail(pr::err::invalidField, "'tokens' must be an array of tokens");
                juce::StringArray t;
                for (auto& item : *tv.getArray())
                {
                    if (!item.isString() || !pr::isValidToken(item.toString()))
                        pr::fail(pr::err::invalidToken, "'tokens' entries must match ^[A-Za-z0-9_]{1,64}$");
                    t.add(item.toString());
                }
                tokens = t;
            }
            return templates->save(name, tokens, pr::optBool(p, "overwrite").value_or(false));
        }
    }

    if (cmd == "capture.start")
    {
        const auto path = pr::requireString(p, "path");
        if (path.isEmpty())
            pr::fail(pr::err::invalidField, "'path' must not be empty");
        std::optional<juce::StringArray> tokens;
        if (pr::has(p, "tokens"))
        {
            const var tv = p["tokens"];
            if (!tv.isArray())
                pr::fail(pr::err::invalidField, "'tokens' must be an array of tokens");
            juce::StringArray t;
            for (auto& item : *tv.getArray())
            {
                if (!item.isString() || !pr::isValidToken(item.toString()))
                    pr::fail(pr::err::invalidToken, "'tokens' entries must match ^[A-Za-z0-9_]{1,64}$");
                t.add(item.toString());
            }
            tokens = t;
        }
        return controller.captureStart(path, pr::optBool(p, "master"), tokens,
                                       pr::optInt(p, "at", 0, std::numeric_limits<juce::int64>::max()));
    }

    if (cmd == "capture.stop")
        return controller.captureStop();

    if (cmd == "capture.status")
        return controller.captureStatus();

    if (cmd == "events.schedule")
    {
        const auto token = pr::requireToken(p);
        return controller.scheduleEvents(token, p.hasProperty("events") ? p["events"] : var());
    }

    pr::fail(pr::err::unknownCommand, "unknown command '" + cmd + "'");
}

HandlerResult Dispatcher::handleLine(const String& line, const std::shared_ptr<EventSink>& connection)
{
    pr::Request req;
    if (auto err = pr::parseRequest(line, req))
        return { pr::toLine(pr::errorReply(req.id, *err)), false, {} };

    bool shutdown = false;
    try
    {
        std::function<void()> afterReply;
        const var body = dispatch(req, shutdown, connection, afterReply);
        return { pr::toLine(pr::okReply(req.id, body)), shutdown, std::move(afterReply) };
    }
    catch (const pr::ProtocolError& e)
    {
        return { pr::toLine(pr::errorReply(req.id, e.error)), false, {} };
    }
    catch (const std::exception& e)
    {
        return { pr::toLine(pr::errorReply(req.id, { pr::err::internal, e.what() })), false, {} };
    }
}

} // namespace delta
