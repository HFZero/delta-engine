// Maps protocol requests to Controller calls. Pure function of the input line (no I/O).
#pragma once
#include "Acoustics.h"
#include "AppMode.h"
#include "Master.h"
#include "Performer.h"
#include "Controller.h"
#include "EventHub.h"
#include "TemplateService.h"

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
    explicit Dispatcher(Controller& c, EventHub* h = nullptr, TemplateService* t = nullptr,
                        AcousticsService* a = nullptr, MasterService* m = nullptr, AppModeService* am = nullptr, PerformerService* pf = nullptr)
        : controller(c), hub(h), templates(t), acoustics(a), master(m), appMode(am), performers(pf) {}

    /** `connection` is the sink of the socket the line arrived on (null when there is none, e.g. in unit tests). */
    HandlerResult handleLine(const juce::String& line, const std::shared_ptr<EventSink>& connection = nullptr);

private:
    juce::var dispatch(const protocol::Request& request, bool& shutdown, const std::shared_ptr<EventSink>& connection,
                       std::function<void()>& afterReply);
    juce::var announce(const char* change, juce::var result);
    std::mutex eventMutex;
    Controller& controller;
    EventHub* hub;
    TemplateService* templates;
    AcousticsService* acoustics;
    MasterService* master;
    AppModeService* appMode;
    PerformerService* performers;
};

} // namespace delta
