#include "StateStore.h"
#include "Protocol.h"
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>

#if !defined(_WIN32)
 #include <fcntl.h>
 #include <unistd.h>
#endif

namespace delta
{

using juce::String;

String StateStore::sha256Hex(const juce::MemoryBlock& data)
{
    return juce::SHA256(data).toHexString();
}

String StateStore::nowIso(bool forFileName)
{
    const auto ms = juce::Time::currentTimeMillis();
    const std::time_t secs = static_cast<std::time_t>(ms / 1000);
    std::tm tm {};
#if defined(_WIN32)
    gmtime_s(&tm, &secs);
#else
    gmtime_r(&secs, &tm);
#endif
    char buf[64];
    if (forFileName)
        std::snprintf(buf, sizeof(buf), "%04d%02d%02dT%02d%02d%02d%03dZ", tm.tm_year + 1900, tm.tm_mon + 1,
                      tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms % 1000));
    else
        std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tm.tm_year + 1900, tm.tm_mon + 1,
                      tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms % 1000));
    return buf;
}

// Write bytes to `path` and flush them to disk.
static bool writeFileDurably(const std::filesystem::path& path, const std::string& bytes)
{
#if !defined(_WIN32)
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return false;
    size_t off = 0;
    while (off < bytes.size())
    {
        const auto n = ::write(fd, bytes.data() + off, bytes.size() - off);
        if (n <= 0) { ::close(fd); return false; }
        off += static_cast<size_t>(n);
    }
    const bool synced = ::fsync(fd) == 0;
    ::close(fd);
    return synced;
#else
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return f.good();
#endif
}

String StateStore::save(const String& token, const PluginRef& plugin, const juce::MemoryBlock& state,
                        const WindowState& window, SaveResult& result) const
{
    if (!protocol::isValidToken(token))
        return "invalid token";
    if (auto r = dir.createDirectory(); r.failed())
        return "cannot create state directory: " + r.getErrorMessage();

    result.sha256 = sha256Hex(state);
    result.savedAt = nowIso(false);

    auto* windowObj = new juce::DynamicObject();
    if (window.x && window.y)
    {
        windowObj->setProperty("x", *window.x);
        windowObj->setProperty("y", *window.y);
    }
    windowObj->setProperty("onTop", window.onTop);

    const auto doc = protocol::makeObject({
        { "token", token },
        { "plugin", plugin.toVar() },
        { "window", juce::var(windowObj) },
        { "stateBase64", juce::Base64::toBase64(state.getData(), state.getSize()) },
        { "sha256", result.sha256 },
        { "savedAt", result.savedAt } });
    const std::string text = juce::JSON::toString(doc, false).toStdString() + "\n";

    namespace fs = std::filesystem;
    const fs::path finalPath = fileFor(token).getFullPathName().toStdString();
    const fs::path tmpPath = finalPath.string() + ".tmp";

    // 1. new content goes to a temp file first (the live file is untouched so far)
    if (!writeFileDurably(tmpPath, text))
        return "cannot write temp file " + String(tmpPath.string());

    // 2. keep the previous state under a timestamped name; never overwrite an existing backup
    std::error_code ec;
    result.previousBackup = juce::File();
    if (fs::exists(finalPath, ec))
    {
        const String stamp = nowIso(true);
        fs::path backup;
        for (int n = 0;; ++n)
        {
            backup = dir.getChildFile(token + ".state." + stamp + (n == 0 ? String() : "-" + String(n)) + ".json")
                         .getFullPathName().toStdString();
            if (!fs::exists(backup, ec))
                break;
        }
        fs::copy_file(finalPath, backup, fs::copy_options::none, ec);
        if (ec)
        {
            fs::remove(tmpPath, ec);
            return "cannot back up previous state: " + String(ec.message());
        }
        result.previousBackup = juce::File(String(backup.string()));
    }

    // 3. atomic replace
    fs::rename(tmpPath, finalPath, ec);
    if (ec)
        return "cannot replace state file: " + String(ec.message());

    result.file = fileFor(token);
    return {};
}

