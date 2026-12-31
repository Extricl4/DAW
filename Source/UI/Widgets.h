#pragma once
#include "Theme.h"
#include "../Core/Headroom.h"

// The design's buttons, one class for all of them: which one it is decides its size, colours and states.
//   tbtn   File / Settings           ib     icon button (30 px)        ibGrp  icon button inside a .grp box
//   ibPanel  the three panel toggles  ibLoop loop                      sq     the small square track buttons
//   btn    toolbar button            sbtn   dialog button (pri: light)  open   "Open" on chain cards
//   cbtn   chain card buttons         ftab   bottom-bar tab              tpPlay / tpRec  transport
//   met    metronome                 navi   settings section            seg    browser tab
//   bcat   browser category          lnk    small caps link
class DButton : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Kind { tbtn, ib, ibGrp, ibPanel, ibLoop, sq, btn, sbtn, open, cbtn, ftab, tpPlay, tpRec, met, navi, seg, eseg, bcat, lnk };
    enum class Tone { plain, m, s, arm, mon, au, snd, ch, pw };      // what a pressed .sq (or .cbtn) looks like

    DButton (Kind k, juce::String t = {}, const char* ic = nullptr, Tone tn = Tone::plain)
        : kind (k), tone (tn), text (std::move (t)), iconPath (ic)
    {
        setRepaintsOnMouseActivity (true);
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
    }

    Kind kind;
    Tone tone;
    juce::String text, sub;               // sub: a second line (browser items) or the count (bcat)
    const char* iconPath = nullptr;
    float iconSize = 15.0f, iconStroke = 2.0f;
    bool primary = false;                 // .sbtn data-pri
    bool stereo = false;                  // Tone::ch: two rings instead of one
    std::function<void()> onClick, onRightClick, onDoubleClick;

    void setPressed (bool b)              { if (pressed != b) { pressed = b; repaint(); } }
    bool isPressed() const                { return pressed; }
    void setLit (bool b)                  { setPressed (b); }           // older name
    void enablementChanged() override     { repaint(); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! isEnabled()) return;
        if (e.mods.isPopupMenu()) { if (onRightClick) onRightClick(); return; }
        down = true; repaint();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! down) return;
        down = false; repaint();
        if (isEnabled() && getLocalBounds().contains (e.getPosition()) && ! e.mods.isPopupMenu() && onClick)
            onClick();
    }
    void mouseDoubleClick (const juce::MouseEvent&) override { if (onDoubleClick) onDoubleClick(); }

    void paint (juce::Graphics& g) override;

    // a design pop-up menu: the title row and items with icons (colour: e.g. Theme::sOn for "remove")
    static void addItem (juce::PopupMenu& m, int id, const juce::String& label, const char* ic = nullptr, bool enabled = true,
                         juce::Colour colour = {}, const juce::String& keys = {});

private:
    bool pressed = false, down = false;
};

// A box like the design's .well: a tag (an icon or text such as "L80") and a thin fader (volume, pan).
class WellSlider : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit WellSlider (bool isPan = false) : pan (isPan)
    {
        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setMouseDragSensitivity (300);
        Theme::setKind (slider, "fader");
        addAndMakeVisible (slider);
    }
    juce::Slider slider;
    juce::String tag;                     // shown at the left; empty = the volume icon
    int tagWidth = 30, padLeft = 2, gap = 4, padRight = 6;     // .well; in a mixer strip: 4, 24 wide, 3, 4
    juce::Colour tagColour { 0xffb9bcc2 };
    void setTag (const juce::String& t)   { if (tag != t) { tag = t; repaint(); } }
    void resized() override
    {
        auto r = getLocalBounds().withTrimmedLeft (padLeft + tagWidth + gap).withTrimmedRight (padRight);
        slider.setBounds (r.withSizeKeepingCentre (r.getWidth(), 16));
    }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (Theme::well);
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (Theme::cline);
        g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
        auto t = getLocalBounds().withTrimmedLeft (padLeft).withWidth (tagWidth);
        if (tag.isEmpty() && ! pan)
        {
            // the volume tag: a small rising wedge
            juce::Path w;
            auto c = t.getCentre().toFloat();
            w.addTriangle (c.x - 7.0f, c.y + 4.0f, c.x + 7.0f, c.y + 4.0f, c.x + 7.0f, c.y - 4.0f);
            g.setColour (Theme::mute);
            g.fillPath (w);
        }
        else
        {
            g.setColour (tagColour);
            g.setFont (Theme::mono (9.0f));
            g.drawText (tag, t, juce::Justification::centred, false);
        }
    }
