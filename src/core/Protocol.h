// Protocol v0: request parsing, validation helpers and reply construction.
#pragma once
#include <juce_core/juce_core.h>
#include <initializer_list>
#include <optional>
#include <utility>

namespace delta::protocol
{

// Error codes (snake_case, part of the contract).
namespace err
{
inline constexpr const char* parseError = "parse_error";
inline constexpr const char* invalidRequest = "invalid_request";
inline constexpr const char* unknownCommand = "unknown_command";
inline constexpr const char* missingField = "missing_field";
inline constexpr const char* invalidField = "invalid_field";
inline constexpr const char* invalidToken = "invalid_token";
inline constexpr const char* notLoaded = "not_loaded";
inline constexpr const char* alreadyLoaded = "already_loaded";
inline constexpr const char* loadFailed = "load_failed";
inline constexpr const char* tooManyInstruments = "too_many_instruments";
inline constexpr const char* queueFull = "queue_full";
inline constexpr const char* stateError = "state_error";
inline constexpr const char* noGui = "no_gui";
inline constexpr const char* templateError = "template_error";
inline constexpr const char* templateExists = "template_exists";
inline constexpr const char* fileExists = "file_exists";
inline constexpr const char* captureActive = "capture_active";
inline constexpr const char* captureError = "capture_error";
inline constexpr const char* acousticsUnavailable = "acoustics_unavailable";
inline constexpr const char* acousticsError = "acoustics_error";
inline constexpr const char* internal = "internal_error";
} // namespace err

struct Error
{
    juce::String code;
    juce::String message;
};

/** Thrown by field accessors; the dispatcher turns it into an error reply. */
struct ProtocolError
{
    Error error;
};

struct Request
{
    juce::var id;        // echoed back verbatim (void -> null)
    juce::String cmd;
    juce::var params;    // the whole request object
};

/** Parses one line. On failure returns the error; `out.id` is filled when it could be recovered. */
std::optional<Error> parseRequest(const juce::String& line, Request& out);

/** Token grammar: ^[A-Za-z0-9_]{1,64}$ */
bool isValidToken(const juce::String& token);

// ---- reply construction ------------------------------------------------------
using Props = std::initializer_list<std::pair<const char*, juce::var>>;

juce::var makeObject(Props props = {});
juce::var okReply(const juce::var& id, juce::var body = {});
juce::var errorReply(const juce::var& id, const Error& e);
juce::String toLine(const juce::var& reply); // single line, no trailing newline

// ---- field accessors (throw ProtocolError) -----------------------------------
bool has(const juce::var& obj, const char* key);
juce::String requireString(const juce::var& obj, const char* key);
juce::String requireToken(const juce::var& obj, const char* key = "token");
std::optional<juce::String> optString(const juce::var& obj, const char* key);
std::optional<bool> optBool(const juce::var& obj, const char* key);
std::optional<double> optNumber(const juce::var& obj, const char* key);
/** Integer in [lo, hi]; JSON numbers with a fractional part are rejected. */
juce::int64 requireInt(const juce::var& obj, const char* key, juce::int64 lo, juce::int64 hi);
std::optional<juce::int64> optInt(const juce::var& obj, const char* key, juce::int64 lo, juce::int64 hi);

[[noreturn]] void fail(const char* code, const juce::String& message);

} // namespace delta::protocol