String StateStore::load(const String& token, StateFile& out) const
{
    if (!protocol::isValidToken(token))
        return "invalid token";
    const auto file = fileFor(token);
    if (!file.existsAsFile())
        return "no saved state for token '" + token + "' (" + file.getFullPathName() + ")";

    juce::var doc;
    if (juce::JSON::parse(file.loadFileAsString(), doc).failed() || !doc.isObject())
        return "state file is not valid JSON: " + file.getFullPathName();

    try
    {
        out.token = protocol::requireString(doc, "token");
        out.plugin = PluginRef::fromVar(doc["plugin"]);
        out.sha256 = protocol::requireString(doc, "sha256");
        out.savedAt = protocol::optString(doc, "savedAt").value_or(String());
        out.window.reset();
        if (doc["window"].isObject())
        {
            const auto w = doc["window"];
            WindowState ws;
            ws.onTop = static_cast<bool>(w["onTop"]);
            if (w["x"].isInt() && w["y"].isInt())
            {
                ws.x = static_cast<int>(w["x"]);
                ws.y = static_cast<int>(w["y"]);
            }
            out.window = ws;
        }
        const auto b64 = protocol::requireString(doc, "stateBase64");
        out.state.reset();
        juce::MemoryOutputStream mos(out.state, false);
        if (!juce::Base64::convertFromBase64(mos, b64))
            return "stateBase64 is not valid base64";
        mos.flush();
    }
    catch (const protocol::ProtocolError& e)
    {
        return "malformed state file: " + e.error.message;
    }

    if (sha256Hex(out.state) != out.sha256)
        return "state file checksum mismatch (file is corrupt): " + file.getFullPathName();
    return {};
}

// ---- init events -----------------------------------------------------------------------------
static std::filesystem::path uniqueInitBackup(const juce::File& dir, const String& token)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const String stamp = StateStore::nowIso(true);
    fs::path backup;
    for (int n = 0;; ++n)
    {
        backup = dir.getChildFile(token + ".init." + stamp + (n == 0 ? String() : "-" + String(n)) + ".json")
                     .getFullPathName().toStdString();
        if (!fs::exists(backup, ec))
            return backup;
    }
}

String StateStore::saveInit(const String& token, const juce::var& events, int delayMs, InitFile& out,
                            juce::File* previousBackup) const
{
    namespace fs = std::filesystem;
    if (!protocol::isValidToken(token))
        return "invalid token";
    if (auto r = dir.createDirectory(); r.failed())
        return "cannot create state directory: " + r.getErrorMessage();

    out.events = events;
    out.delayMs = delayMs;
    out.savedAt = nowIso(false);
    const auto doc = protocol::makeObject({ { "format", "delta-engine-init" }, { "version", 1 }, { "token", token },
                                            { "delayMs", delayMs }, { "events", events }, { "savedAt", out.savedAt } });
    const std::string text = juce::JSON::toString(doc, false).toStdString() + "\n";

    const fs::path finalPath = initFileFor(token).getFullPathName().toStdString();
    const fs::path tmpPath = finalPath.string() + ".tmp";
    if (!writeFileDurably(tmpPath, text))
        return "cannot write temp file " + String(tmpPath.string());

    std::error_code ec;
    if (previousBackup != nullptr)
        *previousBackup = juce::File();
    if (fs::exists(finalPath, ec))
    {
        const auto backup = uniqueInitBackup(dir, token);
        fs::copy_file(finalPath, backup, fs::copy_options::none, ec);
        if (ec)
        {
            fs::remove(tmpPath, ec);
            return "cannot back up previous init file: " + String(ec.message());
        }
        if (previousBackup != nullptr)
            *previousBackup = juce::File(String(backup.string()));
    }
    fs::rename(tmpPath, finalPath, ec);
    if (ec)
        return "cannot replace init file: " + String(ec.message());
    return {};
}

String StateStore::loadInit(const String& token, InitFile& out, bool& exists) const
{
    exists = false;
    if (!protocol::isValidToken(token))
        return "invalid token";
    const auto file = initFileFor(token);
    if (!file.existsAsFile())
        return {};
    juce::var doc;
    if (juce::JSON::parse(file.loadFileAsString(), doc).failed() || !doc.isObject() || !doc["events"].isArray())
        return "init file is not valid: " + file.getFullPathName();
    out.events = doc["events"];
    out.delayMs = doc["delayMs"].isInt() ? static_cast<int>(doc["delayMs"]) : 0;
    out.savedAt = doc["savedAt"].toString();
    exists = true;
    return {};
}

String StateStore::clearInit(const String& token, bool& hadFile, juce::File* backup) const
{
    namespace fs = std::filesystem;
    hadFile = false;
    if (backup != nullptr)
        *backup = juce::File();
    if (!protocol::isValidToken(token))
        return "invalid token";
    const fs::path finalPath = initFileFor(token).getFullPathName().toStdString();
    std::error_code ec;
    if (!fs::exists(finalPath, ec))
        return {};
    hadFile = true;
    const auto target = uniqueInitBackup(dir, token);
    fs::rename(finalPath, target, ec);
    if (ec)
        return "cannot move init file aside: " + String(ec.message());
    if (backup != nullptr)
        *backup = juce::File(String(target.string()));
    return {};
}

} // namespace delta
