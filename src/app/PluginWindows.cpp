#include "PluginWindows.h"

namespace delta
{

class PluginWindowHost::Window final : public juce::DocumentWindow, private juce::Timer
{
public:
    Window(PluginWindowHost& h, const juce::String& t, juce::AudioProcessor& processor)
        : juce::DocumentWindow(t, juce::LookAndFeel::getDefaultLookAndFeel().findColour(
                                      juce::ResizableWindow::backgroundColourId),
                               juce::DocumentWindow::closeButton),
          host(h), token(t)
    {
        juce::AudioProcessorEditor* editor = processor.hasEditor() ? processor.createEditorIfNeeded() : nullptr;
        if (editor == nullptr)
            editor = new juce::GenericAudioProcessorEditor(processor); // plugins without a GUI

        setUsingNativeTitleBar(true);
        setContentOwned(editor, true); // the window owns (and deletes) the editor
        setResizable(editor->isResizable(), false);
    }

    /** User moves are reported once the window has been still for 200 ms. */
    void moved() override
    {
        juce::DocumentWindow::moved();
        startTimer(200);
    }

    void timerCallback() override
    {
        stopTimer();
        if (getX() != reportedX || getY() != reportedY)
            host.emit(token, true, isAlwaysOnTop(), geometryOf(*this));
        reportedX = getX();
        reportedY = getY();
    }

    void markReported() { stopTimer(); reportedX = getX(); reportedY = getY(); }

    void closeButtonPressed() override
    {
        // Deleting ourselves inside our own callback is not safe: defer.
        auto* h = &host;
        auto t = token;
        juce::MessageManager::callAsync([h, t] { h->hide(t); });
    }

private:
    PluginWindowHost& host;
    juce::String token;
    int reportedX = 0, reportedY = 0;
};

void PluginWindowHost::emit(const juce::String& token, bool visible, bool onTop, const WindowGeometry& g)
{
    if (listener)
        listener({ token, visible, onTop, g });
}

WindowGeometry PluginWindowHost::geometryOf(const juce::Component& w)
{
    // A top-level window's bounds are its outer frame (title bar included for the native title bar).
    const auto b = w.getBounds();
    WindowGeometry g;
    g.x = b.getX();
    g.y = b.getY();
    g.width = b.getWidth();
    g.height = b.getHeight();
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* d = displays.getDisplayForRect(b);
    const auto area = d != nullptr ? d->userArea : displays.getPrimaryDisplay() != nullptr
                                                       ? displays.getPrimaryDisplay()->userArea : juce::Rectangle<int>();
    g.screen = { area.getX(), area.getY(), area.getWidth(), area.getHeight() };
    return g;
}

std::optional<WindowGeometry> PluginWindowHost::geometry(const juce::String& token) const
{
    if (auto it = windows.find(token); it != windows.end())
        return geometryOf(*it->second);
    if (auto it = lastGeometry.find(token); it != lastGeometry.end())
        return it->second;
    return std::nullopt;
}

PluginWindowHost::PluginWindowHost() = default;

PluginWindowHost::~PluginWindowHost()
{
    closeAll();
}

juce::Result PluginWindowHost::show(const juce::String& token, juce::AudioProcessor& processor, bool onTop,
                                    std::optional<std::pair<int, int>> topLeft)
{
    JUCE_ASSERT_MESSAGE_THREAD
    bool created = false;
    auto it = windows.find(token);
    if (it == windows.end())
    {
        it = windows.emplace(token, std::make_unique<Window>(*this, token, processor)).first;
        created = true;
    }

    auto& w = *it->second;
    if (topLeft.has_value())
        w.setTopLeftPosition(topLeft->first, topLeft->second);
    else if (created)
        w.centreWithSize(w.getWidth(), w.getHeight());

    w.setAlwaysOnTop(onTop);
    w.setVisible(true);
    w.toFront(true);
    w.markReported();
    emit(token, true, onTop, geometryOf(w));
    return juce::Result::ok();
}

void PluginWindowHost::hide(const juce::String& token)
{
    JUCE_ASSERT_MESSAGE_THREAD
    auto it = windows.find(token);
    if (it == windows.end())
        return;
    const auto g = geometryOf(*it->second);
    const bool onTop = it->second->isAlwaysOnTop();
    lastPositions[token] = { g.x, g.y };
    lastGeometry[token] = g;
    windows.erase(it); // destroys window and editor
    emit(token, false, onTop, g);
}

std::optional<std::pair<int, int>> PluginWindowHost::lastTopLeft(const juce::String& token) const
{
    if (auto it = windows.find(token); it != windows.end())
        return std::make_pair(it->second->getX(), it->second->getY());
    if (auto it = lastPositions.find(token); it != lastPositions.end())
        return it->second;
    return std::nullopt;
}

bool PluginWindowHost::isShown(const juce::String& token) const
{
    return windows.find(token) != windows.end();
}

void PluginWindowHost::closeAll()
{
    for (auto& [token, w] : windows)
        lastPositions[token] = { w->getX(), w->getY() };
    windows.clear();
}

} // namespace delta
