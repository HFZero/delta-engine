// delta-engine-ctl: send one command line to the engine socket, print the reply line.
//   delta-engine-ctl [--socket PATH] '<json command>'
//   delta-engine-ctl [--socket PATH] play <token> <note> <velocity> <durationMs>
//   delta-engine-ctl [--socket PATH] params <token> [filter]   (compact table of the instrument's parameters)
//   delta-engine-ctl [--socket PATH] latency [--reset]   (live-play latency table from engine.latency)
//   delta-engine-ctl [--socket PATH] init <token> set [ch=N] [delay=MS] cc:29=0 bend:8192 param:<id>=0.5 ... | get | clear | apply [delay=MS]
//   delta-engine-ctl [--socket PATH] acoustics status | enable [hall] [mix=M] [mode=compose|mix|render] | disable
//                    | hall <hall> [mix=M] [mode=X] [mics=/abs/mics.json] | mic list | mic set <name> <x> <y> <z> [az] [el] | mic reset
//                    | positions | scene save|load <name> | scene list | source <token> <position> | source <token> <x> <y> <z> [az] [el]
//                    | remove <token> | balance <direct_db> <early_db> <late_db> [wet_db]
//   delta-engine-ctl [--socket PATH] appmode regular|accessory
//   delta-engine-ctl [--socket PATH] master gain <db|-inf> | meter [--reset] | limiter on|off [ceilingDb]
//   delta-engine-ctl [--socket PATH] watch    (subscribe to "played" + "instruments", print lines until Ctrl-C)
#include "common/SocketPath.h"
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <iostream>
#include <juce_core/juce_core.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static volatile std::sig_atomic_t g_interrupted = 0;

static int watch(int fd)
{
    struct sigaction sa {};
    sa.sa_handler = [](int) { g_interrupted = 1; };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, nullptr); // no SA_RESTART: read() returns EINTR
    sigaction(SIGTERM, &sa, nullptr);

    const std::string sub = R"({"id":"watch","cmd":"engine.subscribe","topics":["played","instruments"]})" "\n";
    if (::write(fd, sub.data(), sub.size()) != static_cast<ssize_t>(sub.size()))
        return 1;
    std::string line;
    char chunk[4096];
    while (!g_interrupted)
    {
        const auto n = ::read(fd, chunk, sizeof(chunk));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
        {
            if (!g_interrupted)
                std::cerr << "delta-engine-ctl: connection closed\n";
            return g_interrupted ? 0 : 1;
        }
        for (ssize_t i = 0; i < n; ++i)
        {
            if (chunk[i] == '\n')
            {
                std::cout << line << std::endl; // flushed per line
                line.clear();
            }
            else
                line.push_back(chunk[i]);
        }
    }
    return 0;
}

static int connectTo(const std::string& path)
{
    sockaddr_un addr {};
    if (path.size() >= sizeof(addr.sun_path))
    {
        std::cerr << "socket path too long\n";
        return -1;
    }
    addr.sun_family = AF_UNIX;
    std::copy(path.begin(), path.end(), addr.sun_path);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0 || ::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0)
    {
        std::cerr << "delta-engine-ctl: cannot connect to " << path << " (is delta-engine running?)\n";
        if (fd >= 0) ::close(fd);
        return -1;
    }
    return fd;
}

static bool request(int fd, const std::string& line, std::string& reply)
{
    const std::string out = line + "\n";
    if (::write(fd, out.data(), out.size()) != static_cast<ssize_t>(out.size()))
        return false;
    reply.clear();
    char c;
    while (::read(fd, &c, 1) == 1)
    {
        if (c == '\n') return true;
        reply.push_back(c);
    }
    return false;
}

