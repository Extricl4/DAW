#pragma once
#include "Widgets.h"

// What kind of plugin something is, for the browser's groups and the icons on chain cards.
namespace PluginKinds
{
    struct Kind { juce::String group; const char* icon; };
    Kind of (const juce::PluginDescription&);
    Kind of (const juce::String& name, const juce::String& maker, const juce::String& category, bool instrument);
    const juce::StringArray& effectGroups();
    const juce::StringArray& instrumentGroups();
}

// The browser down the right (.brow): Effects / Instruments, a search box, then your VST3 plugins in groups.
// Click one to add it to the selected track; drag one onto a track, a lane or the chain.
class Browser : public juce::Component, private juce::ChangeListener
{
public:
    explicit Browser (te::Engine&);
    ~Browser() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void showInstruments (bool);

    std::function<void (const juce::String& key)> onAdd;              // "ext:<identifier>"
    std::function<void()> onScan;                                     // "Scan for plugins" (shown while there are none)
    static juce::Array<juce::PluginDescription> instrumentList (te::Engine&);
    static bool isBuiltIn (const juce::String& key)       { return key.startsWith ("builtin:"); }   // only the tests use these

private:
    struct Item { juce::String key, name, maker; const char* icon = nullptr; };
    struct Group { juce::String name; std::vector<Item> items; };
    class List;
    te::Engine& engine;
    bool instruments = false;
    DButton fxTab { DButton::Kind::seg, "Effects" }, instTab { DButton::Kind::seg, "Instruments" };
    juce::TextEditor search;
    DButton scanBtn { DButton::Kind::btn, "Scan for plugins" };
    int knownTotal = 0;
    std::unique_ptr<List> list;
    juce::Viewport scroller;
    std::vector<Group> groups;
    std::set<juce::String> closed;                // groups you folded ("fx:Delay")

    void refill();
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refill(); }
    void showScanState();
};