private:
    bool pan;
};

namespace Fmt
{
    // the design's numbers: a real minus sign, "+" for positive, −∞ for silence
    inline juce::String signedNum (double v, int decimals)
    {
        auto s = juce::String (std::abs (v), decimals);
        return (v > 0 && s.getDoubleValue() != 0.0 ? "+" : v < 0 && s.getDoubleValue() != 0.0 ? juce::String::fromUTF8 ("\xe2\x88\x92") : juce::String()) + s;
    }
    inline juce::String db (double v, int decimals)  { return v <= -99.5 ? juce::String::fromUTF8 ("\xe2\x88\x92\xe2\x88\x9e") : signedNum (v, decimals); }
    inline juce::String pan (double p)               { auto n = juce::roundToInt (p * 100); return n == 0 ? juce::String ("C") : (n < 0 ? "L" : "R") + juce::String (std::abs (n)); }
}

// A soft shadow under a rounded box, blurred once and kept as a picture (blurring it on every repaint is slow).
struct CachedShadow
{
    juce::Image image;
    juce::Rectangle<int> forBox;
    juce::Point<int> origin;
    void draw (juce::Graphics& g, juce::Rectangle<int> box, float corner, juce::Colour colour, int radius, juce::Point<int> offset)
    {
        if (box.isEmpty()) return;
        if (box.getWidth() != forBox.getWidth() || box.getHeight() != forBox.getHeight() || image.isNull())
        {
            forBox = box;
            const int pad = radius + 2;
            image = juce::Image (juce::Image::ARGB, box.getWidth() + 2 * pad + std::abs (offset.x), box.getHeight() + 2 * pad + std::abs (offset.y), true);
            juce::Graphics ig (image);
            juce::Path p;
            p.addRoundedRectangle ((float) pad + juce::jmax (0, -offset.x), (float) pad + juce::jmax (0, -offset.y), (float) box.getWidth(), (float) box.getHeight(), corner);
            juce::DropShadow (colour, radius, offset).drawForPath (ig, p);
            origin = { -pad - juce::jmax (0, -offset.x), -pad - juce::jmax (0, -offset.y) };
        }
        g.drawImageAt (image, box.getX() + origin.x, box.getY() + origin.y);
    }
};

// The design's .pop: a box floating over the window at the mouse. A click anywhere else, or Escape, closes it.
// Unlike a menu it can hold anything (a search box, check boxes, fields) and stays open while you use it.
class Pop : public juce::Component
{
public:
    static inline juce::Component::SafePointer<juce::Component> host;      // the main window's content (set once)
    static inline juce::Component::SafePointer<Pop> current;

    // shows `content` (its size decides the box's) under the title; returns nullptr if there's no window
    static Pop* show (std::unique_ptr<juce::Component> content, const juce::String& title, juce::Point<int> screenPos = juce::Desktop::getMousePosition());
    static void close()                                     { if (current != nullptr) current->dismiss(); }
    void dismiss();
    std::function<void()> onClose;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void parentSizeChanged() override                       { dismiss(); }
    bool hitTest (int x, int y) override                    { return getLocalBounds().reduced (margin).contains (x, y); }

private:
    static constexpr int margin = 40;                       // room for the shadow
    Pop()                                                   { setOpaque (false); }
    struct Catcher;
    juce::Component::SafePointer<juce::Component> catcher;  // the layer behind it: a click there closes it
    std::unique_ptr<juce::Component> body;
    juce::String title;
    bool closing = false;
    CachedShadow shadow;
};

