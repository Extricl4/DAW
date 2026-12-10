#pragma once
#include "Theme.h"

// Small flat button: M / S / record-arm / monitor / tools. Lit = solid colour with a dark symbol.
class SquareButton : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Glyph { none, dot, speaker, loop, metronome, play, stop, record, pointer, pencil, eraser, scissors, magnet, plus, minus, fit, panelRight, panelBottom, curve, pin, power, popout };

    SquareButton (juce::String t = {}, Glyph g = Glyph::none, juce::Colour on = Theme::ctlHi)
        : text (std::move (t)), glyph (g), onColour (on) { setRepaintsOnMouseActivity (true); }

    juce::String text;
    Glyph glyph;
    juce::Colour onColour;
    bool lit = false;
    std::function<void()> onClick, onRightClick;

    void setLit (bool b)                                       { if (lit != b) { lit = b; repaint(); } }
    void enablementChanged() override                          { setAlpha (isEnabled() ? 1.0f : 0.35f); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) { if (onRightClick) onRightClick(); }
        else if (onClick) onClick();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        Theme::drawFlatButton (g, r, lit, onColour, isMouseOver());
        const auto fg = lit ? (onColour == Theme::ctlHi ? juce::Colours::white : Theme::dark) : Theme::soft;
        g.setColour (fg);
        if (text.isNotEmpty())
        {
            g.setFont (Theme::ui (juce::jmin (12.5f, r.getHeight() * 0.62f), true));
            g.drawText (text, r, juce::Justification::centred, false);
            return;
        }
        drawGlyph (g, r.reduced (r.getHeight() * 0.22f), fg);
    }

    void drawGlyph (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour fg)
    {
        juce::Path p;
        const auto cx = r.getCentreX(), cy = r.getCentreY(), s = juce::jmin (r.getWidth(), r.getHeight());
        juce::PathStrokeType st (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        switch (glyph)
        {
            case Glyph::dot:       g.fillEllipse (juce::Rectangle<float> (s * 0.62f, s * 0.62f).withCentre ({ cx, cy })); return;
            case Glyph::record:    g.setColour (lit ? Theme::dark : Theme::rec); g.fillEllipse (juce::Rectangle<float> (s * 0.66f, s * 0.66f).withCentre ({ cx, cy })); return;
            case Glyph::play:      p.addTriangle (cx - s * 0.32f, cy - s * 0.4f, cx - s * 0.32f, cy + s * 0.4f, cx + s * 0.42f, cy); g.fillPath (p); return;
            case Glyph::stop:      g.fillRect (juce::Rectangle<float> (s * 0.62f, s * 0.62f).withCentre ({ cx, cy })); return;
            case Glyph::plus:      p.startNewSubPath (cx - s * 0.4f, cy); p.lineTo (cx + s * 0.4f, cy); p.startNewSubPath (cx, cy - s * 0.4f); p.lineTo (cx, cy + s * 0.4f); break;
            case Glyph::minus:     p.startNewSubPath (cx - s * 0.4f, cy); p.lineTo (cx + s * 0.4f, cy); break;
            case Glyph::speaker:   p.startNewSubPath (cx - s * 0.45f, cy - s * 0.15f); p.lineTo (cx - s * 0.2f, cy - s * 0.15f); p.lineTo (cx + s * 0.1f, cy - s * 0.42f);
                                   p.lineTo (cx + s * 0.1f, cy + s * 0.42f); p.lineTo (cx - s * 0.2f, cy + s * 0.15f); p.lineTo (cx - s * 0.45f, cy + s * 0.15f); p.closeSubPath();
                                   g.fillPath (p); p.clear(); p.addCentredArc (cx + s * 0.12f, cy, s * 0.3f, s * 0.3f, 0, 0.6f, 2.5f, true); break;
            case Glyph::loop:      p.addCentredArc (cx, cy, s * 0.42f, s * 0.3f, 0, 0.3f, 5.9f, true);
                                   g.strokePath (p, st); p.clear();
                                   p.addTriangle (cx + s * 0.08f, cy - s * 0.46f, cx + s * 0.32f, cy - s * 0.3f, cx + s * 0.06f, cy - s * 0.12f); g.fillPath (p); return;
            case Glyph::metronome: p.startNewSubPath (cx - s * 0.32f, cy + s * 0.45f); p.lineTo (cx - s * 0.12f, cy - s * 0.45f); p.lineTo (cx + s * 0.12f, cy - s * 0.45f);
                                   p.lineTo (cx + s * 0.32f, cy + s * 0.45f); p.closeSubPath(); p.startNewSubPath (cx, cy + s * 0.2f); p.lineTo (cx + s * 0.35f, cy - s * 0.35f); break;
            case Glyph::pointer:   p.startNewSubPath (cx - s * 0.3f, cy - s * 0.45f); p.lineTo (cx - s * 0.3f, cy + s * 0.35f); p.lineTo (cx - s * 0.08f, cy + s * 0.12f);
                                   p.lineTo (cx + s * 0.05f, cy + s * 0.45f); p.lineTo (cx + s * 0.16f, cy + s * 0.4f); p.lineTo (cx + s * 0.03f, cy + s * 0.08f);
                                   p.lineTo (cx + s * 0.32f, cy + s * 0.08f); p.closeSubPath(); break;
            case Glyph::pencil:    p.startNewSubPath (cx - s * 0.4f, cy + s * 0.42f); p.lineTo (cx - s * 0.32f, cy + s * 0.12f); p.lineTo (cx + s * 0.2f, cy - s * 0.4f);
                                   p.lineTo (cx + s * 0.42f, cy - s * 0.18f); p.lineTo (cx - s * 0.1f, cy + s * 0.34f); p.closeSubPath(); break;
            case Glyph::eraser:    p.addRoundedRectangle (cx - s * 0.42f, cy - s * 0.18f, s * 0.84f, s * 0.4f, 2.0f);
                                   p.applyTransform (juce::AffineTransform::rotation (-0.6f, cx, cy)); break;
            case Glyph::scissors:  p.addEllipse (cx - s * 0.45f, cy + s * 0.1f, s * 0.3f, s * 0.3f); p.addEllipse (cx + s * 0.15f, cy + s * 0.1f, s * 0.3f, s * 0.3f);
                                   p.startNewSubPath (cx - s * 0.2f, cy + s * 0.15f); p.lineTo (cx + s * 0.3f, cy - s * 0.45f);
                                   p.startNewSubPath (cx + s * 0.2f, cy + s * 0.15f); p.lineTo (cx - s * 0.3f, cy - s * 0.45f); break;
            case Glyph::magnet:    p.startNewSubPath (cx - s * 0.35f, cy - s * 0.4f); p.lineTo (cx - s * 0.35f, cy + s * 0.05f);
                                   p.addCentredArc (cx, cy + s * 0.05f, s * 0.35f, s * 0.35f, 0, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, false);
                                   p.lineTo (cx + s * 0.35f, cy - s * 0.4f); break;
            case Glyph::fit:       p.addRectangle (cx - s * 0.42f, cy - s * 0.3f, s * 0.84f, s * 0.6f);
                                   p.startNewSubPath (cx - s * 0.25f, cy); p.lineTo (cx + s * 0.25f, cy); break;
            case Glyph::panelRight:
            case Glyph::panelBottom:
            {
                auto box = juce::Rectangle<float> (s * 0.9f, s * 0.75f).withCentre ({ cx, cy });
                g.drawRoundedRectangle (box, 1.5f, 1.4f);
                g.fillRect (glyph == Glyph::panelRight ? box.withLeft (box.getRight() - box.getWidth() * 0.32f) : box.withTop (box.getBottom() - box.getHeight() * 0.38f));
                return;
            }
            case Glyph::curve:     p.startNewSubPath (cx - s * 0.45f, cy + s * 0.3f); p.lineTo (cx - s * 0.1f, cy - s * 0.3f); p.lineTo (cx + s * 0.15f, cy + s * 0.1f); p.lineTo (cx + s * 0.45f, cy - s * 0.35f); break;
            case Glyph::pin:       p.startNewSubPath (cx, cy + s * 0.48f); p.lineTo (cx, cy + s * 0.05f);
                                   p.addRectangle (cx - s * 0.22f, cy - s * 0.45f, s * 0.44f, s * 0.35f); p.startNewSubPath (cx - s * 0.38f, cy + s * 0.05f); p.lineTo (cx + s * 0.38f, cy + s * 0.05f); break;
            case Glyph::power:     p.addCentredArc (cx, cy + s * 0.05f, s * 0.38f, s * 0.38f, 0, 0.7f, juce::MathConstants<float>::twoPi - 0.7f, true);
                                   p.startNewSubPath (cx, cy - s * 0.48f); p.lineTo (cx, cy - s * 0.02f); break;
            case Glyph::popout:    p.addRectangle (cx - s * 0.42f, cy - s * 0.25f, s * 0.62f, s * 0.62f); p.startNewSubPath (cx - s * 0.05f, cy + s * 0.05f);
                                   p.lineTo (cx + s * 0.45f, cy - s * 0.45f); p.startNewSubPath (cx + s * 0.12f, cy - s * 0.45f); p.lineTo (cx + s * 0.45f, cy - s * 0.45f); p.lineTo (cx + s * 0.45f, cy - s * 0.12f); break;
            case Glyph::none:      return;
        }
        g.strokePath (p, st);
    }
};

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

    static float toPos (float dB)                { return dB <= -60.0f ? 0.0f : juce::jlimit (0.0f, 1.0f, std::pow ((dB + 60.0f) / 66.0f, 2.0f)); }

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
    inline void setupVolume (juce::Slider& s, bool vertical)
    {
        s.setSliderStyle (vertical ? juce::Slider::LinearVertical : juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        s.setRange (-60.0, 6.0, 0.01);
        s.setSkewFactorFromMidPoint (-12.0);
        s.setDoubleClickReturnValue (true, 0.0);
        s.setPopupDisplayEnabled (true, true, nullptr);
        s.textFromValueFunction = [] (double v) { return v <= -59.99 ? juce::String ("-inf dB") : juce::String (v, 1) + " dB"; };
    }
    inline void setupPan (juce::Slider& s, bool rotary)
    {
        s.setSliderStyle (rotary ? juce::Slider::RotaryHorizontalVerticalDrag : juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        s.setRange (-1.0, 1.0, 0.01);
        s.setDoubleClickReturnValue (true, 0.0);
        s.setPopupDisplayEnabled (true, true, nullptr);
        s.getProperties().set ("bipolar", true);
        s.textFromValueFunction = [] (double v) { auto p = juce::roundToInt (v * 100); return p == 0 ? juce::String ("C") : (p < 0 ? "L" : "R") + juce::String (std::abs (p)); };
    }
    inline juce::String dbText (float db) { return db <= -59.99f ? juce::String ("-inf") : (db > 0.0f ? "+" : "") + juce::String (db, 1); }
}
