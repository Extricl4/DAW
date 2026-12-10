#include "Browser.h"
#include "Dialogs.h"

namespace PluginKinds
{
    const juce::StringArray& effectGroups()
    {
        static juce::StringArray g { "Amp & cab", "Drive", "Dynamics", "EQ & filter", "Delay", "Reverb", "Modulation", "Pitch", "Stereo", "Utility" };
        return g;
    }
    const juce::StringArray& instrumentGroups()
    {
        static juce::StringArray g { "Keys & samplers", "Synths", "Drums", "Guitar" };
        return g;
    }

    static bool any (const juce::String& s, std::initializer_list<const char*> words)
    {
        for (auto* w : words)
            if (s.contains (w)) return true;
        return false;
    }

    Kind of (const juce::String& nameIn, const juce::String& makerIn, const juce::String& categoryIn, bool instrument)
    {
        namespace I = Theme::Icons;
        const auto n = nameIn.toLowerCase(), m = makerIn.toLowerCase(), c = categoryIn.toLowerCase();
        if (instrument)
        {
            if (any (n, { "guitar", "odin", "fenrir", "shreddage", "strum", "bass" }) || any (m, { "solemn tones", "ample sound" }))
                return { "Guitar", I::guitar };
            if (c.contains ("drum") || any (n, { "drum", "superior", "ssd", "getgood", "perc", "kit", "beat" }) || any (m, { "toontrack", "xln" }))
                return { "Drums", I::drums };
            if (c.contains ("synth") || any (n, { "serum", "vital", "omnisphere", "massive", "diva", "pigments", "synth", "surge", "osc", "phase plant", "sylenth" }))
                return { "Synths", I::synth };
            return { "Keys & samplers", I::kb };
        }
        // amp sims first: they often call themselves "Distortion"
        if (any (n, { "amp", "cab", "archetype", "fortin", "nolly", "gojira", "petrucci", "plini", "abasi", "nameless", "soldano", "mesa",
                      "marshall", "bias fx", "helix", "tonex", "neural amp", "guitar rig", "obsidian", "vulcan", "impulse", "ir loader", "cabinet" })
            || m.contains ("neural dsp") || c.contains ("amp"))
            return { "Amp & cab", I::amp };
        if (c.contains ("delay") || any (n, { "delay", "echo" }))                 return { "Delay", I::time };
        if (c.contains ("reverb") || any (n, { "reverb", "verb", "hall", "room", "plate", "sakura", "shimmer" }))
                                                                                    return { "Reverb", I::space };
        if (c.contains ("pitch") || any (n, { "pitch", "harmon", "transpose", "whammy", "octave", "sanguis", "coven" }))
                                                                                    return { "Pitch", I::pitch };
        if (c.contains ("modulation") || any (n, { "chorus", "phaser", "flanger", "tremolo", "vibrato", "rotary", "ensemble" }))
                                                                                    return { "Modulation", I::modulation };
        if (any (c, { "spatial", "surround" }) || any (n, { "stereo", "wide", "width", "imager", "doubler", "panner" }))
                                                                                    return { "Stereo", I::stereo };
        if (c.contains ("dynamics") || any (n, { "comp", "limit", "gate", "expander", "transient", "de-ess", "deess", "clipper" }))
                                                                                    return { "Dynamics", I::dynamics };
        if (any (c, { "eq", "filter" }) || any (n, { "eq", "filter", "iris" }))    return { "EQ & filter", I::filter };
        if (c.contains ("distortion") || any (n, { "drive", "distort", "fuzz", "saturat", "screamer", "ts9", "ts808", "tube", "crush" }))
                                                                                    return { "Drive", I::drive };
        return { "Utility", I::utility };
    }

    Kind of (const juce::PluginDescription& d)  { return of (d.name, d.manufacturerName, d.category, d.isInstrument); }
}