// .ck: a row with a check box, for lists you tick things in (sends, inputs)
class CheckRow : public juce::Component
{
public:
    CheckRow (juce::String n, bool on) : name (std::move (n)), checked (on)  { setRepaintsOnMouseActivity (true); }
    juce::String name;
    bool checked;
    std::function<void (bool)> onToggle;
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! getLocalBounds().contains (e.getPosition())) return;
        checked = ! checked;
        repaint();
        if (auto toggled = onToggle) toggled (checked);      // (a copy: what it does may rebuild the list this row is in)
    }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        if (isMouseOver()) { g.setColour (juce::Colour (0xff222325)); g.fillRoundedRectangle (r, 5.0f); }
        auto box = juce::Rectangle<float> (6.0f, r.getCentreY() - 8.0f, 16.0f, 16.0f);
        if (checked)
        {
            g.setColour (Theme::text);
            g.fillRoundedRectangle (box, 4.0f);
            Theme::icon (g, Theme::Icons::check, box.withSizeKeepingCentre (11.0f, 11.0f), Theme::dark, 3.4f);
        }
        else
        {
            g.setColour (juce::Colour (0xff55585e));
            g.drawRoundedRectangle (box.reduced (0.75f), 4.0f, 1.5f);
        }
        g.setColour (checked ? Theme::text : Theme::faint);
        g.setFont (Theme::font (12.5f));
        g.drawText (name, r.withTrimmedLeft (32.0f).withTrimmedRight (6.0f), juce::Justification::centredLeft, true);
    }
};

// The design's big menu row (.mi.big): an icon in a rounded box, a name, maybe a second line; ticked = chosen.
class BigMenuItem : public juce::PopupMenu::CustomComponent
{
public:
    BigMenuItem (const char* ic, juce::String n, juce::String s = {}, bool tick = false)
        : juce::PopupMenu::CustomComponent (true), iconPath (ic), name (std::move (n)), sub (std::move (s)), ticked (tick) {}
    void getIdealSize (int& w, int& h) override
    {
        w = juce::jmax (188, juce::GlyphArrangement::getStringWidthInt (Theme::font (12.5f, 500), name) + 80);
        h = 38;
    }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        if (ticked)              { g.setColour (juce::Colour (0xff36383c)); g.fillRoundedRectangle (r, 6.0f); }
        if (isItemHighlighted()) { g.setColour (Theme::line2); g.fillRoundedRectangle (r, 6.0f); }
        auto box = juce::Rectangle<float> (8.0f, r.getCentreY() - 14.0f, 28.0f, 28.0f);
        g.setColour (juce::Colour (0xff36383c));
        g.fillRoundedRectangle (box, 7.0f);
        if (iconPath != nullptr) Theme::icon (g, iconPath, box.withSizeKeepingCentre (15.0f, 15.0f), Theme::text);
        auto t = r.withTrimmedLeft (46.0f).withTrimmedRight (ticked ? 28.0f : 8.0f);
        g.setColour (Theme::text);
        g.setFont (Theme::font (12.5f, 500));
        if (sub.isEmpty())
            g.drawText (name, t, juce::Justification::centredLeft, true);
        else
        {
            g.drawText (name, t.withTrimmedBottom (t.getHeight() * 0.5f - 1.0f), juce::Justification::bottomLeft, true);
            g.setColour (Theme::mute);
            g.setFont (Theme::font (11.0f));
            g.drawText (sub, t.withTrimmedTop (t.getHeight() * 0.5f + 1.0f), juce::Justification::topLeft, true);
        }
        if (ticked)
            Theme::icon (g, Theme::Icons::check, juce::Rectangle<float> (14.0f, 14.0f).withCentre ({ r.getRight() - 16.0f, r.getCentreY() }), Theme::text, 2.6f);
    }
    static void add (juce::PopupMenu& m, int id, const char* ic, const juce::String& n, const juce::String& s = {}, bool tick = false)
    {
        juce::PopupMenu::Item it (n);
        it.itemID = id;
        it.customComponent = new BigMenuItem (ic, n, s, tick);
        m.addItem (std::move (it));
    }
private:
    const char* iconPath;
    juce::String name, sub;
    bool ticked;
};

