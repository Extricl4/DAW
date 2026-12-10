#pragma once
#include "Theme.h"
#include "Widgets.h"

// Knobs for the built-in effects, which have no screen of their own.
class GenericPluginEditor : public te::Plugin::EditorComponent, private juce::Timer
{
public:
    explicit GenericPluginEditor (te::Plugin&);
    bool allowWindowResizing() override                          { return false; }
    juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    struct Knob { te::AutomatableParameter::Ptr param; std::unique_ptr<juce::Slider> slider; };
    struct Inner : public juce::Component { GenericPluginEditor* owner = nullptr; void paint (juce::Graphics&) override; };
    te::Plugin::Ptr plugin;
    std::vector<Knob> knobs;
    juce::Viewport viewport;              // big plugins (the synth has many settings) scroll inside a sensible window
    Inner inner;
    void timerCallback() override;
};

// A floating window showing one plugin (.pwin): a 34 px title bar with the plugin's icon and name, its CPU and
// latency, on / off, keep on top and close; the plugin's own screen below.
class PluginWindow : public juce::DocumentWindow, private juce::Timer
{
public:
    explicit PluginWindow (te::Plugin&);
    ~PluginWindow() override;
    void closeButtonPressed() override              { plugin.windowState->closeWindowExplicitly(); }
    void moved() override;
    // the song's main keys (space to play, undo, save) still work while a plugin window is in front, unless the
    // plugin's own screen takes them
    static inline std::function<bool (const juce::KeyPress&)> songKeys;
    bool keyPressed (const juce::KeyPress& k) override
    {
        const auto cmd = k.getModifiers().isCommandDown();
        const auto code = (int) juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) k.getKeyCode());
        if (songKeys && (k == juce::KeyPress::spaceKey || k.getKeyCode() == juce::KeyPress::numberPad0
                         || (cmd && (code == 'Z' || code == 'Y' || code == 'S'))))
        {
            // afterwards, not from inside this window: an undo can remove this very plugin, and its window with it
            juce::MessageManager::callAsync ([k] { if (songKeys) songKeys (k); });
            return true;
        }
        return juce::DocumentWindow::keyPressed (k);
    }
    void recreateEditor();
    bool hasEditor() const                          { return editor != nullptr; }
private:
    struct Content : public juce::Component
    {
        explicit Content (PluginWindow& w) : owner (w) {}
        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;
        void childBoundsChanged (juce::Component*) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        PluginWindow& owner;
        juce::ComponentDragger dragger;
        static constexpr int barH = 34;
    };
    te::Plugin& plugin;
    std::unique_ptr<te::Plugin::EditorComponent> editor;
    Content content { *this };
    juce::TooltipWindow tips { &content, 700 };     // the title bar buttons' tips
    DButton power { DButton::Kind::ib, {}, Theme::Icons::power }, pin { DButton::Kind::ib, {}, Theme::Icons::pin },
            close { DButton::Kind::ib, {}, Theme::Icons::x };
    juce::String info;
    const char* icon = Theme::Icons::utility;
    bool front = false;
    void activeWindowStatusChanged() override       { front = isActiveWindow(); content.repaint(); }
    bool storeBounds = false;
    void timerCallback() override;
};

// The window shown while exporting or freezing. Cancel asks the job to stop; the window stays until it has.
class TaskProgressWindow : public juce::DocumentWindow
{
public:
    TaskProgressWindow (const juce::String& title, double& progress);
    void closeButtonPressed() override              { cancel.triggerClick(); }
    std::function<void()> onCancel;
private:
    struct Content : public juce::Component { void paint (juce::Graphics& g) override { g.fillAll (Theme::panel); } void resized() override; };
    Content content;
    juce::ProgressBar bar;
    juce::TextButton cancel { "Cancel" };
};

// Tells the engine how to open plugin windows.
class AppUIBehaviour : public te::UIBehaviour
{
public:
    std::unique_ptr<juce::Component> createPluginWindow (te::PluginWindowState&) override;
    void recreatePluginWindowContentAsync (te::Plugin&) override;
    std::function<te::Edit*()> currentEdit;
    te::Edit* getCurrentlyFocusedEdit() override    { return currentEdit ? currentEdit() : nullptr; }
    te::Edit* getLastFocusedEdit() override         { return getCurrentlyFocusedEdit(); }
    void runTaskWithProgressBar (te::ThreadPoolJobWithProgress&) override;     // exports, freezing: runs the job with a progress window
    // while set, jobs report their progress here (the export dialog's own bar) instead of opening a window
    static inline std::function<void (double)> progressSink;
    static inline bool rendering = false;            // a render is running (the app waits for it inside this call)
    // the engine's warnings ("can't record...") open after the engine has finished what it was doing, never inside it
    void showWarningAlert (const juce::String& title, const juce::String& message) override   { Theme::notify (title, message); }
    void showWarningMessage (const juce::String& message) override                            { Theme::notify (APP_NAME, message); }
};
