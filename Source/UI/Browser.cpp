#include "Browser.h"

namespace
{
    struct BuiltIn { const char* type; const char* name; const char* group; bool instrument; };
    const BuiltIn builtIns[] = {
        { "4bandEq",      "EQ",           "Built-in", false },
        { "compressor",   "Compressor",   "Built-in", false },
        { "reverb",       "Reverb",       "Built-in", false },
        { "delay",        "Delay",        "Built-in", false },
        { "chorus",       "Chorus",       "Built-in", false },
        { "phaser",       "Phaser",       "Built-in", false },
        { "lowpass",      "Filter",       "Built-in", false },
        { "pitchShifter", "Pitch shift",  "Built-in", false },
        { "4osc",         "Synth",        "Built-in", true },
        { "sampler",      "Sampler",      "Built-in", true },
    };
}

Browser::Browser (te::Engine& e) : engine (e)
{
    setOpaque (true);
    for (auto* b : { &fxTab, &instTab })
    {
        addAndMakeVisible (b);
        b->setClickingTogglesState (false);
    }
    fxTab.onClick = [this] { showInstruments (false); };
    instTab.onClick = [this] { showInstruments (true); };
    addAndMakeVisible (search);
    search.setTextToShowWhenEmpty ("Search", Theme::mute);
    search.onTextChange = [this] { refill(); };
    search.setFont (Theme::ui (13.0f));
    addAndMakeVisible (list);
    list.setRowHeight (28);
    list.setColour (juce::ListBox::backgroundColourId, Theme::panel);
    addAndMakeVisible (scan);
    scan.onClick = [this] { if (onScan) onScan(); };
    engine.getPluginManager().knownPluginList.addChangeListener (this);
    showInstruments (false);
}

Browser::~Browser()
{
    engine.getPluginManager().knownPluginList.removeChangeListener (this);
}

void Browser::showInstruments (bool b)
{
    instruments = b;
    fxTab.setToggleState (! b, juce::dontSendNotification);
    instTab.setToggleState (b, juce::dontSendNotification);
    refill();
}

void Browser::refill()
{
    items.clear();
    auto q = search.getText().trim().toLowerCase();
    auto matches = [&] (const juce::String& s) { return q.isEmpty() || s.toLowerCase().contains (q); };

    std::vector<Item> found;
    for (auto& b : builtIns)
        if (b.instrument == instruments && matches (b.name))
            found.push_back ({ juce::String ("builtin:") + b.type, b.name, b.group });

    auto types = engine.getPluginManager().knownPluginList.getTypes();
    std::sort (types.begin(), types.end(), [] (auto& a, auto& b) { return a.manufacturerName.compareIgnoreCase (b.manufacturerName) < 0
                                                                     || (a.manufacturerName == b.manufacturerName && a.name.compareIgnoreCase (b.name) < 0); });
    for (auto& d : types)
        if (d.isInstrument == instruments && (matches (d.name) || matches (d.manufacturerName)))
            found.push_back ({ "ext:" + d.createIdentifierString(), d.name, d.manufacturerName.isEmpty() ? juce::String ("Other") : d.manufacturerName });

    juce::String group;
    for (auto& it : found)
    {
        if (it.group != group)
        {
            group = it.group;
            items.push_back ({ {}, group, group, true });
        }
        items.push_back (it);
    }
    list.updateContent();
    list.repaint();
}

void Browser::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= (int) items.size()) return;
    auto& it = items[(size_t) row];
    if (it.header)
    {
        g.setColour (Theme::dim);
        g.setFont (Theme::ui (10.5f, true));
        g.drawText (it.name.toUpperCase(), 10, 0, w - 20, h, juce::Justification::bottomLeft, true);
        return;
    }
    if (selected)
    {
        g.setColour (Theme::blue.withAlpha (0.25f));
        g.fillRoundedRectangle (juce::Rectangle<float> (4.0f, 1.0f, w - 8.0f, h - 2.0f), 4.0f);
    }
    g.setColour (Theme::text);
    g.setFont (Theme::ui (13.0f));
    g.drawText (it.name, 18, 0, w - 26, h, juce::Justification::centredLeft, true);
}

void Browser::addRow (int row)
{
    if (row >= 0 && row < (int) items.size() && ! items[(size_t) row].header && onAdd)
        onAdd (items[(size_t) row].key);
}

juce::var Browser::getDragSourceDescription (const juce::SparseSet<int>& rows)
{
    if (rows.isEmpty()) return {};
    auto r = rows[0];
    if (r < 0 || r >= (int) items.size() || items[(size_t) r].header) return {};
    return "plugin:" + items[(size_t) r].key;
}

void Browser::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
    g.setColour (Theme::line);
    g.fillRect (0, 0, 1, getHeight());
}

void Browser::resized()
{
    auto r = getLocalBounds().reduced (8).withTrimmedLeft (1);
    auto tabs = r.removeFromTop (28);
    fxTab.setBounds (tabs.removeFromLeft (tabs.getWidth() / 2).reduced (1, 0));
    instTab.setBounds (tabs.reduced (1, 0));
    r.removeFromTop (8);
    search.setBounds (r.removeFromTop (28));
    r.removeFromTop (6);
    scan.setBounds (r.removeFromBottom (28));
    r.removeFromBottom (6);
    list.setBounds (r);
}
