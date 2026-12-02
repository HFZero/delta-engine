#include "Protocol.h"
#include <cmath>

namespace delta::protocol
{

using juce::String;
using juce::var;

[[noreturn]] void fail(const char* code, const String& message)
{
    throw ProtocolError{ Error{ code, message } };
}

std::optional<Error> parseRequest(const String& line, Request& out)
{
    var parsed;
    if (juce::JSON::parse(line, parsed).failed() || parsed.getDynamicObject() == nullptr)
        return Error{ err::parseError, "request must be one JSON object per line" };

    out.params = parsed;
    out.id = parsed.getProperty("id", var());

    if (!parsed.hasProperty("cmd"))
        return Error{ err::invalidRequest, "missing field 'cmd'" };

    const var cmd = parsed["cmd"];
    if (!cmd.isString() || cmd.toString().isEmpty())
        return Error{ err::invalidRequest, "'cmd' must be a non-empty string" };

    out.cmd = cmd.toString();
    return std::nullopt;
}

bool isValidToken(const String& token)
{
    const int n = token.length();
    if (n < 1 || n > 64)
        return false;
    for (auto c : token)
    {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok)
            return false;
    }
    return true;
}

var makeObject(Props props)
{
    auto* o = new juce::DynamicObject();
    for (auto& p : props)
        o->setProperty(juce::Identifier(p.first), p.second);
    return var(o);
}

var okReply(const var& id, var body)
{
    auto* o = new juce::DynamicObject();
    o->setProperty("id", id);
    o->setProperty("ok", true);
    if (auto* b = body.getDynamicObject())
        for (auto& p : b->getProperties())
            o->setProperty(p.name, p.value);
    return var(o);
}

var errorReply(const var& id, const Error& e)
{
    auto* o = new juce::DynamicObject();
    o->setProperty("id", id);
    o->setProperty("ok", false);
    o->setProperty("error", makeObject({ { "code", e.code }, { "message", e.message } }));
    return var(o);
}

String toLine(const var& reply)
{
    return juce::JSON::toString(reply, true);
}

bool has(const var& obj, const char* key)
{
    return obj.isObject() && obj.hasProperty(juce::Identifier(key)) && !obj[juce::Identifier(key)].isVoid();
}

String requireString(const var& obj, const char* key)
{
    if (!has(obj, key))
        fail(err::missingField, String("missing field '") + key + "'");
    const var v = obj[juce::Identifier(key)];
    if (!v.isString())
        fail(err::invalidField, String("field '") + key + "' must be a string");
    return v.toString();
}

String requireToken(const var& obj, const char* key)
{
    const auto t = requireString(obj, key);
    if (!isValidToken(t))
        fail(err::invalidToken, "token must match ^[A-Za-z0-9_]{1,64}$");
    return t;
}

std::optional<String> optString(const var& obj, const char* key)
{
    if (!has(obj, key))
        return std::nullopt;
    return requireString(obj, key);
}

std::optional<bool> optBool(const var& obj, const char* key)
{
    if (!has(obj, key))
        return std::nullopt;
    const var v = obj[juce::Identifier(key)];
    if (!v.isBool())
        fail(err::invalidField, String("field '") + key + "' must be a boolean");
    return static_cast<bool>(v);
}

std::optional<double> optNumber(const var& obj, const char* key)
{
    if (!has(obj, key))
        return std::nullopt;
    const var v = obj[juce::Identifier(key)];
    if (!(v.isInt() || v.isInt64() || v.isDouble()))
        fail(err::invalidField, String("field '") + key + "' must be a number");
    return static_cast<double>(v);
}

static juce::int64 toInteger(const var& v, const char* key, juce::int64 lo, juce::int64 hi)
{
    juce::int64 result = 0;
    if (v.isInt() || v.isInt64())
        result = static_cast<juce::int64>(v);
    else if (v.isDouble())
    {
        const double d = v;
        if (std::floor(d) != d || std::fabs(d) > 9.0e15)
            fail(err::invalidField, String("field '") + key + "' must be an integer");
        result = static_cast<juce::int64>(d);
    }
    else
        fail(err::invalidField, String("field '") + key + "' must be an integer");

    if (result < lo || result > hi)
        fail(err::invalidField, String("field '") + key + "' out of range [" + String(lo) + ", " + String(hi) + "]");
    return result;
}

juce::int64 requireInt(const var& obj, const char* key, juce::int64 lo, juce::int64 hi)
{
    if (!has(obj, key))
        fail(err::missingField, String("missing field '") + key + "'");
    return toInteger(obj[juce::Identifier(key)], key, lo, hi);
}

std::optional<juce::int64> optInt(const var& obj, const char* key, juce::int64 lo, juce::int64 hi)
{
    if (!has(obj, key))
        return std::nullopt;
    return toInteger(obj[juce::Identifier(key)], key, lo, hi);
}

} // namespace delta::protocol