// Prints `index  id  name  value  text  unit` for every parameter whose id or name contains `filter` (case-insensitive).
static int printParams(int fd, const std::string& token, const juce::String& filter)
{
    std::string reply;
    const std::string cmd = R"({"id":"p","cmd":"instrument.params.list","token":")" + token + R"("})";
    if (!request(fd, cmd, reply))
    {
        std::cerr << "delta-engine-ctl: connection closed without a reply\n";
        return 1;
    }
    const auto parsed = juce::JSON::parse(juce::String(reply));
    if (!parsed.isObject() || !static_cast<bool>(parsed["ok"]))
    {
        std::cout << reply << "\n";
        return 1;
    }
    std::printf("%5s  %-28s %-32s %8s  %-18s %s\n", "idx", "id", "name", "value", "text", "flags");
    int shown = 0;
    const auto* arr = parsed["params"].getArray();
    for (const auto& p : *arr)
    {
        const auto id = p["id"].toString();
        const auto name = p["name"].toString();
        if (filter.isNotEmpty() && !id.containsIgnoreCase(filter) && !name.containsIgnoreCase(filter))
            continue;
        const auto text = p["text"].toString() + (p["label"].toString().isNotEmpty() ? " " + p["label"].toString() : juce::String());
        std::string flags;
        if (static_cast<bool>(p["isBoolean"])) flags += "bool ";
        else if (static_cast<bool>(p["isDiscrete"])) flags += "steps=" + std::to_string(static_cast<int>(p["numSteps"])) + " ";
        if (!static_cast<bool>(p["automatable"])) flags += "!auto ";
        if (p["category"].toString() != "generic") flags += p["category"].toString().toStdString();
        std::printf("%5d  %-28s %-32s %8.4f  %-18s %s\n", static_cast<int>(p["index"]), id.substring(0, 28).toRawUTF8(),
                    name.substring(0, 32).toRawUTF8(), static_cast<double>(p["value"]), text.substring(0, 18).toRawUTF8(), flags.c_str());
        ++shown;
    }
    std::printf("%d of %d parameters\n", shown, arr->size());
    return 0;
}

// Short table of the engine.latency reply; --reset clears the probe after reading.
static int printLatency(int fd, bool reset)
{
    std::string reply;
    const std::string cmd = std::string(R"({"id":"l","cmd":"engine.latency","reset":)") + (reset ? "true" : "false") + "}";
    if (!request(fd, cmd, reply))
    {
        std::cerr << "delta-engine-ctl: connection closed without a reply\n";
        return 1;
    }
    const auto r = juce::JSON::parse(juce::String(reply));
    if (!r.isObject() || !static_cast<bool>(r["ok"]))
    {
        std::cout << reply << "\n";
        return 1;
    }
    std::printf("%-20s %6s %9s %9s %9s\n", "segment (ms)", "count", "median", "p95", "max");
    const std::pair<const char*, const char*> rows[] = { { "receiveToEnqueue", "receive->enqueue" }, { "enqueueToRender", "enqueue->render" },
                                                         { "renderToOnset", "render->onset" }, { "total", "total receive->onset" } };
    for (auto& [key, label] : rows)
    {
        const auto s = r["segments"][key];
        std::printf("%-20s %6d %9.3f %9.3f %9.3f\n", label, static_cast<int>(s["count"]), static_cast<double>(s["medianMs"]),
                    static_cast<double>(s["p95Ms"]), static_cast<double>(s["maxMs"]));
    }
    std::printf("notes %d, measured %d, masked %d, no onset %d, pending %d (onset = output above %d dBFS)\n",
                static_cast<int>(r["notes"]), static_cast<int>(r["measured"]), static_cast<int>(r["masked"]),
                static_cast<int>(r["noOnset"]), static_cast<int>(r["pending"]), static_cast<int>(r["onsetThresholdDbfs"]));
    const auto d = r["device"];
    std::printf("device %s: %.0f Hz, buffer %d samples = %.3f ms, output latency %d samples = %.3f ms, input latency %.3f ms\n",
                d["name"].toString().toRawUTF8(), static_cast<double>(d["sampleRate"]), static_cast<int>(d["bufferSamples"]),
                static_cast<double>(d["bufferMs"]), static_cast<int>(d["outputLatencySamples"]), static_cast<double>(d["outputLatencyMs"]),
                static_cast<double>(d["inputLatencyMs"]));
    for (const auto& i : *r["instruments"].getArray())
        std::printf("instrument %-20s plugin latency %d samples\n", i["token"].toString().toRawUTF8(), static_cast<int>(i["latencySamples"]));
    return 0;
}

