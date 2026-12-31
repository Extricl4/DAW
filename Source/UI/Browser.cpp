#include "Browser.h"
#include "Dialogs.h"
#include "../Stock/StockPlugins.h"
#include <map>
#include <set>

namespace PluginKinds
{
    const juce::StringArray& effectGroups()
    {
        static juce::StringArray g { "Amp & cab", "Drive", "Dynamics", "EQ & filter", "Delay", "Reverb", "Modulation", "Pitch",
                                     "Stereo", "Mastering", "Meters & tools", "Other" };
        return g;
    }
    const juce::StringArray& instrumentGroups()
    {
        static juce::StringArray g { "Guitar & bass", "Drums", "Keys & piano", "Samplers", "Synths", "Other" };
        return g;
    }

    // A plugin's name as words: split at spaces, punctuation and camelCase ("ValhallaVintageVerb" -> valhalla vintage verb)
    struct Words
    {
        juce::StringArray list;                    // the words, camelCase split too ("MicroShift": micro, shift, and microshift)
        juce::String joined;                       // all of it in lower case, for names like "pro-q" or "phase plant"
        explicit Words (const juce::String& s)
        {
            joined = s.toLowerCase();
            juce::String w, whole;
            auto flush = [&] { if (w.isNotEmpty()) list.addIfNotAlreadyThere (w.toLowerCase()); w.clear(); };
            auto flushWhole = [&] { if (whole.isNotEmpty()) list.addIfNotAlreadyThere (whole.toLowerCase()); whole.clear(); };
            for (int i = 0; i < s.length(); ++i)
            {
                auto c = s[i];
                if (! juce::CharacterFunctions::isLetterOrDigit (c)) { flush(); flushWhole(); continue; }
                if (w.isNotEmpty() && juce::CharacterFunctions::isUpperCase (c) && juce::CharacterFunctions::isLowerCase (w.getLastCharacter()))
                    flush();
                w += juce::String::charToString (c);
                whole += juce::String::charToString (c);
            }
            flush();
            flushWhole();
        }
        // a word in the list: "amp" matches the word amp (or amps); "compress*" matches any word starting with compress;
        // a word with a space or a dash in it is looked for in the whole name
        bool has (std::initializer_list<const char*> words) const
        {
            for (juce::String k : words)
            {
                if (k.containsAnyOf (" -")) { if (joined.contains (k)) return true; continue; }
                const bool prefix = k.endsWithChar ('*');
                if (prefix) k = k.dropLastCharacters (1);
                for (auto& w : list)
                    if (prefix ? w.startsWith (k) : (w == k || w == k + "s"))
                        return true;
            }
            return false;
        }
    };