//==============================================================================
// The scrolling list: group rows (.bcat) and plugin rows (.bitem), painted by hand
class Browser::List : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit List (Browser& b) : owner (b) {}

    struct Row { int group = -1, item = -1; juce::Rectangle<int> r; };
    std::vector<Row> rows;
    juce::String emptyText;

    int layout (int width)
    {
        rows.clear();
        int y = 2;
        for (int g = 0; g < (int) owner.groups.size(); ++g)
        {
            y += 2;
            rows.push_back ({ g, -1, { 6, y, width - 12, 28 } });
            y += 28;
            if (isOpen (g))
                for (int i = 0; i < (int) owner.groups[(size_t) g].items.size(); ++i)
                {
                    const bool two = owner.groups[(size_t) g].items[(size_t) i].maker.isNotEmpty();
                    const int h = two ? 38 : 32;
                    rows.push_back ({ g, i, { 6, y, width - 12, h } });
                    y += h;
                }
        }
        if (owner.groups.empty())
            y += 40;
        return y + 10;
    }

    bool isOpen (int g) const
    {
        return owner.search.getText().trim().isNotEmpty() || owner.closed.count (key (g)) == 0;
    }
    juce::String key (int g) const   { return (owner.instruments ? "in:" : "fx:") + owner.groups[(size_t) g].name; }

    void paint (juce::Graphics& g) override
    {
        if (owner.groups.empty())
        {
            // .empty
            g.setColour (Theme::mute);
            g.setFont (Theme::font (12.0f));
            g.drawFittedText (emptyText, getLocalBounds().withHeight (60).reduced (14, 12), juce::Justification::topLeft, 3);
            return;
        }
        for (int i = 0; i < (int) rows.size(); ++i)
        {
            auto& row = rows[(size_t) i];
            if (! g.clipRegionIntersects (row.r)) continue;
            auto& grp = owner.groups[(size_t) row.group];
            if (row.item < 0)
            {
                // .bcat: chevron, NAME, count
                auto r = row.r.reduced (6, 0).toFloat();
                auto chev = juce::Rectangle<float> (10.0f, 10.0f).withCentre ({ r.getX() + 5.0f, r.getCentreY() });
                Theme::icon (g, isOpen (row.group) ? Theme::Icons::down : Theme::Icons::chev, chev, Theme::dim, 3.0f);   // turned 90 degrees when open
                g.setColour (Theme::dim);
                g.setFont (Theme::font (10.5f, 700).withExtraKerningFactor (0.06f));
                g.drawText (grp.name.toUpperCase(), r.withTrimmedLeft (16.0f), juce::Justification::centredLeft, false);
                g.setColour (juce::Colour (0xff6f7276));
                g.setFont (Theme::font (10.5f, 500));
                g.drawText (juce::String ((int) grp.items.size()), r, juce::Justification::centredRight, false);
                continue;
            }
            // .bitem: icon box, name, maker
            auto& it = grp.items[(size_t) row.item];
            if (i == hover)
            {
                g.setColour (Theme::ctl);
                g.fillRoundedRectangle (row.r.toFloat(), 6.0f);
            }
            auto r = row.r.withTrimmedLeft (10).withTrimmedRight (8);
            auto box = r.removeFromLeft (24).withSizeKeepingCentre (24, 24).toFloat();
            g.setColour (i == hover ? juce::Colour (0xff36383c) : Theme::ctl);
            g.fillRoundedRectangle (box, 6.0f);
            Theme::icon (g, it.icon, box.withSizeKeepingCentre (13.0f, 13.0f), Theme::soft);
            r.removeFromLeft (9);
            if (it.maker.isEmpty())
            {
                g.setColour (Theme::text);
                g.setFont (Theme::font (12.5f));
                g.drawText (it.name, r, juce::Justification::centredLeft, true);
            }
            else
            {
                auto top = r.withHeight (16).withY (r.getCentreY() - 15);
                g.setColour (Theme::text);
                g.setFont (Theme::font (12.5f));
                g.drawText (it.name, top, juce::Justification::centredLeft, true);
                g.setColour (Theme::faint);
                g.setFont (Theme::font (10.5f));
                g.drawText (it.maker, top.translated (0, 17).withHeight (13), juce::Justification::centredLeft, true);
            }
        }
    }

    int rowAt (juce::Point<int> p) const
    {
        for (int i = 0; i < (int) rows.size(); ++i)
            if (rows[(size_t) i].r.contains (p)) return i;
        return -1;
    }
    void setHover (int h)
    {
        if (h == hover) return;
        auto old = hover;
        hover = h;
        for (auto i : { old, hover })
            if (i >= 0 && i < (int) rows.size()) repaint (rows[(size_t) i].r);
        if (h >= 0 && rows[(size_t) h].item >= 0)
        {
            setTooltip (owner.instruments ? "Click to use on the selected instrument track (or make a new one), or drag onto a track"
                                          : "Click to add to the selected track, or drag onto a track");
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        }
        else
        {
            setTooltip ({});
            setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        }
    }
    void mouseMove (const juce::MouseEvent& e) override  { setHover (rowAt (e.getPosition())); }
    void mouseExit (const juce::MouseEvent&) override    { setHover (-1); }
    void mouseDown (const juce::MouseEvent& e) override  { pressed = rowAt (e.getPosition()); dragging = false; }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging || pressed < 0 || rows[(size_t) pressed].item < 0 || e.getDistanceFromDragStart() < 5) return;
        auto& row = rows[(size_t) pressed];
        auto& it = owner.groups[(size_t) row.group].items[(size_t) row.item];
        if (auto* c = juce::DragAndDropContainer::findParentDragContainerFor (this))
        {
            dragging = true;
            juce::Image img (juce::Image::ARGB, row.r.getWidth(), row.r.getHeight(), true);
            {
                juce::Graphics g (img);
                g.setOrigin (-row.r.getPosition());
                auto keep = hover;
                hover = pressed;
                paint (g);
                hover = keep;
            }
            c->startDragging ("plugin:" + it.key, this, juce::ScaledImage (img.convertedToFormat (juce::Image::ARGB)), true);
        }
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (dragging || pressed < 0 || rowAt (e.getPosition()) != pressed) return;
        auto& row = rows[(size_t) pressed];
        if (row.item < 0)
        {
            auto k = key (row.group);
            if (owner.closed.count (k) > 0) owner.closed.erase (k); else owner.closed.insert (k);
            owner.resized();
            return;
        }
        if (owner.onAdd)
            owner.onAdd (owner.groups[(size_t) row.group].items[(size_t) row.item].key);
    }

