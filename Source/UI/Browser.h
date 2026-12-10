#pragma once
#include "Theme.h"

// Right-hand panel: effects and instruments (built-in and scanned VST3). Double-click adds to the
// selected track; drag onto a track, a lane or the chain to put it there.
class Browser : public juce::Component,
                private juce::ListBoxModel,
                private juce::ChangeListener
{
public:
    explicit Browser (te::Engine&);
    ~Browser() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void showInstruments (bool);

    std::function<void (const juce::String& key)> onAdd;
    std::function<void()> onScan;

    static bool isBuiltIn (const juce::String& key)       { return key.startsWith ("builtin:"); }

private:
    struct Item { juce::String key, name, group; bool header = false; };
    te::Engine& engine;
    bool instruments = false;
    juce::TextButton fxTab { "Effects" }, instTab { "Instruments" }, scan { "Find plugins..." };
    juce::TextEditor search;
    juce::ListBox list { {}, this };
    std::vector<Item> items;

    void refill();
    int getNumRows() override                              { return (int) items.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { addRow (row); }
    void returnKeyPressed (int row) override               { addRow (row); }
    void addRow (int row);
    juce::var getDragSourceDescription (const juce::SparseSet<int>&) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refill(); }
};