    Kind of (const juce::String& nameIn, const juce::String& makerIn, const juce::String& categoryIn, bool instrument)
    {
        namespace I = Theme::Icons;
        const Words n (name (nameIn, makerIn)), m (makerIn);       // "FabFilter Pro-C 2" is looked at as "Pro-C 2"
        const auto c = categoryIn.toLowerCase();      // VST3 categories, e.g. "Fx|Dynamics", "Instrument|Synth"
        auto maker = [&] (std::initializer_list<const char*> names) { for (auto* x : names) if (m.joined.contains (x)) return true; return false; };

        if (instrument)
        {
            if (n.has ({ "guitar*", "odin", "fenrir", "shreddage", "strum*", "bass", "basses", "electric", "acoustic" }) || maker ({ "solemn tones", "ample sound" }))
                return { "Guitar & bass", I::guitar };
            if (c.contains ("drum") || n.has ({ "drum*", "superior", "ssd*", "ezdrummer", "getgood", "perc*", "kit", "beat*", "808" }) || maker ({ "toontrack", "xln", "steven slate" }))
                return { "Drums", I::drums };
            if (c.contains ("piano") || n.has ({ "piano*", "keys", "keyscape", "rhodes", "wurli*", "organ*", "ivory", "pianoteq", "grand", "upright", "b3", "clav*", "mellotron" }))
                return { "Keys & piano", I::kb };
            if (c.contains ("sampler") || n.has ({ "kontakt", "sampler*", "sample*", "decent", "halion", "tx16wx", "sforzando", "spitfire", "labs" }))
                return { "Samplers", I::kb };
            if (c.contains ("synth") || n.has ({ "synth*", "serum", "vital", "omnisphere", "massive", "diva", "pigments", "surge", "sylenth*", "phase plant",
                                                   "osc", "4osc", "hive", "zebra*", "repro", "minimoog", "prophet", "juno", "jupiter", "analog", "wavetable" }))
                return { "Synths", I::synth };
            return { "Other", I::kb };
        }

        // amp sims first: they often call themselves "Distortion"
        if (c.contains ("amp") || maker ({ "neural dsp", "stl tones", "bogren", "kuassa", "ml sound lab", "two notes", "mercuriall", "positive grid", "line 6" })
            || n.has ({ "amp", "amplifier*", "cab", "cabinet*", "archetype", "amplitube", "tonex", "helix", "bias", "gojira", "nolly", "plini", "abasi",
                        "petrucci", "fortin", "nameless", "soldano", "mesa", "marshall", "rectifier", "5150", "peavey", "engl", "diezel", "evh",
                        "ir", "impulse*", "torpedo", "vulcan", "guitar rig", "neural amp" }))
            return { "Amp & cab", I::amp };

        // then what the plugin says it is (its VST3 category), when it says something specific
        auto says = [&] (const char* what) { return c.contains (what); };
        if (says ("mastering"))                        return { "Mastering", I::dynamics };
        if (says ("delay"))                            return { "Delay", I::time };
        if (says ("reverb"))                           return { "Reverb", I::space };
        if (says ("pitch"))                            return { "Pitch", I::pitch };
        if (says ("modulation"))                       return { "Modulation", I::modulation };
        if (says ("spatial") || says ("surround"))     return { "Stereo", I::stereo };
        if (says ("eq") || says ("filter"))            return { "EQ & filter", I::filter };
        if (says ("dynamics"))                         return { "Dynamics", I::dynamics };
        if (says ("distortion"))                       return { "Drive", I::drive };
        if (says ("analyzer") || says ("tools") || says ("meter") || says ("restoration"))
                                                       return { "Meters & tools", I::utility };

        // else: what its name says
        if (n.has ({ "ozone", "mastering", "maximizer", "maximiser", "elevate" }))                                   return { "Mastering", I::dynamics };
        if (n.has ({ "eq", "equalizer*", "equaliser*", "filter*", "iris", "pro-q", "sie-q", "pultec", "volcano" }))   return { "EQ & filter", I::filter };
        if (n.has ({ "delay*", "echo*", "timeless", "primaltap", "repeater" }))                                       return { "Delay", I::time };
        if (n.has ({ "pitch*", "harmon*", "transpos*", "whammy", "octave*", "octaver", "sanguis", "coven", "alterboy", "crystallizer", "tune", "autotune", "melodyne" }))
                                                                                                                     return { "Pitch", I::pitch };
        if (n.has ({ "chorus*", "phaser", "flanger", "flange", "tremolo*", "tremolator", "vibrato", "rotary", "rotor", "leslie", "ensemble",
                     "modulat*", "phasemistress", "shifter" }))                                                       return { "Modulation", I::modulation };
        if (n.has ({ "reverb*", "verb", "hall", "room", "plate", "spring", "shimmer", "chamber", "sakura", "supermassive", "cathedral" }))
                                                                                                                     return { "Reverb", I::space };
        if (n.has ({ "stereo", "wide*", "width", "imager", "doubler", "double", "panner", "microshift", "haas", "spread" }))
                                                                                                                     return { "Stereo", I::stereo };
        if (n.has ({ "comp", "compressor*", "compress*", "limiter", "limit*", "gate", "expander", "transient*", "deesser", "de-ess",
                     "clipper", "leveler", "1176", "la2a", "la-2a", "multiband", "pro-c", "pro-l", "pro-mb", "pro-ds", "pro-g" }))
                                                                                                                     return { "Dynamics", I::dynamics };
        if (n.has ({ "drive*", "overdrive", "distort*", "fuzz*", "saturat*", "screamer", "ts808", "ts9", "808", "tube", "crush*",
                     "bitcrush*", "decapitator", "radiator", "saturn", "trash", "klon", "rat", "boost*" }))         return { "Drive", I::drive };
        if (n.has ({ "meter*", "analy*", "tuner", "utility", "gain", "trim", "scope", "spectrum", "loudness", "rx", "denoise*" }))
                                                                                                                     return { "Meters & tools", I::utility };
        if (maker ({ "valhalla" }))                                                                                  return { "Reverb", I::space };
        return { "Other", I::utility };
    }