// `init <token> set|get|clear|apply ...`: per-instrument init events (instrument.init.*). Events default to channel 1;
// `ch=N` changes the channel of the events after it; `delay=MS` is the delay before they are sent.
static std::string buildInitCommand(const std::string& token, const std::string& verb, char** args, int count, std::string& error)
{
    using juce::var;
    auto* cmd = new juce::DynamicObject();
    var holder(cmd);
    cmd->setProperty("id", "init");
    cmd->setProperty("cmd", juce::String("instrument.init.") + verb);
    cmd->setProperty("token", juce::String(token));
    int channel = 1;
    juce::Array<var> events;
    for (int k = 0; k < count; ++k)
    {
        const juce::String a(args[k]);
        if (a.startsWith("ch="))
            channel = a.fromFirstOccurrenceOf("=", false, false).getIntValue();
        else if (a.startsWith("delay="))
            cmd->setProperty("delayMs", a.fromFirstOccurrenceOf("=", false, false).getIntValue());
        else if (verb == "set" && (a.startsWith("cc:") || a.startsWith("bend:") || a.startsWith("param:")))
        {
            auto* e = new juce::DynamicObject();
            const auto body = a.fromFirstOccurrenceOf(":", false, false);
            if (a.startsWith("cc:") && body.contains("="))
            {
                e->setProperty("type", "cc");
                e->setProperty("channel", channel);
                e->setProperty("controller", body.upToFirstOccurrenceOf("=", false, false).getIntValue());
                e->setProperty("value", body.fromFirstOccurrenceOf("=", false, false).getIntValue());
            }
            else if (a.startsWith("bend:"))
            {
                e->setProperty("type", "pitchBend");
                e->setProperty("channel", channel);
                e->setProperty("value", body.getIntValue());
            }
            else if (a.startsWith("param:") && body.contains("="))
            {
                e->setProperty("type", "param");
                e->setProperty("id", body.upToLastOccurrenceOf("=", false, false));
                e->setProperty("value", body.fromLastOccurrenceOf("=", false, false).getDoubleValue());
            }
            else
            {
                delete e;
                error = "bad event '" + a.toStdString() + "' (use cc:<n>=<v>, bend:<v>, param:<id>=<0..1>)";
                return {};
            }
            events.add(var(e));
        }
        else
        {
            error = "unexpected argument '" + a.toStdString() + "'";
            return {};
        }
    }
    if (verb == "set")
        cmd->setProperty("events", var(events));
    return juce::JSON::toString(holder, true).toStdString();
}

