#include "Dispatcher.h"
#include "SamplerCommands.h"
#include <limits>
#include <cmath>

namespace delta
{

using juce::String;
using juce::var;
namespace pr = protocol;

/** After a successful change: counts it and tells the "acoustics" subscribers (full status snapshot + master summary).
    One mutex keeps version, snapshot and delivery in order across connections. The reply body (when it is a status body
    carrying `version`) is stamped with the new version. */
var Dispatcher::announce(const char* change, var result)
{
    if (acoustics == nullptr)
        return result;
    std::lock_guard<std::mutex> lock(eventMutex);
    const auto version = static_cast<juce::int64>(acoustics->bumpVersion());
    if (hub != nullptr)
    {
        auto ev = pr::makeObject({ { "event", "acoustics" }, { "version", version }, { "change", change },
                                   { "status", acoustics->status() } });
        if (master != nullptr)
            ev.getDynamicObject()->setProperty("master", master->summary());
        hub->publish(topic::acoustics, pr::toLine(ev).toStdString());
    }
    if (auto* d = result.getDynamicObject(); d != nullptr && d->hasProperty("version") && d->hasProperty("hall"))
        d->setProperty("version", version);
    return result;
}

var Dispatcher::dispatch(const pr::Request& req, bool& shutdown, const std::shared_ptr<EventSink>& connection,
                         std::function<void()>& afterReply)
{
    const auto& p = req.params;
    const auto& cmd = req.cmd;

    if (cmd == "engine.status")
    {
        auto body = controller.status();
        if (acoustics != nullptr)
            body.getDynamicObject()->setProperty("acoustics", acoustics->summary());
        if (master != nullptr)
            body.getDynamicObject()->setProperty("master", master->summary());
        if (appMode != nullptr)
            body.getDynamicObject()->setProperty("appMode", appMode->mode());
        return body;
    }

    if (cmd == "engine.app.mode.set")
    {
        if (appMode == nullptr)
            pr::fail(pr::err::invalidRequest, cmd + " is not available on this engine instance");
        return appMode->set(p);
    }

    if (cmd.startsWith("master."))
    {
        if (master == nullptr)
            pr::fail(pr::err::invalidRequest, cmd + " is not available on this engine instance");
        if (cmd == "master.gain.set")
            return announce("master.gain.set", master->gainSet(p));
        if (cmd == "master.limiter.set")
            return announce("master.limiter.set", master->limiterSet(p));
        if (cmd == "master.meter")
            return master->meter(pr::optBool(p, "reset").value_or(false));
        pr::fail(pr::err::unknownCommand, "unknown command '" + cmd + "'");
    }

    if (cmd.startsWith("acoustics."))
    {
        if (acoustics == nullptr)
            pr::fail(pr::err::invalidRequest, cmd + " is not available on this engine instance");
        auto optStr = [&](const char* key) -> std::optional<String> {
            if (!pr::has(p, key))
                return std::nullopt;
            if (!p[key].isString())
                pr::fail(pr::err::invalidField, String("'") + key + "' must be a string");
            return p[key].toString();
        };
        auto db = [&](const char* key) {
            if (!pr::has(p, key))
                pr::fail(pr::err::missingField, String("missing field '") + key + "'");
            const auto v = pr::optNumber(p, key);
            if (!v || !std::isfinite(*v) || *v < -200.0 || *v > 60.0)
                pr::fail(pr::err::invalidField, String("'") + key + "' must be a number of dB (-200..60)");
            return static_cast<float>(*v);
        };
        if (cmd == "acoustics.status")
            return acoustics->status();
        if (cmd == "acoustics.enable")
            return announce("enable", acoustics->enable(optStr("hall"), optStr("mix"), optStr("mode")));
        if (cmd == "acoustics.disable")
            return announce("disable", acoustics->disable());
        if (cmd == "acoustics.hall.set")
            return announce("hall.set", acoustics->hallSet(pr::requireString(p, "hall"), optStr("mix"), optStr("mode"), optStr("micsFile")));
        if (cmd == "acoustics.mic.list")
            return acoustics->micList();
        if (cmd == "acoustics.mic.set")
        {
            const auto name = pr::requireString(p, "name");
            auto num = [&](const char* key, double lo, double hi, bool required) -> std::optional<float> {
                if (!pr::has(p, key))
                {
                    if (required)
                        pr::fail(pr::err::missingField, String("missing field '") + key + "'");
                    return std::nullopt;
                }
                const auto v = pr::optNumber(p, key);
                if (!v || !std::isfinite(*v) || *v < lo || *v > hi)
                    pr::fail(pr::err::invalidField, String("'") + key + "' must be a number in " + String(lo) + ".." + String(hi));
                return static_cast<float>(*v);
            };
            const auto x = num("x", -10000, 10000, true), y = num("y", -10000, 10000, true), z = num("z", -10000, 10000, true);
            const auto az = num("az", -100000, 100000, false), el = num("el", -90, 90, false);
            return announce("mic.set", acoustics->micSet(name, *x, *y, *z, az, el));
        }
        if (cmd == "acoustics.mic.reset")
            return announce("mic.reset", acoustics->micReset());
        if (cmd == "acoustics.positions.list")
            return acoustics->positionsList();
        if (cmd == "acoustics.scene.save")
            return acoustics->sceneSave(pr::requireString(p, "name"));
        if (cmd == "acoustics.scene.load")
            return announce("scene.load", acoustics->sceneLoad(pr::requireString(p, "name")));
        if (cmd == "acoustics.scene.list")
            return acoustics->sceneList();
        if (cmd == "acoustics.source.set")
        {
            const auto token = pr::requireToken(p);
            String why;
            const auto parsed = AcousticsPlacement::fromVar(p, why);
            if (!parsed)
                pr::fail(pr::err::invalidField, why);
            return announce("source.set", acoustics->sourceSet(token, *parsed));
        }
        if (cmd == "acoustics.source.remove")
            return announce("source.remove", acoustics->sourceRemove(pr::requireToken(p)));
        if (cmd == "acoustics.balance.set")
        {
            const float d = db("direct_db"), e = db("early_db"), l = db("late_db");
            std::optional<float> wet;
            if (pr::has(p, "wet_db"))
                wet = db("wet_db");
            return announce("balance.set", acoustics->balanceSet(d, e, l, wet));
        }
        pr::fail(pr::err::unknownCommand, "unknown command '" + cmd + "'");
    }

    if (cmd.startsWith("performer."))
    {
        if (performers == nullptr)
            pr::fail(pr::err::invalidRequest, cmd + " is not available on this engine instance");
        if (cmd == "performer.define")
            return performers->define(p);
        if (cmd == "performer.load")
            return performers->load(pr::requireString(p, "name"), pr::optString(p, "path"));
        if (cmd == "performer.remove")
            return performers->remove(pr::requireString(p, "name"));
        if (cmd == "performer.list")
            return performers->list();
        if (cmd == "performer.describe")
            return performers->describe(pr::requireString(p, "name"));
        if (cmd == "performer.init")
            return performers->init(pr::requireString(p, "name"));
        if (cmd == "performer.events.schedule")
            return performers->scheduleEvents(pr::requireString(p, "name"), p.hasProperty("events") ? p["events"] : var());
        pr::fail(pr::err::unknownCommand, "unknown command '" + cmd + "'");
    }

    if (cmd == "instrument.trim.set")
        return controller.trimSet(pr::requireString(p, "token"), p);

    if (cmd == "instrument.output.set")
        return controller.outputSet(pr::requireString(p, "token"), p);

    if (cmd == "instrument.cc.drop.set")
        return controller.ccDropSet(pr::requireString(p, "token"), p.hasProperty("controllers") ? p["controllers"] : var());

    if (cmd.startsWith("sampler."))
        return handleSamplerCommand(controller, cmd, p);

    if (cmd == "engine.sleep.set")
        return controller.sleepSet(p);

    if (cmd == "engine.settings.get")
        return controller.settingsGet();

    if (cmd == "engine.settings.set")
        return controller.settingsSet(p);

    if (cmd == "engine.audio.restart")
        return controller.audioRestart();

    if (cmd == "engine.cost")
        return controller.cost();

    if (cmd == "engine.render.threads.set")
        return controller.renderThreadsSet(p);

    if (cmd == "engine.latency")
        return controller.latency(pr::optBool(p, "reset").value_or(false));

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
            else if (item == var("meter")) mask |= topic::meter;
            else if (item == var("acoustics")) mask |= topic::acoustics;
            else pr::fail(pr::err::invalidField, "unknown topic (known: \"played\", \"instruments\", \"template\", \"windows\", \"params\", \"meter\", \"acoustics\")");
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

    if (cmd == "instrument.init.set")
    {
        const auto token = pr::requireToken(p);
        return controller.initSet(token, p.hasProperty("events") ? p["events"] : var(),
                                  static_cast<int>(pr::optInt(p, "delayMs", 0, 60000).value_or(0)));
    }
    if (cmd == "instrument.init.get")
        return controller.initGet(pr::requireToken(p));
    if (cmd == "instrument.init.clear")
        return controller.initClear(pr::requireToken(p));
    if (cmd == "instrument.init.apply")
    {
        const auto delay = pr::optInt(p, "delayMs", 0, 60000);
        return controller.initApply(pr::requireToken(p),
                                    delay ? std::optional<int>(static_cast<int>(*delay)) : std::nullopt);
    }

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
                                       pr::optInt(p, "at", 0, std::numeric_limits<juce::int64>::max()),
                                       pr::optBool(p, "background").value_or(false), pr::has(p, "sums") ? p["sums"] : var(),
                                       pr::optInt(p, "outputPairs", 1, 8));
    }

    if (cmd == "capture.stop")
        return controller.captureStop(pr::optBool(p, "background").value_or(false));

    if (cmd == "capture.status")
        return controller.captureStatus(pr::optBool(p, "background").value_or(false));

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
