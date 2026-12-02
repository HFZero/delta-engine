// Maps protocol requests to Controller calls. Pure function of the input line (no I/O).
#pragma once
#include "Controller.h"

namespace delta
{

struct HandlerResult
{
    juce::String replyLine;       // single line, no trailing newline
    bool shutdownRequested = false;
};

class Dispatcher
{
public:
    explicit Dispatcher(Controller& c) : controller(c) {}

    HandlerResult handleLine(const juce::String& line);

private:
    juce::var dispatch(const protocol::Request& request, bool& shutdown);
    Controller& controller;
};

} // namespace delta