// `acoustics <verb> ...`: builds the acoustics.* request. Returns "" and sets `error` on a usage problem.
static std::string buildAcousticsCommand(char** args, int count, std::string& error)
{
    using juce::var;
    auto* cmd = new juce::DynamicObject();
    var holder(cmd);
    cmd->setProperty("id", "ac");
    const std::string verb = count >= 1 ? args[0] : "";
    auto num = [&](int k) { return juce::String(args[k]).getDoubleValue(); };
    auto isNum = [&](int k) { return juce::String(args[k]).containsOnly("+-.0123456789eE") && juce::String(args[k]).isNotEmpty(); };
    auto options = [&](int from, bool withMics = false) { // mix=M mode=X [mics=/abs/path/mics.json]
        for (int k = from; k < count; ++k)
        {
            const juce::String a(args[k]);
            if (a.startsWith("mix=") || a.startsWith("mode="))
                cmd->setProperty(a.upToFirstOccurrenceOf("=", false, false), a.fromFirstOccurrenceOf("=", false, false));
            else if (withMics && a.startsWith("mics="))
                cmd->setProperty("micsFile", a.fromFirstOccurrenceOf("=", false, false));
            else
            {
                error = "unexpected argument '" + a.toStdString() + "'";
                return false;
            }
        }
        return true;
    };
    if (verb == "status" && count == 1)
        cmd->setProperty("cmd", "acoustics.status");
    else if (verb == "disable" && count == 1)
        cmd->setProperty("cmd", "acoustics.disable");
    else if (verb == "enable")
    {
        cmd->setProperty("cmd", "acoustics.enable");
        int from = 1;
        if (count >= 2 && !juce::String(args[1]).contains("="))
            cmd->setProperty("hall", juce::String(args[from++]));
        if (!options(from))
            return {};
    }
    else if (verb == "hall" && count >= 2)
    {
        cmd->setProperty("cmd", "acoustics.hall.set");
        cmd->setProperty("hall", juce::String(args[1]));
        if (!options(2, true))
            return {};
    }
    else if (verb == "mic" && count == 2 && juce::String(args[1]) == "list")
        cmd->setProperty("cmd", "acoustics.mic.list");
    else if (verb == "mic" && count == 2 && juce::String(args[1]) == "reset")
        cmd->setProperty("cmd", "acoustics.mic.reset");
    else if (verb == "mic" && count >= 2 && juce::String(args[1]) == "set" && count >= 6 && count <= 8 && isNum(3) && isNum(4) && isNum(5)
             && (count < 7 || isNum(6)) && (count < 8 || isNum(7)))
    {
        cmd->setProperty("cmd", "acoustics.mic.set");
        cmd->setProperty("name", juce::String(args[2]));
        cmd->setProperty("x", num(3));
        cmd->setProperty("y", num(4));
        cmd->setProperty("z", num(5));
        if (count >= 7)
            cmd->setProperty("az", num(6));
        if (count == 8)
            cmd->setProperty("el", num(7));
    }
    else if (verb == "positions" && count == 1)
        cmd->setProperty("cmd", "acoustics.positions.list");
    else if (verb == "scene" && count == 2 && juce::String(args[1]) == "list")
        cmd->setProperty("cmd", "acoustics.scene.list");
    else if (verb == "scene" && count == 3 && (juce::String(args[1]) == "save" || juce::String(args[1]) == "load"))
    {
        cmd->setProperty("cmd", "acoustics.scene." + juce::String(args[1]));
        cmd->setProperty("name", juce::String(args[2]));
    }
    else if (verb == "source" && count == 3 && !isNum(2))
    {
        cmd->setProperty("cmd", "acoustics.source.set");
        cmd->setProperty("token", juce::String(args[1]));
        cmd->setProperty("position", juce::String(args[2]));
    }
    else if (verb == "source" && (count >= 5 && count <= 7) && isNum(2) && isNum(3) && isNum(4) && (count < 6 || isNum(5)) && (count < 7 || isNum(6)))
    {
        cmd->setProperty("cmd", "acoustics.source.set");
        cmd->setProperty("token", juce::String(args[1]));
        cmd->setProperty("x", num(2));
        cmd->setProperty("y", num(3));
        cmd->setProperty("z", num(4));
        if (count >= 6)
            cmd->setProperty("az", num(5));
        if (count == 7)
            cmd->setProperty("el", num(6));
    }
    else if (verb == "remove" && count == 2)
    {
        cmd->setProperty("cmd", "acoustics.source.remove");
        cmd->setProperty("token", juce::String(args[1]));
    }
    else if (verb == "balance" && (count == 4 || count == 5) && isNum(1) && isNum(2) && isNum(3) && (count == 4 || isNum(4)))
    {
        cmd->setProperty("cmd", "acoustics.balance.set");
        cmd->setProperty("direct_db", num(1));
        cmd->setProperty("early_db", num(2));
        cmd->setProperty("late_db", num(3));
        if (count == 5)
            cmd->setProperty("wet_db", num(4));
    }
    else
    {
        error = "usage: delta-engine-ctl acoustics status | enable [hall] [mix=M] [mode=X] | disable | hall <hall> [mix=M] [mode=X] [mics=/abs/mics.json] "
                "| mic list | mic set <name> <x> <y> <z> [az] [el] | mic reset | positions | scene save|load <name> | scene list "
                "| source <token> <position> | source <token> <x> <y> <z> [az] [el] | remove <token> | balance <direct_db> <early_db> <late_db> [wet_db]";
        return {};
    }
    return juce::JSON::toString(holder, true).toStdString();
}

