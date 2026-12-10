#pragma once
#include <JuceHeader.h>

namespace te = tracktion;

// Colours and drawing helpers shared by the whole UI (the grey/black look of the design).
namespace Theme
{
    using juce::Colour;
    inline const Colour bg       { 0xff1e1f21 };   // main background
    inline const Colour panel    { 0xff232426 };   // side and bottom panels
    inline const Colour bar      { 0xff262729 };   // top and bottom bars
    inline const Colour ruler    { 0xff1a1b1e };
    inline const Colour lane     { 0xff202123 };
    inline const Colour laneAlt  { 0xff1d1e20 };
    inline const Colour line     { 0xff303235 };
    inline const Colour line2    { 0xff3a3c40 };
    inline const Colour ctl      { 0xff2c2d30 };   // button face
    inline const Colour ctlHi    { 0xff404247 };
    inline const Colour well     { 0xff1b1c1e };
    inline const Colour text     { 0xffe8e9eb };
    inline const Colour soft     { 0xffb9bcc2 };
    inline const Colour dim      { 0xff8b8f96 };
    inline const Colour mute     { 0xff6b6f76 };
    inline const Colour blue     { 0xff4c8dff };
    inline const Colour loop     { 0xff9fd0ff };
    inline const Colour rec      { 0xffe5484d };
    inline const Colour hit      { 0xdde3e8ee };   // hit markers on audio: thin dotted lines
    inline const Colour muteOn   { 0xfff2c94c };
    inline const Colour soloOn   { 0xfff07a72 };
    inline const Colour armOn    { 0xffe2403a };
    inline const Colour monOn    { 0xffffb870 };
    inline const Colour autoOn   { 0xff5fd38d };
    inline const Colour dark     { 0xff151618 };
    inline const Colour clipBody { 0xff2e3135 };
    inline const Colour clipHead { 0xff454950 };
    inline const Colour wave     { 0xffc3cad3 };   // waveforms: one solid colour
    inline const Colour waveSel  { 0xffdfe9f5 };

    juce::Font ui (float size, bool bold = false);
    juce::Font mono (float size, bool bold = false);

    // A message box that never blocks: it opens once the current event is finished, so nothing runs
    // inside a half-done action (JUCE's "async" box without a callback secretly runs a nested loop).
    void notify (const juce::String& title, const juce::String& message, juce::Component* near = nullptr, bool warning = true);

    // A flat square button like the design's M / S / arm / monitor buttons.
    void drawFlatButton (juce::Graphics&, juce::Rectangle<float>, bool on, Colour onColour, bool hover);

    class LookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        LookAndFeel();
        void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool hover, bool down) override;
        void drawButtonText (juce::Graphics&, juce::TextButton&, bool hover, bool down) override;
        juce::Font getTextButtonFont (juce::TextButton&, int h) override   { return ui (juce::jmin (13.0f, h * 0.55f)); }
        void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                               juce::Slider::SliderStyle, juce::Slider&) override;
        void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override;
        void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int w, int h, bool vertical,
                            int thumbStart, int thumbSize, bool over, bool down) override;
        int getDefaultScrollbarWidth() override { return 10; }
        juce::Font getPopupMenuFont() override  { return ui (13.5f); }
        juce::Font getComboBoxFont (juce::ComboBox&) override { return ui (13.0f); }
        juce::Font getLabelFont (juce::Label&) override       { return ui (13.0f); }
        void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
        void drawTextEditorOutline (juce::Graphics&, int w, int h, juce::TextEditor&) override;
        void fillTextEditorBackground (juce::Graphics&, int w, int h, juce::TextEditor&) override;
        void drawAlertBox (juce::Graphics&, juce::AlertWindow&, const juce::Rectangle<int>& textArea, juce::TextLayout&) override;
    };
}
