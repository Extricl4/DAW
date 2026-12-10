#pragma once
#include "Theme.h"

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

// A floating window showing one plugin. The title is just the plugin's name; a slim bar on top has
// the latency, bypass and "stay on top".
class PluginWindow : public juce::DocumentWindow, private juce::Timer
{
public:
    explicit PluginWindow (te::Plugin&);
    ~PluginWindow() override;
    void closeButtonPressed() override              { plugin.windowState->closeWindowExplicitly(); }
    void moved() override;
    void recreateEditor();
    bool hasEditor() const                          { return editor != nullptr; }
private:
    struct Content : public juce::Component
    {
        explicit Content (PluginWindow& w) : owner (w) {}
        void paint (juce::Graphics&) override;
        void resized() override;
        void childBoundsChanged (juce::Component*) override;
        PluginWindow& owner;
        static constexpr int barH = 30;
    };
    te::Plugin& plugin;
    std::unique_ptr<te::Plugin::EditorComponent> editor;
    Content content { *this };
    juce::TextButton power { "On" }, pin { "Pin" };
    juce::String latency;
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
    // the engine's warnings ("can't record...") open after the engine has finished what it was doing, never inside it
    void showWarningAlert (const juce::String& title, const juce::String& message) override   { Theme::notify (title, message); }
    void showWarningMessage (const juce::String& message) override                            { Theme::notify (APP_NAME, message); }
};