private:
    Browser& owner;
    int hover = -1, pressed = -1;
    bool dragging = false;
};

//==============================================================================
Browser::Browser (te::Engine& e) : engine (e), list (std::make_unique<List> (*this))
{
    setOpaque (true);
    addAndMakeVisible (fxTab);
    addAndMakeVisible (instTab);
    addAndMakeVisible (search);
    addAndMakeVisible (scroller);
    scroller.setViewedComponent (list.get(), false);
    scroller.setScrollBarsShown (true, false);
    scroller.setScrollBarThickness (8);
    fxTab.onClick = [this] { showInstruments (false); };
    instTab.onClick = [this] { showInstruments (true); };
    Theme::setKind (search, "srch");
    search.setFont (Theme::font (12.0f));
    search.setIndents (8, 6);
    search.onTextChange = [this] { refill(); };
    search.onEscapeKey = [this] { search.clear(); refill(); unfocusAllComponents(); };
    addChildComponent (scanBtn);
    scanBtn.onClick = [this] { if (onScan) onScan(); };
    engine.getPluginManager().knownPluginList.addChangeListener (this);
    Dialogs::pluginScanEvents().addChangeListener (this);
    showInstruments (false);
}

Browser::~Browser()
{
    Dialogs::pluginScanEvents().removeChangeListener (this);
    engine.getPluginManager().knownPluginList.removeChangeListener (this);
}

void Browser::showScanState()
{
    // with nothing found yet: a button to look (or how far the look has got)
    auto st = Dialogs::pluginScanStatus();
    scanBtn.setVisible (knownTotal == 0 && search.getText().trim().isEmpty());
    scanBtn.setEnabled (! st.running);
    scanBtn.text = st.running ? juce::String::fromUTF8 ("Scanning\xe2\x80\xa6 ") + juce::String (st.percent) + "%" : juce::String ("Scan for plugins");
    scanBtn.repaint();
}