    Kind of (const juce::PluginDescription& d)  { return of (d.name, d.manufacturerName, d.category, d.isInstrument); }

    juce::String maker (const juce::String& m)
    {
        // "Valhalla DSP, LLC" -> "Valhalla DSP"
        auto s = m.trim();
        for (auto* end : { ", LLC", " LLC", ", Inc.", ", Inc", " Inc.", " Inc", " Ltd.", " Ltd", " GmbH", " AB", " AS", " S.r.l.", " Corp.", " Corporation" })
            if (s.endsWithIgnoreCase (end)) s = s.dropLastCharacters ((int) strlen (end)).trim();
        return s.trimCharactersAtEnd (",. ");
    }

    juce::String name (const juce::String& n, const juce::String& makerName)
    {
        // "FabFilter Pro-Q 3" by FabFilter -> "Pro-Q 3"
        // (only when a real name is left: "TSE 808" stays as it is)
        auto first = maker (makerName).upToFirstOccurrenceOf (" ", false, false);
        if (first.length() >= 3 && n.startsWithIgnoreCase (first + " "))
        {
            auto rest = n.substring (first.length() + 1).trim();
            int letters = 0;
            for (auto c : rest) if (juce::CharacterFunctions::isLetter (c)) ++letters;
            if (letters >= 2) return rest;
        }
        return n.trim();
    }
}

//==============================================================================
namespace PluginColours
{
    namespace
    {
        const juce::uint32 lavender = 0xffc9bdf3;           // Neural DSP
        const juce::uint32 palette[] = {
            0xff4fc1a6,   // teal
            0xffe6a23c,   // amber
            0xffe8685a,   // coral
            0xff5b9cf0,   // blue
            0xff86c35a,   // green
            0xffe57fb8,   // pink
            0xffe3d05a,   // yellow
            0xffef8a3c,   // orange
            0xff4cc9e6,   // sky
            0xffd9576f,   // red
            0xff8fe0b8,   // mint
            0xffb8916a,   // brown
        };
        constexpr int numColours = (int) std::size (palette);
        std::map<juce::String, int> assigned;               // maker (lower case) -> its colour

        bool isNeural (const juce::String& key)             { return key.contains ("neural"); }
        int slotOf (const juce::String& key)
        {
            juce::uint32 h = 2166136261u;                   // FNV-1a: the same on every computer and every run
            for (auto c : key) { h ^= (juce::uint32) c; h *= 16777619u; }
            return (int) (h % (juce::uint32) numColours);
        }
    }

    void assign (const juce::StringArray& makers)
    {
        // every maker gets its own colour (as long as there are colours left): in alphabetical order, each takes its
        // usual colour, or the next free one if another maker already has it
        juce::StringArray keys;
        for (auto& m : makers)
        {
            auto k = m.trim().toLowerCase();
            if (k.isNotEmpty() && ! isNeural (k)) keys.addIfNotAlreadyThere (k);
        }
        keys.sort (true);
        std::map<juce::String, int> next;
        std::vector<bool> taken ((size_t) numColours, false);
        int used = 0;
        for (auto& k : keys)
        {
            int slot = slotOf (k);
            if (used < numColours)
                while (taken[(size_t) slot]) slot = (slot + 1) % numColours;
            taken[(size_t) slot] = true;
            ++used;
            next[k] = slot;
        }
        assigned = std::move (next);
    }

    juce::Colour forMaker (const juce::String& maker)
    {
        auto key = maker.trim().toLowerCase();
        if (isNeural (key))
            return juce::Colour (lavender);
        if (key == "obsidian")
            return juce::Colour (0xffe8dfcc);                // Obsidian's own plugins: the gem's light facet
        if (key.isEmpty())
            return juce::Colour (0xff8a8d92);                // maker unknown: grey
        auto it = assigned.find (key);
        return juce::Colour (palette[it != assigned.end() ? it->second : slotOf (key)]);
    }
}

