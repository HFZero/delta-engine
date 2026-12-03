#include "TemplateService.h"
#include "ProcessMemory.h"
#include <algorithm>

namespace delta
{

using juce::String;
using juce::var;
namespace pr = protocol;

namespace
{
constexpr const char* templateFormat = "delta-engine-template";
constexpr size_t maxJobsKept = 64;

[[noreturn]] void bad(const String& msg) { pr::fail(pr::err::templateError, msg); }

bool samePlugin(const PluginRef& a, const PluginRef& b)
{
    return normaliseFormat(a.format) == normaliseFormat(b.format) && a.fileOrIdentifier == b.fileOrIdentifier;
}

} // namespace

TemplateService::TemplateService(Controller& c, StateStore& s, EventHub* h) : controller(c), store(s), hub(h) {}

TemplateService::~TemplateService() { cancelAll(); }

void TemplateService::cancelAll()
{
    cancelled = true;
    std::vector<std::thread> toJoin;
    {
        std::lock_guard<std::mutex> lock(mutex);
        toJoin.swap(workers);
    }
    for (auto& t : toJoin)
        if (t.joinable())
            t.join();
}

bool TemplateService::isValidName(const String& name)
{
    if (name.isEmpty() || name.length() > 64)
        return false;
    for (auto c : name)
        if (!(juce::CharacterFunctions::isLetterOrDigit(c) && c < 128) && c != '_' && c != '-')
            return false;
    return true;
}

// ---- save ----------------------------------------------------------------------------------------
var TemplateService::save(const String& name, const std::optional<juce::StringArray>& tokens, bool overwrite)
{
    if (!isValidName(name))
        pr::fail(pr::err::invalidField, "'name' must match ^[A-Za-z0-9_-]{1,64}$");

    juce::StringArray order;
    if (tokens)
        order = *tokens;
    else
    {
        const var listed = controller.list()["instruments"];
        for (auto& item : *listed.getArray())
            order.add(item["token"].toString());
    }

    juce::Array<var> instruments;
    for (auto& token : order)
    {
        const auto plugin = controller.loadedPlugin(token);
        if (!plugin)
            pr::fail(pr::err::notLoaded, "no instrument loaded for token '" + token + "'");
        auto* o = new juce::DynamicObject();
        o->setProperty("token", token);
        auto* p = new juce::DynamicObject();
        p->setProperty("format", plugin->format);
        p->setProperty("fileOrIdentifier", plugin->fileOrIdentifier);
        if (plugin->name.isNotEmpty())
            p->setProperty("name", plugin->name);
        o->setProperty("plugin", var(p));
        if (store.fileFor(token).existsAsFile())
            o->setProperty("state", token);
        InitFile init;
        bool hasInit = false;
        if (auto err = store.loadInit(token, init, hasInit); err.isNotEmpty())
            pr::fail(pr::err::templateError, err);
        if (hasInit)
            o->setProperty("init", pr::makeObject({ { "events", init.events }, { "delayMs", init.delayMs } }));
        instruments.add(var(o));
    }

    const auto file = fileFor(name);
    if (file.existsAsFile() && !overwrite)
        pr::fail(pr::err::templateExists, "template '" + name + "' already exists; pass overwrite:true (the old file is kept as a backup)");
    if (!directory().createDirectory())
        pr::fail(pr::err::templateError, "cannot create " + directory().getFullPathName());

    String backupPath;
    if (file.existsAsFile())
    {
        const auto backup = directory().getChildFile(name + ".template." + StateStore::nowIso(true) + ".json");
        if (!file.copyFileTo(backup))
            pr::fail(pr::err::templateError, "cannot write backup " + backup.getFullPathName());
        backupPath = backup.getFullPathName();
    }

    const auto savedAt = StateStore::nowIso(false);
    auto* doc = new juce::DynamicObject();
    doc->setProperty("format", templateFormat);
    doc->setProperty("version", 1);
    doc->setProperty("name", name);
    doc->setProperty("savedAt", savedAt);
    doc->setProperty("instruments", var(instruments));
    if (acoustics != nullptr)
    {
        const auto block = acoustics->exportConfig(tokens);
        if (!block.isVoid())
            doc->setProperty("acoustics", block);
    }
    if (master != nullptr)
        doc->setProperty("master", master->exportConfig());
    const auto text = juce::JSON::toString(var(doc), false);

    juce::TemporaryFile tmp(file);
    if (!tmp.getFile().replaceWithText(text) || !tmp.overwriteTargetFileWithTemporary())
        pr::fail(pr::err::templateError, "cannot write " + file.getFullPathName());

    return pr::makeObject({ { "name", name }, { "path", file.getFullPathName() }, { "instruments", instruments.size() },
                            { "previousBackup", backupPath.isEmpty() ? var() : var(backupPath) }, { "savedAt", savedAt } });
}

// ---- parse ---------------------------------------------------------------------------------------
std::vector<TemplateService::Item> TemplateService::parse(const String& name, var* acousticsBlock, var* masterBlock) const
{
    if (!isValidName(name))
        pr::fail(pr::err::invalidField, "'name' must match ^[A-Za-z0-9_-]{1,64}$");
    const auto file = fileFor(name);
    if (!file.existsAsFile())
        bad("template '" + name + "' not found (" + file.getFullPathName() + ")");
    var doc;
    if (juce::JSON::parse(file.loadFileAsString(), doc).failed() || !doc.isObject())
        bad("template '" + name + "' is not valid JSON");
    if (doc["format"].toString() != templateFormat)
        bad("template '" + name + "': format must be \"" + String(templateFormat) + "\"");
    if (!doc["version"].isInt() || static_cast<int>(doc["version"]) != 1)
        bad("template '" + name + "': unsupported version (this engine reads version 1)");
    if (!doc["instruments"].isArray())
        bad("template '" + name + "': 'instruments' must be an array");

    std::vector<Item> items;
    juce::StringArray seen;
    int i = 0;
    const var instrumentsVar = doc["instruments"];
    for (auto& v : *instrumentsVar.getArray())
    {
        const String where = "template '" + name + "': instruments[" + String(i++) + "]: ";
        if (!v.isObject() || !pr::isValidToken(v["token"].toString()))
            bad(where + "'token' must match ^[A-Za-z0-9_]{1,64}$");
        Item it;
        it.token = v["token"].toString();
        if (seen.contains(it.token))
            bad(where + "duplicate token '" + it.token + "'");
        seen.add(it.token);
        try { it.plugin = PluginRef::fromVar(v["plugin"]); }
        catch (const pr::ProtocolError& e) { bad(where + e.error.message); }
        if (v.hasProperty("state"))
        {
            if (!v["state"].isString() || !pr::isValidToken(v["state"].toString()))
                bad(where + "'state' must be a token");
            it.stateToken = v["state"].toString();
        }
        if (v.hasProperty("onTop"))
        {
            if (!v["onTop"].isBool())
                bad(where + "'onTop' must be a boolean");
            it.onTop = static_cast<bool>(v["onTop"]);
        }
        if (v.hasProperty("init"))
        {
            const var init = v["init"];
            if (!init.isObject())
                bad(where + "'init' must be an object {events, delayMs?}");
            try
            {
                it.initEvents = Controller::normaliseInitEvents(init["events"]);
                if (const auto d = pr::optInt(init, "delayMs", 0, 60000))
                    it.initDelayMs = static_cast<int>(*d);
            }
            catch (const pr::ProtocolError& e) { bad(where + "'init': " + e.error.message); }
        }
        items.push_back(std::move(it));
    }
    if (doc.hasProperty("acoustics"))
    {
        if (auto err = AcousticsService::validateConfig(doc["acoustics"]); err.isNotEmpty())
            bad("template '" + name + "': acoustics: " + err);
        if (acousticsBlock != nullptr)
            *acousticsBlock = doc["acoustics"];
    }
    if (doc.hasProperty("master"))
    {
        if (auto err = MasterService::validateConfig(doc["master"]); err.isNotEmpty())
            bad("template '" + name + "': master: " + err);
        if (masterBlock != nullptr)
            *masterBlock = doc["master"];
    }
    return items;
}

// ---- load ----------------------------------------------------------------------------------------
var TemplateService::load(const String& name)
{
    auto job = std::make_shared<Job>();
    job->items = parse(name, &job->acoustics, &job->master);
    job->name = name;
    job->startMs = juce::Time::getMillisecondCounterHiRes();
    job->rssBytes = processRssBytes();
    if (cancelled)
        pr::fail(pr::err::internal, "engine is shutting down");
    {
        std::lock_guard<std::mutex> lock(mutex);
        job->id = "tpl-" + String(nextJob++);
        jobs[job->id] = job;
        jobOrder.push_back(job->id);
        while (jobOrder.size() > maxJobsKept)
        {
            auto it = jobs.find(jobOrder.front());
            if (it != jobs.end() && !it->second->running)
                jobs.erase(it);
            jobOrder.erase(jobOrder.begin());
        }
        workers.emplace_back([this, job] { run(job); });
    }
    return pr::makeObject({ { "jobId", job->id }, { "name", name }, { "total", static_cast<int>(job->items.size()) } });
}

String TemplateService::startAtLaunch(const String& name, String* jobId)
{
    try
    {
        const auto r = load(name);
        if (jobId != nullptr)
            *jobId = r["jobId"].toString();
        return {};
    }
    catch (const pr::ProtocolError& e)
    {
        return e.error.message;
    }
}

TemplateService::ItemResult TemplateService::loadOne(const Item& item)
{
    ItemResult r;
    r.token = item.token;
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    auto finish = [&](const char* status, const String& reason) {
        r.status = status;
        r.reason = reason;
        r.loadMs = juce::Time::getMillisecondCounterHiRes() - t0;
        r.rssBytes = processRssBytes();
        return r;
    };

    if (const auto have = controller.loadedPlugin(item.token))
    {
        if (samePlugin(*have, item.plugin))
        {
            r.loadMs = 0;
            r.rssBytes = processRssBytes();
            r.status = "skipped";
            return r;
        }
        return finish("failed", "token is already loaded with a different plugin (" + have->fileOrIdentifier + ")");
    }

    try { controller.load(item.token, item.plugin, defaultScanTimeoutMs, false, false); }
    catch (const pr::ProtocolError& e) { return finish("failed", e.error.message); }
    catch (const std::exception& e) { return finish("failed", e.what()); }

    r.state = "none";
    String stateNote;
    if (item.stateToken.isNotEmpty() && store.fileFor(item.stateToken).existsAsFile())
    {
        try
        {
            StateFile sf;
            if (auto err = store.load(item.stateToken, sf); err.isNotEmpty())
                stateNote = "state not applied: " + err;
            else if (!samePlugin(sf.plugin, item.plugin))
                stateNote = "state not applied: state file '" + item.stateToken + "' belongs to a different plugin";
            else
            {
                controller.restoreState(item.token, false, item.stateToken, false);
                r.state = "applied";
            }
        }
        catch (const pr::ProtocolError& e) { stateNote = "state not applied: " + e.error.message; }
        catch (const std::exception& e) { stateNote = String("state not applied: ") + e.what(); }
    }
    if (item.onTop)
        controller.setOnTop(item.token, *item.onTop);

    // Init events go last, after the state: the template's own, else the ones stored for the token.
    r.init = "none";
    try
    {
        const auto summary = item.initEvents.isVoid()
            ? controller.applyInitEvents(item.token, "template")
            : controller.applyInitEvents(item.token, "template", item.initEvents, item.initDelayMs);
        if (static_cast<bool>(summary["exists"]))
            r.init = "applied";
        if (static_cast<int>(summary["failed"]) > 0)
            stateNote += String(stateNote.isEmpty() ? "" : "; ") + "init events not applied: "
                         + String(static_cast<int>(summary["failed"])) + " failed";
    }
    catch (const pr::ProtocolError& e) { stateNote += String(stateNote.isEmpty() ? "" : "; ") + "init events not applied: " + e.error.message; }

    // The instrument stays loaded when only its state failed; the entry is still reported as failed.
    return stateNote.isEmpty() ? finish("loaded", {}) : finish("failed", "loaded, but " + stateNote);
}

// Applies the template's acoustics block (hall, balance, placements; enables when it says so). Never fails the job.
void TemplateService::applyAcoustics(Job& job)
{
    if (job.acoustics.isVoid() || acoustics == nullptr)
        return;
    const auto problem = acoustics->applyConfig(job.acoustics);
    std::lock_guard<std::mutex> lock(mutex);
    job.acousticsResult = problem.isEmpty() ? String("applied") : "failed: " + problem;
}

// Applies the template's master block (gain, limiter). Never fails the job.
void TemplateService::applyMaster(Job& job)
{
    if (job.master.isVoid() || master == nullptr)
        return;
    const auto problem = master->applyConfig(job.master);
    std::lock_guard<std::mutex> lock(mutex);
    job.masterResult = problem.isEmpty() ? String("applied") : "failed: " + problem;
}

void TemplateService::run(std::shared_ptr<Job> job)
{
    std::lock_guard<std::mutex> runLock(runMutex);
    const int total = static_cast<int>(job->items.size());
    {
        std::lock_guard<std::mutex> lock(mutex);
        job->current = total > 0 ? job->items[0].token : String();
        publishLocked(*job);
    }
    for (int i = 0; i < total; ++i)
    {
        ItemResult r;
        if (cancelled)
            r = { job->items[static_cast<size_t>(i)].token, "failed", "cancelled (engine shutting down)", {}, {}, 0.0, 0 };
        else
            r = loadOne(job->items[static_cast<size_t>(i)]);
        if (i + 1 == total && !cancelled)
            { applyAcoustics(*job); applyMaster(*job); } // before the job is reported done

        std::lock_guard<std::mutex> lock(mutex);
        job->results.push_back(r);
        job->done = i + 1;
        job->rssBytes = r.rssBytes;
        job->current = i + 1 < total ? job->items[static_cast<size_t>(i) + 1].token : String();
        if (i + 1 == total)
        {
            job->running = false;
            job->endMs = juce::Time::getMillisecondCounterHiRes();
        }
        publishLocked(*job);
    }
    if (total == 0)
    {
        if (!cancelled)
        {
            applyAcoustics(*job);
            applyMaster(*job);
        }
        std::lock_guard<std::mutex> lock(mutex);
        job->running = false;
        job->endMs = juce::Time::getMillisecondCounterHiRes();
        publishLocked(*job);
    }
}

// ---- status / events -------------------------------------------------------------------------------
var TemplateService::snapshotLocked(const Job& j, bool full) const
{
    juce::Array<var> failed, per;
    for (auto& r : j.results)
    {
        if (r.status == "failed")
            failed.add(pr::makeObject({ { "token", r.token }, { "reason", r.reason } }));
        if (full)
        {
            auto o = pr::makeObject({ { "token", r.token }, { "status", r.status }, { "loadMs", r.loadMs },
                                      { "rssBytes", static_cast<juce::int64>(r.rssBytes) } });
            if (r.reason.isNotEmpty())
                o.getDynamicObject()->setProperty("reason", r.reason);
            if (r.state.isNotEmpty())
                o.getDynamicObject()->setProperty("state", r.state);
            if (r.init.isNotEmpty())
                o.getDynamicObject()->setProperty("init", r.init);
            per.add(o);
        }
    }
    const double now = j.running ? juce::Time::getMillisecondCounterHiRes() : j.endMs;
    auto body = pr::makeObject({ { "jobId", j.id }, { "state", j.running ? "running" : "done" }, { "done", j.done },
                                 { "total", static_cast<int>(j.items.size()) },
                                 { "current", j.current.isEmpty() ? var() : var(j.current) },
                                 { "failed", var(failed) } });
    auto* o = body.getDynamicObject();
    if (full)
    {
        o->setProperty("name", j.name);
        o->setProperty("elapsedMs", now - j.startMs);
        o->setProperty("rssBytes", static_cast<juce::int64>(j.rssBytes));
        o->setProperty("instruments", var(per));
        if (j.acousticsResult.isNotEmpty())
            o->setProperty("acoustics", j.acousticsResult);
        if (j.masterResult.isNotEmpty())
            o->setProperty("master", j.masterResult);
    }
    return body;
}

void TemplateService::publishLocked(const Job& j)
{
    if (hub == nullptr)
        return;
    auto ev = snapshotLocked(j, false);
    auto* o = ev.getDynamicObject();
    o->setProperty("event", "template"); // keep "event" first-ish: order is irrelevant in JSON
    hub->publish(topic::templates, pr::toLine(ev).toStdString());
}

var TemplateService::status(const String& jobId) const
{
    std::lock_guard<std::mutex> lock(mutex);
    auto it = jobs.find(jobId);
    if (it == jobs.end())
        pr::fail(pr::err::invalidField, "unknown jobId '" + jobId + "'");
    return snapshotLocked(*it->second, true);
}

var TemplateService::list() const
{
    juce::Array<var> out;
    auto files = directory().findChildFiles(juce::File::findFiles, false, "*.template.json");
    std::sort(files.begin(), files.end(), [](const juce::File& a, const juce::File& b) { return a.getFileName() < b.getFileName(); });
    for (auto& f : files)
    {
        const auto name = f.getFileName().dropLastCharacters(String(".template.json").length());
        var doc = juce::JSON::parse(f.loadFileAsString());
        const bool ok = doc.isObject() && doc["format"].toString() == templateFormat && doc["instruments"].isArray();
        auto o = pr::makeObject({ { "name", name }, { "path", f.getFullPathName() }, { "valid", ok },
                                  { "instruments", ok ? doc["instruments"].size() : 0 },
                                  { "savedAt", ok ? doc["savedAt"] : var() } });
        out.add(o);
    }
    return pr::makeObject({ { "templates", var(out) } });
}

} // namespace delta