// `master gain|meter|limiter ...`: builds the master.* request. Returns "" and sets `error` on a usage problem.
static std::string buildMasterCommand(char** args, int count, std::string& error)
{
    auto* cmd = new juce::DynamicObject();
    juce::var holder(cmd);
    cmd->setProperty("id", "ma");
    const std::string verb = count >= 1 ? args[0] : "";
    auto isNum = [&](int k) { return juce::String(args[k]).containsOnly("+-.0123456789eE") && juce::String(args[k]).isNotEmpty(); };
    if (verb == "gain" && count == 2 && (isNum(1) || juce::String(args[1]).equalsIgnoreCase("-inf")))
    {
        cmd->setProperty("cmd", "master.gain.set");
        if (isNum(1))
            cmd->setProperty("db", juce::String(args[1]).getDoubleValue());
        else
            cmd->setProperty("db", "-inf");
    }
    else if (verb == "meter" && (count == 1 || (count == 2 && std::string(args[1]) == "--reset")))
    {
        cmd->setProperty("cmd", "master.meter");
        if (count == 2)
            cmd->setProperty("reset", true);
    }
    else if (verb == "limiter" && (count == 2 || (count == 3 && isNum(2))) && (std::string(args[1]) == "on" || std::string(args[1]) == "off"))
    {
        cmd->setProperty("cmd", "master.limiter.set");
        cmd->setProperty("enabled", std::string(args[1]) == "on");
        if (count == 3)
            cmd->setProperty("ceilingDb", juce::String(args[2]).getDoubleValue());
    }
    else
    {
        error = "usage: delta-engine-ctl master gain <db|-inf> | meter [--reset] | limiter on|off [ceilingDb]";
        return {};
    }
    return juce::JSON::toString(holder, true).toStdString();
}

// Readable acoustics.status; the other acoustics verbs print the raw reply line.
static void printAcousticsStatus(const juce::var& r)
{
    if (!static_cast<bool>(r["available"]))
    {
        std::printf("acoustics: not available (engine built without DELTA Acoustics)\n");
        return;
    }
    const auto b = r["balance"];
    std::printf("acoustics: %s, hall %s, mix %s, mode %s, %s\n", static_cast<bool>(r["enabled"]) ? "ENABLED" : "disabled",
                r["hall"].toString().toRawUTF8(), r["mix"].toString().isEmpty() ? "(default)" : r["mix"].toString().toRawUTF8(),
                r["mode"].toString().toRawUTF8(), r["libVersion"].toString().toRawUTF8());
    std::printf("balance: direct %.1f dB, early %.1f dB, late %.1f dB, wet %.1f dB; CPU %.1f%%\n", static_cast<double>(b["direct_db"]),
                static_cast<double>(b["early_db"]), static_cast<double>(b["late_db"]), static_cast<double>(b["wet_db"]),
                100.0 * static_cast<double>(r["cpuLoad"]));
    for (const auto& s : *r["sources"].getArray())
    {
        const auto p = s["placement"];
        const auto where = p.hasProperty("position") ? p["position"].toString()
            : juce::String::formatted("x %.2f y %.2f z %.2f az %.1f", static_cast<double>(p["x"]), static_cast<double>(p["y"]),
                                      static_cast<double>(p["z"]), static_cast<double>(p["az"]));
        std::printf("  %-20s %-34s %s%s\n", s["token"].toString().toRawUTF8(), where.toRawUTF8(),
                    static_cast<bool>(s["attached"]) ? "attached" : (static_cast<bool>(s["loaded"]) ? "waiting" : "not loaded"),
                    static_cast<bool>(s["pendingMove"]) ? " (move pending)" : "");
    }
    if (r["lastError"].isString())
        std::printf("last error: %s\n", r["lastError"].toString().toRawUTF8());
    if (const auto* pos = r["positions"].getArray(); pos != nullptr && !pos->isEmpty())
    {
        std::printf("stage positions:");
        for (const auto& n : *pos)
            std::printf(" %s", n.toString().toRawUTF8());
        std::printf("\n");
    }
}