//==============================================================================
// The scrolling list: group rows (.bcat) and plugin rows (.bitem), painted by hand
class Browser::List : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit List (Browser& b) : owner (b) {}

    struct Row { int group = -1, item = -1; juce::Rectangle<int> r; };
    std::vector<Row> rows;
    std::vector<juce::Rectangle<int>> cards;       // each group's box: its header and its plugins
    juce::String emptyText;

    int layout (int width)
    {
        rows.clear();
        cards.clear();
        // each group in its own bordered box (.bcard): the header, a line, then its plugins
        const int x = 8, w = width - 8 - 12;            // room on the right for the scroll bar
        int y = 6;
        for (int g = 0; g < (int) owner.groups.size(); ++g)
        {
            const int top = y;
            rows.push_back ({ g, -1, { x, y, w, 30 } });
            y += 30;
            if (isOpen (g) && ! owner.groups[(size_t) g].items.empty())
            {
                y += 3;
                for (int i = 0; i < (int) owner.groups[(size_t) g].items.size(); ++i)
                {
                    const bool two = owner.groups[(size_t) g].items[(size_t) i].maker.isNotEmpty();
                    const int h = two ? 38 : 32;
                    rows.push_back ({ g, i, { x + 3, y, w - 6, h } });
                    y += h;
                }
                y += 3;
            }
            cards.push_back ({ x, top, w, y - top });
            y += 8;
        }
        if (owner.groups.empty())
            y += 40;
        return y + 10;
    }

    bool isOpen (int g) const
    {
        return owner.search.getText().trim().isNotEmpty() || owner.closed.count (key (g)) == 0;
    }
    juce::String key (int g) const   { return juce::String (owner.instruments ? "in:" : "fx:") + (owner.byMaker ? "maker:" : "") + owner.groups[(size_t) g].name; }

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
        // the boxes: a lighter body with a clear border, the header on a band of its own
        for (int c = 0; c < (int) cards.size(); ++c)
        {
            auto card = cards[(size_t) c];
            if (! g.clipRegionIntersects (card)) continue;
            auto box = card.toFloat().reduced (0.5f);
            g.setColour (juce::Colour (0xff26282b));
            g.fillRoundedRectangle (box, 7.0f);
            const bool open = card.getHeight() > 30;
            {
                juce::Path band;
                band.addRoundedRectangle (box.getX(), box.getY(), box.getWidth(), 30.0f - 0.5f, 7.0f, 7.0f, true, true, ! open, ! open);
                g.setColour (juce::Colour (0xff2d3034));
                g.fillPath (band);
            }
            if (open)
            {
                g.setColour (juce::Colour (0xff3a3d42));
                g.fillRect (card.getX() + 1, card.getY() + 30, card.getWidth() - 2, 1);
            }
            g.setColour (juce::Colour (0xff42454b));
            g.drawRoundedRectangle (box, 7.0f, 1.0f);
        }
        for (int i = 0; i < (int) rows.size(); ++i)
        {
            auto& row = rows[(size_t) i];
            if (! g.clipRegionIntersects (row.r)) continue;
            auto& grp = owner.groups[(size_t) row.group];
            if (row.item < 0)
            {
                // .bcat: chevron, NAME, count
                auto r = row.r.reduced (10, 0).toFloat();
                auto chev = juce::Rectangle<float> (10.0f, 10.0f).withCentre ({ r.getX() + 5.0f, r.getCentreY() });
                Theme::icon (g, isOpen (row.group) ? Theme::Icons::down : Theme::Icons::chev, chev, Theme::dim, 3.0f);   // turned 90 degrees when open
                g.setColour (Theme::soft);
                g.setFont (Theme::font (10.5f, 700).withExtraKerningFactor (0.06f));
                g.drawText (grp.name.toUpperCase(), r.withTrimmedLeft (16.0f), juce::Justification::centredLeft, false);
                g.setColour (juce::Colour (0xff6f7276));
                g.setFont (Theme::font (10.5f, 500));
                g.drawText (juce::String ((int) grp.items.size()), r, juce::Justification::centredRight, false);
                continue;
            }
            // .bitem: icon box, name, maker; a faint line between plugins
            auto& it = grp.items[(size_t) row.item];
            if (row.item > 0)
            {
                g.setColour (juce::Colour (0xff303236));
                g.fillRect (row.r.getX() + 8, row.r.getY(), row.r.getWidth() - 16, 1);
            }
            if (i == hover)
            {
                g.setColour (juce::Colour (0xff34373c));
                g.fillRoundedRectangle (row.r.toFloat(), 6.0f);
            }
            {
                // the star: gold when it's a favourite; on the row under the mouse, an outline to click
                const bool fav = owner.favourites.count (it.key) > 0;
                if (fav || i == hover)
                {
                    auto sr = starArea (row).toFloat();
                    juce::Path star;
                    star.addStar (sr.getCentre(), 5, 3.2f, 7.4f, 0.0f);
                    const bool onStar = i == hover && starArea (row).contains (getMouseXYRelative());
                    if (fav)
                    {
                        g.setColour (onStar ? juce::Colour (0xfff2d36b) : juce::Colour (0xffe6c03c));
                        g.fillPath (star);
                    }
                    else
                    {
                        g.setColour (onStar ? Theme::soft : juce::Colour (0xff6a6e74));
                        g.strokePath (star, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved));
                    }
                }
            }
            auto r = row.r.withTrimmedLeft (10).withTrimmedRight (8 + 22);
            // a plain square in the maker's colour
            auto box = r.removeFromLeft (26).withSizeKeepingCentre (22, 22).toFloat();
            g.setColour (PluginColours::forMaker (it.by));
            g.fillRoundedRectangle (box, 5.0f);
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

    // the list was filled again: a row under the mouse or held down may now be another plugin (or gone)
    void forget()                                   { hover = pressed = -1; dragging = onStarDown = false; }

    static juce::Rectangle<int> starArea (const Row& row)  { return row.r.withTrimmedRight (6).removeFromRight (22).withSizeKeepingCentre (22, 22); }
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
            setTooltip ({});
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        }
        else
        {
            setTooltip ({});
            setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        }
    }
    void mouseMove (const juce::MouseEvent& e) override
    {
        setHover (rowAt (e.getPosition()));
        if (hover >= 0 && rows[(size_t) hover].item >= 0)
        {
            const bool onStar = starArea (rows[(size_t) hover]).contains (e.getPosition());
            if (onStar) setTooltip ("Favourite");
            setMouseCursor (onStar ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::DraggingHandCursor);
            repaint (starArea (rows[(size_t) hover]).expanded (2));
        }
    }
    void mouseExit (const juce::MouseEvent&) override    { setHover (-1); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        pressed = rowAt (e.getPosition());
        dragging = false;
        onStarDown = pressed >= 0 && rows[(size_t) pressed].item >= 0 && starArea (rows[(size_t) pressed]).contains (e.getPosition());
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (onStarDown || dragging || pressed < 0 || rows[(size_t) pressed].item < 0 || e.getDistanceFromDragStart() < 5) return;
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
            if (owner.settings != nullptr)
            {
                juce::StringArray all;
                for (auto& x : owner.closed) all.add (x);
                owner.settings->setValue ("browserFolded", all.joinIntoString ("\n"));
            }
            owner.resized();
            return;
        }
        auto key = owner.groups[(size_t) row.group].items[(size_t) row.item].key;
        if (onStarDown)
        {
            if (starArea (row).contains (e.getPosition()))
                juce::MessageManager::callAsync ([b = juce::Component::SafePointer<Browser> (&owner), key] { if (b != nullptr) b->toggleFavourite (key); });
            return;                                       // (the list is rebuilt: after this click is done)
        }
        if (owner.onAdd)
            owner.onAdd (key);
    }

