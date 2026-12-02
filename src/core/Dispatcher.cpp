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
        juce::StringArray paths;
        if (pr::has(p, "paths"))
        {
            const var v = p["paths"];
            if (!v.isArray())
                pr::fail(pr::err::invalidField, "'paths' must be an array of strings");
            for (auto& item : *v.getArray())
            {
                if (!item.isString())
                    pr::fail(pr::err::invalidField, "'paths' must be an array of strings");
                paths.add(item.toString());
            }
        }
        return controller.scan(paths);
    }

    if (cmd == "instrument.list")
        return controller.list();

    if (cmd == "instrument.load")
    {
        const auto token = pr::requireToken(p);
        if (!pr::has(p, "plugin"))
            pr::fail(pr::err::missingField, "missing field 'plugin'");
        return controller.load(token, PluginRef::fromVar(p["plugin"]));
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