// .sw: a small on/off switch
class DSwitch : public juce::Component
{
public:
    bool on = false;
    std::function<void()> onChange;
    void setOn (bool b)                   { if (on != b) { on = b; repaint(); } }
    void mouseUp (const juce::MouseEvent& e) override { if (getLocalBounds().contains (e.getPosition())) { on = ! on; repaint(); if (onChange) onChange(); } }
    void paint (juce::Graphics& g) override
    {
        auto r = juce::Rectangle<float> (32.0f, 18.0f).withCentre (getLocalBounds().toFloat().getCentre());
        g.setColour (on ? Theme::text : Theme::line2);
        g.fillRoundedRectangle (r, 9.0f);
        g.setColour (on ? Theme::dark : Theme::dim);
        g.fillEllipse (juce::Rectangle<float> (14.0f, 14.0f).withCentre ({ on ? r.getRight() - 9.0f : r.getX() + 9.0f, r.getCentreY() }));
    }
};

// the design's .vsep: a 1 px divider in the bars
inline void paintSep (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour c = juce::Colour (0xff36383c))
{
    g.setColour (c);
    g.fillRect (r.withSizeKeepingCentre (1, 18));
}

// .grp: the rounded box behind a group of buttons
inline void paintGroup (juce::Graphics& g, juce::Rectangle<int> r, float radius = 7.0f, juce::Colour c = Theme::bg)
{
    g.setColour (c);
    g.fillRoundedRectangle (r.toFloat(), radius);
}

// Watches one level measurer and turns its readings into a smoothly falling meter.
struct LevelWatcher
{
    ~LevelWatcher()                              { detach(); }

    // a track's meter plugin: kept alive while we listen to it, so it can never vanish under us
    void attach (te::LevelMeterPlugin& p)
    {
        if (&p.measurer == measurer) return;
        detach();
        owner = &p;
        measurer = &p.measurer;
        measurer->addClient (client);
    }
    // a measurer owned by something else (the master output): the caller must forget() it before it goes
    void attach (te::LevelMeasurer* m)
    {
        if (m == measurer) return;
        detach();
        measurer = m;
        if (measurer != nullptr) measurer->addClient (client);
    }
    void detach()                                { if (measurer != nullptr) measurer->removeClient (client); measurer = nullptr; owner = nullptr; }
    void forget()                                { measurer = nullptr; owner = nullptr; client.reset(); }    // its measurer is already gone

    // returns true when the shown level changed enough to repaint
    bool update()
    {
        bool moved = false;
        for (int ch = 0; ch < 2; ++ch)
        {
            float in = measurer != nullptr ? client.getAndClearAudioLevel (ch).dB : -100.0f;
            float next = juce::jmax (in, level[ch] - 1.4f);          // fast attack, smooth fall
            if (next < -60.0f) next = -100.0f;
            if (std::abs (next - level[ch]) > 0.05f) moved = true;
            level[ch] = next;
            if (next > peak[ch]) { peak[ch] = next; peakHold[ch] = 40; moved = true; }
            else if (--peakHold[ch] < 0 && peak[ch] > -100.0f) { peak[ch] = juce::jmax (-100.0f, peak[ch] - 0.8f); moved = true; }
        }
        return moved;
    }

    // the same scale as the faders next to it (0 dB three quarters of the way up)
    static float toPos (float dB)                { return dB <= -60.0f ? 0.0f : Headroom::posFromDb (dB); }

    // vertical meter; two bars side by side
    void draw (juce::Graphics& g, juce::Rectangle<float> r, bool vertical = true) const
    {
        g.setColour (Theme::dark);
        g.fillRect (r);
        for (int ch = 0; ch < 2; ++ch)
        {
            auto bar = vertical ? r.withWidth (r.getWidth() * 0.5f - 0.5f).withX (r.getX() + ch * r.getWidth() * 0.5f + (ch ? 0.5f : 0.0f))
                                : r.withHeight (r.getHeight() * 0.5f - 0.5f).withY (r.getY() + ch * r.getHeight() * 0.5f + (ch ? 0.5f : 0.0f));
            auto p = toPos (level[ch]);
            g.setColour (level[ch] > 0.0f ? Theme::rec : juce::Colour (0xffc9ccd1));
            if (vertical) g.fillRect (bar.withTop (bar.getBottom() - bar.getHeight() * p));
            else          g.fillRect (bar.withWidth (bar.getWidth() * p));
            if (peak[ch] > -60.0f)
            {
                auto pp = toPos (peak[ch]);
                g.setColour (peak[ch] > 0.0f ? Theme::rec : Theme::text);
                if (vertical) g.fillRect (bar.withTop (bar.getBottom() - bar.getHeight() * pp).withHeight (1.5f));
                else          g.fillRect (bar.withX (bar.getX() + bar.getWidth() * pp - 1.5f).withWidth (1.5f));
            }
        }
    }