private:
    Browser& owner;
    int hover = -1, pressed = -1;
    bool dragging = false, onStarDown = false;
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
    for (auto* b : { &typeBtn, &makerBtn }) addAndMakeVisible (b);
    typeBtn.setTooltip ("By type");
    makerBtn.setTooltip ("By maker");
    auto group = [this] (bool m)
    {
        byMaker = m;
        typeBtn.setPressed (! m);
        makerBtn.setPressed (m);
        if (settings != nullptr) settings->setValue ("browserByMaker", m);
        refill();
    };
    typeBtn.onClick = [group] { group (false); };
    makerBtn.onClick = [group] { group (true); };
    typeBtn.setPressed (true);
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

void Browser::setSettings (juce::PropertiesFile& p)
{
    settings = &p;
    byMaker = p.getBoolValue ("browserByMaker", false);
    typeBtn.setPressed (! byMaker);
    makerBtn.setPressed (byMaker);
    closed.clear();
    for (auto& k : juce::StringArray::fromLines (p.getValue ("browserFolded")))
        if (k.isNotEmpty()) closed.insert (k);
    favourites.clear();
    for (auto& k : juce::StringArray::fromLines (p.getValue ("browserFavourites")))
        if (k.isNotEmpty()) favourites.insert (k);
    refill();
}

