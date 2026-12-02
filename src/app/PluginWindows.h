// juce::DocumentWindow based plugin editor windows (message thread only).
#pragma once
#include "core/Controller.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <map>
#include <memory>

namespace delta
{

class PluginWindowHost final : public IWindowHost
{
public:
    PluginWindowHost();
    ~PluginWindowHost() override;

    juce::Result show(const juce::String& token, juce::AudioProcessor& processor, bool onTop,
                      std::optional<std::pair<int, int>> topLeft) override;
    void hide(const juce::String& token) override;
    bool isShown(const juce::String& token) const override;
    std::optional<std::pair<int, int>> lastTopLeft(const juce::String& token) const override;
    void setListener(std::function<void(const WindowEvent&)> l) override { listener = std::move(l); }
    std::optional<WindowGeometry> geometry(const juce::String& token) const override;
    void closeAll();

private:
    class Window;
    void emit(const juce::String& token, bool visible, bool onTop, const WindowGeometry& g);
    static WindowGeometry geometryOf(const juce::Component& w);
    std::function<void(const WindowEvent&)> listener;
    std::map<juce::String, std::unique_ptr<Window>> windows;
    std::map<juce::String, WindowGeometry> lastGeometry; // frame when each window was hidden
    std::map<juce::String, std::pair<int, int>> lastPositions; // where each window was when it was hidden
};

} // namespace delta