int main(int argc, char** argv)
{
    std::string socketPath = delta::defaultSocketPath();
    int i = 1;
    if (i + 1 < argc && std::string(argv[i]) == "--socket")
    {
        socketPath = argv[i + 1];
        i += 2;
    }
    if (i >= argc)
    {
        std::cerr << "usage: delta-engine-ctl [--socket PATH] '<json>' | play <token> <note> <velocity> <durationMs> | params <token> [filter] | init <token> set|get|clear|apply ... | latency [--reset] | acoustics <verb> ... | master <verb> ... | appmode regular|accessory | watch\n";
        return 64;
    }

    const int fd = connectTo(socketPath);
    if (fd < 0)
        return 1;

    std::string reply;
    const std::string first = argv[i];

    if (first == "watch")
    {
        const int rc = watch(fd);
        ::close(fd);
        return rc;
    }

    if (first == "acoustics")
    {
        std::string error;
        const auto cmd = buildAcousticsCommand(argv + i + 1, argc - i - 1, error);
        if (!error.empty())
        {
            std::cerr << "delta-engine-ctl: " << error << "\n";
            return 64;
        }
        if (!request(fd, cmd, reply))
        {
            std::cerr << "delta-engine-ctl: connection closed without a reply\n";
            return 1;
        }
        ::close(fd);
        const auto parsed = juce::JSON::parse(juce::String(reply));
        const bool ok = parsed.isObject() && static_cast<bool>(parsed["ok"]);
        if (ok && std::string(argv[i + 1]) == "status")
            printAcousticsStatus(parsed);
        else
            std::cout << reply << "\n";
        return ok ? 0 : 1;
    }

    if (first == "appmode")
    {
        if (argc - i != 2 || (std::string(argv[i + 1]) != "regular" && std::string(argv[i + 1]) != "accessory"))
        {
            std::cerr << "usage: delta-engine-ctl [--socket PATH] appmode regular|accessory\n";
            return 64;
        }
        const std::string cmd = std::string(R"({"id":"am","cmd":"engine.app.mode.set","mode":")") + argv[i + 1] + "\"}";
        if (!request(fd, cmd, reply))
        {
            std::cerr << "delta-engine-ctl: connection closed without a reply\n";
            return 1;
        }
        std::cout << reply << "\n";
        const auto parsed = juce::JSON::parse(juce::String(reply));
        return parsed.isObject() && static_cast<bool>(parsed["ok"]) ? 0 : 1;
    }

    if (first == "master")
    {
        std::string error;
        const auto cmd = buildMasterCommand(argv + i + 1, argc - i - 1, error);
        if (!error.empty())
        {
            std::cerr << "delta-engine-ctl: " << error << "\n";
            return 64;
        }
        if (!request(fd, cmd, reply))
        {
            std::cerr << "delta-engine-ctl: connection closed without a reply\n";
            return 1;
        }
        ::close(fd);
        std::cout << reply << "\n";
        const auto parsed = juce::JSON::parse(juce::String(reply));
        return parsed.isObject() && static_cast<bool>(parsed["ok"]) ? 0 : 1;
    }

    if (first == "latency")
    {
        const int rc = printLatency(fd, argc - i >= 2 && std::string(argv[i + 1]) == "--reset");
        ::close(fd);
        return rc;
    }

    if (first == "init")
    {
        const std::string verb = argc - i >= 3 ? argv[i + 2] : "";
        if (verb != "set" && verb != "get" && verb != "clear" && verb != "apply")
        {
            std::cerr << "usage: delta-engine-ctl init <token> set [ch=N] [delay=MS] cc:29=0 ... | get | clear | apply [delay=MS]\n";
            return 64;
        }
        std::string error;
        const auto cmd = buildInitCommand(argv[i + 1], verb, argv + i + 3, argc - i - 3, error);
        if (!error.empty())
        {
            std::cerr << "delta-engine-ctl: " << error << "\n";
            return 64;
        }
        if (!request(fd, cmd, reply))
        {
            std::cerr << "delta-engine-ctl: connection closed without a reply\n";
            return 1;
        }
        std::cout << reply << "\n";
        ::close(fd);
        const auto parsed = juce::JSON::parse(juce::String(reply));
        return parsed.isObject() && static_cast<bool>(parsed["ok"]) ? 0 : 1;
    }

    if (first == "params")
    {
        if (argc - i < 2 || argc - i > 3)
        {
            std::cerr << "usage: delta-engine-ctl params <token> [filter]\n";
            return 64;
        }
        const int rc = printParams(fd, argv[i + 1], argc - i == 3 ? juce::String(argv[i + 2]) : juce::String());
        ::close(fd);
        return rc;
    }

    if (first == "play")
    {
        if (argc - i != 5)
        {
            std::cerr << "usage: delta-engine-ctl play <token> <note> <velocity> <durationMs>\n";
            return 64;
        }
        const std::string token = argv[i + 1];
        const int note = std::stoi(argv[i + 2]);
        const int velocity = std::stoi(argv[i + 3]);
        const double durationMs = std::stod(argv[i + 4]);

        if (!request(fd, R"({"id":"s","cmd":"engine.status"})", reply))
            return 1;
        const auto status = juce::JSON::parse(juce::String(reply));
        const auto anchor = status["anchor"];
        if (!anchor.isObject())
        {
            std::cerr << reply << "\n";
            return 1;
        }
        // Current position = anchor extrapolated to "now" on the engine's host clock.
        const double sr = anchor["sample_rate"];
        const double elapsedNs = static_cast<double>(static_cast<juce::int64>(status["hostNowNs"]))
                                 - static_cast<double>(static_cast<juce::int64>(anchor["host_ns"]));
        const auto nowPos = static_cast<juce::int64>(anchor["position"])
                            + static_cast<juce::int64>(std::llround(elapsedNs * 1e-9 * sr * static_cast<double>(anchor["speed"])));
        const auto offPos = nowPos + static_cast<juce::int64>(std::llround(durationMs * 1e-3 * sr));

        const std::string cmd = R"({"id":"play","cmd":"events.schedule","token":")" + token
            + R"(","events":[{"at":"now","type":"noteOn","channel":1,"note":)" + std::to_string(note)
            + R"(,"velocity":)" + std::to_string(velocity)
            + R"(},{"at":)" + std::to_string(offPos) + R"(,"type":"noteOff","channel":1,"note":)" + std::to_string(note) + "}]}";
        if (!request(fd, cmd, reply))
            return 1;
    }
    else if (!request(fd, first, reply))
    {
        std::cerr << "delta-engine-ctl: connection closed without a reply\n";
        return 1;
    }

    std::cout << reply << "\n";
    ::close(fd);
    const auto parsed = juce::JSON::parse(juce::String(reply));
    return parsed.isObject() && static_cast<bool>(parsed["ok"]) ? 0 : 1; // exit status mirrors "ok"
}