void Browser::toggleFavourite (const juce::String& key)
{
    if (favourites.count (key) > 0) favourites.erase (key); else favourites.insert (key);
    if (settings != nullptr)
    {
        juce::StringArray all;
        for (auto& k : favourites) all.add (k);
        settings->setValue ("browserFavourites", all.joinIntoString ("\n"));
    }
    const auto keep = scroller.getViewPositionY();
    refill();
    scroller.setViewPosition (0, keep);                 // the list stays where it was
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
        if (d.isInstrument && (d.pluginFormatName == "VST3" || StockPlugins::isStock (d)))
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

    // every word you type must be somewhere in the plugin's name, maker or group
    auto words = juce::StringArray::fromTokens (q, " ", "");
    words.removeEmptyStrings();
    int total = 0;
    std::set<juce::String> seen;                  // the same plugin twice (a mono and a stereo version, say): once
    std::map<juce::String, std::vector<Item>> byMakerGroups;
    const auto types = engine.getPluginManager().knownPluginList.getTypes();
    {
        // the makers' colours, from every plugin you have (effects and instruments alike, so they match on both tabs)
        juce::StringArray makers;
        for (auto& d : types)
            makers.add (PluginKinds::maker (d.manufacturerName));
        PluginColours::assign (makers);
    }
    for (auto& d : types)
    {
        if (d.isInstrument != instruments || (d.pluginFormatName != "VST3" && ! StockPlugins::isStock (d))) continue;
        auto maker = PluginKinds::maker (d.manufacturerName);
        auto name = PluginKinds::name (d.name, d.manufacturerName);
        if (! seen.insert (name.toLowerCase() + "|" + maker.toLowerCase()).second) continue;
        ++total;
        auto kind = PluginKinds::of (d);
        const auto hay = (name + " " + d.name + " " + kind.group + " " + maker).toLowerCase();
        bool match = true;
        for (auto& w : words) if (! hay.contains (w)) { match = false; break; }
        if (! match) continue;
        Item it { "ext:" + d.createIdentifierString(), name, byMaker ? kind.group : juce::String(), kind.icon, maker, d.fileOrIdentifier };   // no maker names under the plugins
        if (byMaker)
            byMakerGroups[maker.isNotEmpty() ? maker : juce::String ("Unknown maker")].push_back (it);
        else
            groups[(size_t) juce::jmax (0, order.indexOf (kind.group))].items.push_back (it);
    }
    if (byMaker)
    {
        groups.clear();
        for (auto& [m, items] : byMakerGroups) groups.push_back ({ m, items });
        std::sort (groups.begin(), groups.end(), [] (auto& a, auto& b) { return a.name.compareNatural (b.name, false) < 0; });
    }
    groups.erase (std::remove_if (groups.begin(), groups.end(), [] (auto& g) { return g.items.empty(); }), groups.end());
    {
        // the ones you starred, together on top (they stay in their own groups too)
        Group fav { "Favourites", {} };
        for (auto& g : groups)
            for (auto& it : g.items)
                if (favourites.count (it.key) > 0) fav.items.push_back (it);
        if (! fav.items.empty())
            groups.insert (groups.begin(), fav);
    }
    for (auto& g : groups)
        std::sort (g.items.begin(), g.items.end(), [] (auto& a, auto& b) { return a.name.compareNatural (b.name, false) < 0; });

    knownTotal = total;
    list->emptyText = total == 0 ? juce::String (instruments ? "No instruments found" : "No effects found")
                                       + (Dialogs::pluginScanStatus().running ? "\n" + Dialogs::pluginScanStatus().now : juce::String())
                                 : juce::String ("Nothing matches");
    showScanState();
    list->forget();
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
    {
        auto g = r.removeFromTop (22).reduced (12, 0);
        const int tw = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), typeBtn.text) + 12;
        const int mw = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), makerBtn.text) + 12;
        typeBtn.setBounds (g.removeFromLeft (tw));
        g.removeFromLeft (4);
        makerBtn.setBounds (g.removeFromLeft (mw));
    }
    scroller.setBounds (r);
    scanBtn.setBounds (r.getX() + 14, r.getY() + 64, juce::jmin (150, r.getWidth() - 28), 28);
    const int w = r.getWidth() - (scroller.isVerticalScrollBarShown() ? 0 : 0);
    list->setSize (w, juce::jmax (r.getHeight(), list->layout (w)));
}