juce::Array<juce::PluginDescription> Browser::instrumentList (te::Engine& e)
{
    juce::Array<juce::PluginDescription> out;
    for (auto& d : e.getPluginManager().knownPluginList.getTypes())
        if (d.isInstrument && d.pluginFormatName == "VST3")
            out.add (d);
    std::sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.name.compareNatural (b.name) < 0; });
    return out;
}

void Browser::showInstruments (bool b)
{
    instruments = b;
    fxTab.setPressed (! b);
    instTab.setPressed (b);
    search.setTextToShowWhenEmpty (b ? "Search instruments" : "Search effects", Theme::faint);
    search.repaint();
    refill();
}

void Browser::refill()
{
    groups.clear();
    auto q = search.getText().trim().toLowerCase();
    const auto& order = instruments ? PluginKinds::instrumentGroups() : PluginKinds::effectGroups();
    for (auto& name : order)
        groups.push_back ({ name, {} });

    int total = 0;
    for (auto& d : engine.getPluginManager().knownPluginList.getTypes())
    {
        if (d.isInstrument != instruments || d.pluginFormatName != "VST3") continue;
        ++total;
        auto kind = PluginKinds::of (d);
        if (q.isNotEmpty() && ! (d.name + " " + kind.group + " " + d.manufacturerName).toLowerCase().contains (q)) continue;
        auto idx = order.indexOf (kind.group);
        groups[(size_t) juce::jmax (0, idx)].items.push_back ({ "ext:" + d.createIdentifierString(), d.name, d.manufacturerName, kind.icon });
    }
    groups.erase (std::remove_if (groups.begin(), groups.end(), [] (auto& g) { return g.items.empty(); }), groups.end());
    for (auto& g : groups)
        std::sort (g.items.begin(), g.items.end(), [] (auto& a, auto& b) { return a.name.compareNatural (b.name) < 0; });

    knownTotal = total;
    list->emptyText = total == 0 ? juce::String (instruments ? "No VST3 instruments found yet."
                                                             : "No VST3 effects found yet.")
                                       + (Dialogs::pluginScanStatus().running ? "\n" + Dialogs::pluginScanStatus().now
                                                                              : juce::String (" Your plugin folders are set in Settings > Plugins."))
                                 : juce::String ("Nothing matches.");
    showScanState();
    resized();
    list->repaint();
}

void Browser::paint (juce::Graphics& g)
{
    g.fillAll (Theme::rail);
    g.setColour (Theme::edge);
    g.fillRect (0, 0, 1, getHeight());
    g.setColour (juce::Colour (0xff2c2e31));
    g.fillRect (1, 0, 1, getHeight());

    // .bhead
    auto head = getLocalBounds().withTrimmedLeft (1).removeFromTop (36);
    g.setColour (Theme::ruler);
    g.fillRect (head);
    g.setColour (Theme::rulerLine);
    g.fillRect (head.removeFromBottom (1));
    auto seg = head.reduced (6, 0).withSizeKeepingCentre (head.getWidth() - 12, 28);
    g.setColour (juce::Colour (0xff26272a));
    g.fillRoundedRectangle (seg.toFloat(), 7.0f);
}

void Browser::resized()
{
    auto r = getLocalBounds().withTrimmedLeft (1);
    auto head = r.removeFromTop (36).reduced (6, 0);
    auto seg = head.withSizeKeepingCentre (head.getWidth(), 28).reduced (2);
    fxTab.setBounds (seg.removeFromLeft ((seg.getWidth() - 2) / 2));
    seg.removeFromLeft (2);
    instTab.setBounds (seg);
    search.setBounds (r.removeFromTop (8 + 28 + 4).withTrimmedTop (8).withTrimmedBottom (4).reduced (8, 0));
    scroller.setBounds (r);
    scanBtn.setBounds (r.getX() + 14, r.getY() + 64, juce::jmin (150, r.getWidth() - 28), 28);
    const int w = r.getWidth() - (scroller.isVerticalScrollBarShown() ? 0 : 0);
    list->setSize (w, juce::jmax (r.getHeight(), list->layout (w)));
}
