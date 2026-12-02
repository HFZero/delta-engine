#include "PluginWindows.h"

namespace delta
{

class PluginWindowHost::Window final : public juce::DocumentWindow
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
};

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
    return juce::Result::ok();
}

void PluginWindowHost::hide(const juce::String& token)
{
    JUCE_ASSERT_MESSAGE_THREAD
    auto it = windows.find(token);
    if (it == windows.end())
        return;
    lastPositions[token] = { it->second->getX(), it->second->getY() };
    windows.erase(it); // destroys window and editor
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
