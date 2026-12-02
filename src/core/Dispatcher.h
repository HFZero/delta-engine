// Maps protocol requests to Controller calls. Pure function of the input line (no I/O).
#pragma once
#include "Controller.h"
#include "EventHub.h"

namespace delta
{

struct HandlerResult
{
    juce::String replyLine;       // single line, no trailing newline
    bool shutdownRequested = false;
    std::function<void()> afterReply;   // run by the server once the reply line has been written
};

class Dispatcher
{
public:
    explicit Dispatcher(Controller& c, EventHub* h = nullptr) : controller(c), hub(h) {}

    /** `connection` is the sink of the socket the line arrived on (null when there is none, e.g. in unit tests). */
    HandlerResult handleLine(const juce::String& line, const std::shared_ptr<EventSink>& connection = nullptr);

private:
    juce::var dispatch(const protocol::Request& request, bool& shutdown, const std::shared_ptr<EventSink>& connection,
                       std::function<void()>& afterReply);
    Controller& controller;
    EventHub* hub;
};

} // namespace delta
