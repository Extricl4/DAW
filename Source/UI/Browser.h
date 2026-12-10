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
    juce::String maker (const juce::String&);                         // the maker without "LLC", "Inc." and the like
    juce::String name (const juce::String& name, const juce::String& maker);   // without the maker's name in front
}

// Plugin logos: the icon a plugin's VST3 bundle carries for Windows Explorer (PlugIn.ico), if it has one.
namespace PluginLogos
{
    juce::Image fromIco (const juce::MemoryBlock&);     // the biggest picture in an .ico (PNG or 32/24-bit bitmap)
    juce::Image forPlugin (const juce::String& file);   // remembered; empty when the plugin has none
    void drawMonogram (juce::Graphics&, juce::Rectangle<float>, const juce::String& maker, const juce::String& name);   // the maker's initials on lavender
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
    void setSettings (juce::PropertiesFile&);       // remembers the grouping and the folded groups

    std::function<void (const juce::String& key)> onAdd;              // "ext:<identifier>"
    std::function<void()> onScan;                                     // "Scan for plugins" (shown while there are none)
    static juce::Array<juce::PluginDescription> instrumentList (te::Engine&);
    static bool isBuiltIn (const juce::String& key)       { return key.startsWith ("builtin:"); }   // only the tests use these

private:
    struct Item { juce::String key, name, maker; const char* icon = nullptr; juce::String by, file; };   // maker: the line under the name
    struct Group { juce::String name; std::vector<Item> items; };
    class List;
    te::Engine& engine;
    bool instruments = false;
    DButton fxTab { DButton::Kind::seg, "Effects" }, instTab { DButton::Kind::seg, "Instruments" };
    DButton typeBtn { DButton::Kind::seg, "By type" }, makerBtn { DButton::Kind::seg, "By maker" };   // how the list is grouped
    bool byMaker = false;
    juce::PropertiesFile* settings = nullptr;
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
