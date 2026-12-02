// Plugin window geometry shared by the window host, controller and event hub.
#pragma once
#include <juce_core/juce_core.h>

namespace delta
{

struct ScreenRect
{
    int x = 0, y = 0, width = 0, height = 0;
};

/** Outer frame of a plugin window and the usable area of the display it is on (screen points). */
struct WindowGeometry
{
    int x = 0, y = 0, width = 0, height = 0;
    ScreenRect screen;
};

struct WindowEvent
{
    juce::String token;
    bool visible = false;
    bool onTop = false;
    WindowGeometry geometry;
};

/** Adds x, y, width, height and screen{x,y,width,height} to an object. */
void addGeometry(juce::var& obj, const WindowGeometry& g);

} // namespace delta