    te::Plugin::Ptr owner;
    te::LevelMeasurer* measurer = nullptr;
    te::LevelMeasurer::Client client;
    float level[2] { -100.0f, -100.0f }, peak[2] { -100.0f, -100.0f };
    int peakHold[2] { 0, 0 };
};

// The input a record-armed track listens to, metered so you can set the gain before recording.
// Input devices are rebuilt whenever the audio device changes, so the one we listen to is checked
// against the live list every time before it's touched.
struct InputLevelWatcher
{
    explicit InputLevelWatcher (te::DeviceManager& d) : dm (d) {}
    ~InputLevelWatcher()                        { if (device != nullptr && ! isLive (device)) meter.forget(); }

    // `wanted`: the armed input right now (nullptr = not armed). Returns true when the meter should repaint.
    bool update (te::InputDevice* wanted)
    {
        if (device != nullptr && ! isLive (device)) { meter.forget(); device = nullptr; }
        if (wanted != device)
        {
            meter.detach();
            device = wanted;
            if (device != nullptr) meter.attach (&device->levelMeasurer);
            return true;
        }
        return device != nullptr && meter.update();
    }
    bool active() const                         { return device != nullptr; }

    LevelWatcher meter;

private:
    te::DeviceManager& dm;
    te::InputDevice* device = nullptr;
    bool isLive (te::InputDevice* d) const
    {
        for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
            if (dm.getWaveInDevice (i) == d) return true;
        for (auto& m : dm.getMidiInDevices())
            if (m.get() == d) return true;
        return false;
    }
};

// Fader / pan helpers shared by the track headers and the mixer.
namespace Faders
{
    // the value is in dB (-100 = silent, up to +12); the travel follows a desk's fader scale (Headroom.h)
    inline void setVolumeRange (juce::Slider& s)
    {
        s.setNormalisableRange ({ (double) Headroom::silent, (double) Headroom::topDb,
                                  [] (double, double, double p) { return (double) Headroom::dbFromPos ((float) p); },
                                  [] (double, double, double v) { return (double) Headroom::posFromDb ((float) v); },
                                  [] (double, double, double v) { return v <= -99.0 ? -100.0 : juce::jlimit (-100.0, 12.0, std::round (v * 100.0) / 100.0); } });
        s.setDoubleClickReturnValue (true, 0.0);
        s.textFromValueFunction = [] (double v) { return v <= -99.0 ? juce::String ("-inf dB") : juce::String (v, 1) + " dB"; };
    }
    inline void setupVolume (juce::Slider& s, bool vertical)
    {
        s.setSliderStyle (vertical ? juce::Slider::LinearVertical : juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        setVolumeRange (s);
    }
    inline void setupPan (juce::Slider& s, bool rotary)
    {
        s.setSliderStyle (rotary ? juce::Slider::RotaryHorizontalVerticalDrag : juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        s.setRange (-1.0, 1.0, 0.01);
        s.setDoubleClickReturnValue (true, 0.0);
        s.getProperties().set ("bipolar", true);
        s.textFromValueFunction = [] (double v) { auto p = juce::roundToInt (v * 100); return p == 0 ? juce::String ("C") : (p < 0 ? "L" : "R") + juce::String (std::abs (p)); };
    }
    inline juce::String dbText (float db) { return db <= -99.0f ? juce::String ("-inf") : (db > 0.0f ? "+" : "") + juce::String (db, 1); }
}
