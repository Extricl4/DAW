#pragma once
#include "../Core/TrackColours.h"
#include <JuceHeader.h>

namespace te = tracktion;

// The look of the design ("Personal DAW UI concepts"): its colours, fonts, icons and controls, value for value.
namespace Theme
{
    using juce::Colour;
    // --- the design's colour tokens (its CSS variables)
    inline const Colour bg     { 0xff1e1f21 };
    inline const Colour bar    { 0xff262729 };
    inline const Colour panel  { 0xff232426 };
    inline const Colour rail   { 0xff212224 };
    inline const Colour rail2  { 0xff242527 };
    inline const Colour ruler  { 0xff1a1b1e };
    inline const Colour well   { 0xff1b1c1e };
    inline const Colour field  { 0xff1a1b1d };
    inline const Colour ctl    { 0xff2c2d30 };
    inline const Colour hi     { 0xff404247 };
    inline const Colour line   { 0xff303235 };
    inline const Colour line2  { 0xff3a3c40 };
    inline const Colour cline  { 0xff45474c };
    inline const Colour edge   { 0xff0b0c0d };
    inline const Colour text   { 0xffe6e7e9 };
    inline const Colour white  { 0xfff2f3f5 };
    inline const Colour soft   { 0xffcfd2d6 };
    inline const Colour dim    { 0xff9b9ea4 };
    inline const Colour mute   { 0xff8a8d93 };
    inline const Colour faint  { 0xff7d8086 };
    inline const Colour dark   { 0xff151618 };
    inline const Colour blue   { 0xff9fd0ff };
    inline const Colour loop   { 0xff9fd0ff };
    inline const Colour sel    { 0xff28394d };
    inline const Colour mOn    { 0xfff2c94c };     // mute
    inline const Colour sOn    { 0xfff07a72 };     // solo (and "danger" text)
    inline const Colour arm    { 0xffe2403a };
    inline const Colour mon    { 0xffffb870 };
    inline const Colour rec    { 0xffe5484d };
    inline const Colour autoC  { 0xff5fd38d };
    inline const Colour hover  { 0xff2f3134 };     // .tbtn:hover / .ib:hover
    inline const Colour popBg  { 0xff2a2b2e };     // pop-up menus
    inline const Colour gridBg { 0xff222428 };     // the arrangement behind the lanes
    inline const Colour barLine  { 0xff5b5f65 };   // grid: bars
    inline const Colour beatLine { 0xff313438 };   // grid: beats
    inline const Colour laneLine { 0xff2d3034 };
    inline const Colour rulerLine { 0xff4a4d52 };
    inline const Colour wave     { 0xffc3cad3 };   // waveforms
    inline const Colour waveSel  { 0xffdfe9f5 };
    inline const Colour waveMid  { 0xff4c525a };
    inline const Colour hit      { 0xdde3e8ee };   // hit markers on audio: thin dotted lines

    // older names still used here and there
    inline const Colour ctlHi = hi, muteOn = mOn, soloOn = sOn, armOn = arm, monOn = mon, autoOn = autoC,
                        clipBody { 0xff2e3135 }, clipHead { 0xff454950 }, lane = rail, laneAlt = rail2;

    // --- fonts: Inter for everything, Roboto Mono for numbers (both built in). Sizes are the design's px.
    juce::Font font (float px, int weight = 400);
    juce::Font mono (float px, int weight = 400);
    inline juce::Font ui (float px, bool bold = false)          { return font (px, bold ? 600 : 400); }
    inline juce::Font mono (float px, bool bold)                { return mono (px, bold ? 600 : 400); }

    // --- icons: the design's SVG paths (a 24 x 24 box, round 2-unit strokes)
    void icon (juce::Graphics&, const char* svgPath, juce::Rectangle<float> box, juce::Colour, float strokeWidth = 2.0f);

    // track colours: ten to pick from (the track header's colour box), or none
    inline const auto& trackColours = TrackColours::list;
    inline bool hasColour (const te::Track& t)       { return t.getColour().getAlpha() > 0; }
    // text that reads well on a coloured background
    inline juce::Colour textOn (juce::Colour c)      { return c.getPerceivedBrightness() > 0.62f ? juce::Colour (0xff17181a) : juce::Colours::white; }
    void iconFill (juce::Graphics&, const char* svgPath, juce::Rectangle<float> box, juce::Colour, float viewBox = 24.0f);
    juce::Path iconPath (const char* svgPath);
    std::unique_ptr<juce::Drawable> iconDrawable (const char* svgPath, juce::Colour, float strokeWidth = 2.0f);

    namespace Icons
    {
        inline constexpr const char* undo = "M9 14L4 9l5-5M4 9h10a6 6 0 0 1 0 12h-2";
        inline constexpr const char* redo = "M15 14l5-5-5-5M20 9H10a6 6 0 0 0 0 12h2";
        inline constexpr const char* snap = "M6 3v8a6 6 0 0 0 12 0V3M6 7h4M14 7h4";
        inline constexpr const char* loop = "M17 2l3 3-3 3M3 11V9a4 4 0 0 1 4-4h13M7 22l-3-3 3-3M21 13v2a4 4 0 0 1-4 4H4";
        inline constexpr const char* zoomOut = "M10.5 17a6.5 6.5 0 1 0 0-13 6.5 6.5 0 0 0 0 13zM20 20l-4.8-4.8M7.5 10.5h6";
        inline constexpr const char* zoomIn = "M10.5 17a6.5 6.5 0 1 0 0-13 6.5 6.5 0 0 0 0 13zM20 20l-4.8-4.8M7.5 10.5h6M10.5 7.5v6";
        inline constexpr const char* monitor = "M4 9v6h4l5 4V5L8 9H4zM16.5 8.5a5 5 0 0 1 0 7";
        inline constexpr const char* send = "M3 12h12M11 7l5 5-5 5M20 6v12";
        inline constexpr const char* x = "M6 6l12 12M18 6L6 18";
        inline constexpr const char* power = "M12 3v8M6.3 6.8a8 8 0 1 0 11.4 0";
        inline constexpr const char* plus = "M12 5v14M5 12h14";
        inline constexpr const char* in = "M3 12h13M12 7l5 5-5 5M20 5v14";
        inline constexpr const char* out = "M4 12h13M13 7l5 5-5 5";
        inline constexpr const char* chev = "M9 6l6 6-6 6";
        inline constexpr const char* down = "M6 9l6 6 6-6";
        inline constexpr const char* check = "M5 12.5l4.5 4.5L19 7.5";
        inline constexpr const char* kb = "M3 6h18v12H3zM8 6v7M12 6v7M16 6v7";
        inline constexpr const char* pin = "M9 4h6l-1 6 3 3H7l3-3zM12 13v7";
        inline constexpr const char* autoLine = "M3 17c3 0 4-10 8-10s4 6 10 6";
        inline constexpr const char* popout = "M7 17L17 7M9 7h8v8";
        inline constexpr const char* popin = "M17 7L7 17M15 17H7V9";
        inline constexpr const char* play = "M6 4l14 8-14 8z";
        inline constexpr const char* metro = "M9 3h6l3 18H6zM12 15l5-9";
        inline constexpr const char* select = "M5 3l14 8-6 1.5L9.5 19z";
        inline constexpr const char* pencil = "M4 20l4-1 11-11-3-3L5 16zM14 6l3 3";
        inline constexpr const char* eraser = "M16 3l5 5-11 11H5v-5zM11 8l5 5";
        inline constexpr const char* split = "M6 9a3 3 0 1 0 0-6 3 3 0 0 0 0 6zM6 21a3 3 0 1 0 0-6 3 3 0 0 0 0 6zM8.1 7.9L20 20M8.1 16.1L20 4";
        inline constexpr const char* edit = "M4 20h4L19 9l-4-4L4 16zM13.5 6.5l4 4";
        inline constexpr const char* duplicate = "M8 8h12v12H8zM16 8V4H4v12h4";
        inline constexpr const char* trash = "M4 7h16M10 11v6M14 11v6M6 7l1 13h10l1-13M9 7V4h6v3";
        // track kinds and plugin kinds
        inline constexpr const char* audio = "M3 12h2M7 8v8M11 5v14M15 8v8M19 11v2";
        inline constexpr const char* inst = "M3 6h18v12H3zM8 6v7M12 6v7M16 6v7";
        inline constexpr const char* fx = "M12 3v4M12 17v4M3 12h4M17 12h4M6.3 6.3l2.8 2.8M14.9 14.9l2.8 2.8M6.3 17.7l2.8-2.8M14.9 9.1l2.8-2.8";
        inline constexpr const char* utility = "M4 18a8 8 0 1 1 16 0M12 18l4-6";
        inline constexpr const char* dynamics = "M4 20l7-7h9M4 4v16h16";
        inline constexpr const char* amp = "M4 7h16v11H4zM8 12.5h.01M12 12.5h.01M16 12.5h.01M8 4l2 3M16 4l-2 3";
        inline constexpr const char* filter = "M3 15c3 0 3-7 6-7s3 9 6 9 3-5 6-5";
        inline constexpr const char* pitch = "M8 18V6l11-2v12M8 18a2.5 2.5 0 1 1-5 0 2.5 2.5 0 0 1 5 0zM19 16a2.5 2.5 0 1 1-5 0 2.5 2.5 0 0 1 5 0z";
        inline constexpr const char* modulation = "M3 12c2-4 4-4 6 0s4 4 6 0 4-4 6 0";
        inline constexpr const char* time = "M5 9v6M10 7v10M15 9v6M20 11v2";
        inline constexpr const char* space = "M12 14a2 2 0 1 0 0-4 2 2 0 0 0 0 4zM12 18a6 6 0 1 0 0-12 6 6 0 0 0 0 12z";
        inline constexpr const char* drive = "M3 17l4-10 4 10 4-10 4 10";
        inline constexpr const char* stereo = "M9 16a4 4 0 1 1 0-8 4 4 0 0 1 0 8zM15 16a4 4 0 1 1 0-8 4 4 0 0 1 0 8z";
        inline constexpr const char* synth = "M3 12c2-4 4-4 6 0s4 4 6 0 4-4 6 0";
        inline constexpr const char* drums = "M4 9c0-2 3.6-3.5 8-3.5S20 7 20 9v6c0 2-3.6 3.5-8 3.5S4 17 4 15zM4 9c0 2 3.6 3.5 8 3.5S20 11 20 9";
        inline constexpr const char* guitar = "M14 4l6 6M17 7l-6.5 6.5M9 12a4 4 0 1 0 3 3l-3-3z";
        // settings sections
        inline constexpr const char* setAudio = "M4 9v6M8 6v12M12 3v18M16 7v10M20 10v4";
        inline constexpr const char* setPlugins = "M9 3v4M15 3v4M6 7h12v5a6 6 0 0 1-12 0zM12 18v3";
        inline constexpr const char* setRecording = "M12 16a4 4 0 1 0 0-8 4 4 0 0 0 0 8zM12 21a9 9 0 1 0 0-18 9 9 0 0 0 0 18z";
        inline constexpr const char* folder = "M3.5 7.5h6l2 2h9v9.5h-17z";
        inline constexpr const char* setGeneral = "M4 21v-7M4 10V3M12 21v-9M12 8V3M20 21v-5M20 12V3M1 14h6M9 8h6M17 16h6";
        inline constexpr const char* setKeys = "M3 6h18v12H3zM7 10h.01M11 10h.01M15 10h.01M7 14h10";
        inline constexpr const char* setUpdates = "M12 3v12M7 10l5 5 5-5M5 21h14";
    }

    // A message box that never blocks: it opens once the current event is finished, so nothing runs
    // inside a half-done action (JUCE's "async" box without a callback secretly runs a nested loop).
    void notify (const juce::String& title, const juce::String& message, juce::Component* near = nullptr, bool warning = true);

    // A flat square button like the design's M / S / arm / monitor buttons (kept for older code).
    void drawFlatButton (juce::Graphics&, juce::Rectangle<float>, bool on, Colour onColour, bool hover);

    // Where a control's look is told: component property "kind" (for selects, text boxes and sliders).
    inline void setKind (juce::Component& c, const char* kind)  { c.getProperties().set ("kind", kind); }
    inline juce::String kindOf (const juce::Component& c)       { return c.getProperties()["kind"].toString(); }

    // Menus, tips and message boxes have round corners, so their windows are see-through outside them. On Windows
    // they're drawn with the software renderer, whose see-through corners are reliable (Direct2D's could show a
    // white or black square in each corner). Call it once per window; it applies whenever the window is shown.
    void keepCornersClear (juce::Component&);

    class LookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        LookAndFeel();
        juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;
        void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool hover, bool down) override;
        void drawButtonText (juce::Graphics&, juce::TextButton&, bool hover, bool down) override;
        juce::Font getTextButtonFont (juce::TextButton&, int) override   { return font (12.0f, 600); }
        void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool hover, bool down) override;
        void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                               juce::Slider::SliderStyle, juce::Slider&) override;
        void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override;
        int getSliderThumbRadius (juce::Slider&) override;
        void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int w, int h, bool vertical,
                            int thumbStart, int thumbSize, bool over, bool down) override;
        int getDefaultScrollbarWidth() override { return 10; }
        bool areScrollbarButtonsVisible() override { return false; }

        // pop-up menus (.pop / .mi / .msep / .pop-t)
        juce::Font getPopupMenuFont() override  { return font (12.5f); }
        void drawPopupMenuBackground (juce::Graphics&, int w, int h) override;
        void drawPopupMenuBackgroundWithOptions (juce::Graphics&, int w, int h, const juce::PopupMenu::Options&) override;
        void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>&, bool isSeparator, bool isActive, bool isHighlighted,
                                bool isTicked, bool hasSubMenu, const juce::String& text, const juce::String& shortcutKeyText,
                                const juce::Drawable* icon, const juce::Colour* textColour) override;
        void drawPopupMenuSectionHeader (juce::Graphics&, const juce::Rectangle<int>&, const juce::String&) override;
        void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardMenuItemHeight, int& w, int& h) override;
        int getPopupMenuBorderSize() override   { return 6; }
        int getMenuWindowFlags() override       { return 0; }
        void preparePopupMenuWindow (juce::Component& w) override       { keepCornersClear (w); }
        // no square shadow windows around anything (they showed as dark squares at round corners)
        std::unique_ptr<juce::DropShadower> createDropShadowerForComponent (juce::Component&) override { return nullptr; }

        // selects (.gsel / .fsel / .ssel)
        juce::Font getComboBoxFont (juce::ComboBox&) override;
        void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
        void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
        juce::PopupMenu::Options getOptionsForComboBoxPopupMenu (juce::ComboBox&, juce::Label&) override;
        juce::Font getLabelFont (juce::Label& l) override     { return l.getFont(); }     // each label keeps the font it was given

        // text boxes (.num / .srch / .einp / .rn)
        void drawTextEditorOutline (juce::Graphics&, int w, int h, juce::TextEditor&) override;
        void fillTextEditorBackground (juce::Graphics&, int w, int h, juce::TextEditor&) override;

        void drawAlertBox (juce::Graphics&, juce::AlertWindow&, const juce::Rectangle<int>& textArea, juce::TextLayout&) override;
        // message boxes: see-through outside their round corners, and no square shadow behind them
        juce::AlertWindow* createAlertWindow (const juce::String& title, const juce::String& message, const juce::String& b1, const juce::String& b2,
                                              const juce::String& b3, juce::MessageBoxIconType icon, int numButtons, juce::Component* associated) override
        {
            auto* w = juce::LookAndFeel_V4::createAlertWindow (title, message, b1, b2, b3, icon, numButtons, associated);
            if (w != nullptr) { w->setOpaque (false); w->setDropShadowEnabled (false); keepCornersClear (*w); }
            return w;
        }
        juce::Font getAlertWindowTitleFont() override   { return font (15.0f, 600); }
        juce::Font getAlertWindowMessageFont() override { return font (12.5f); }
        juce::Font getAlertWindowFont() override        { return font (12.5f); }
        juce::Rectangle<int> getTooltipBounds (const juce::String&, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
        void drawTooltip (juce::Graphics&, const juce::String&, int w, int h) override;
        void drawProgressBar (juce::Graphics&, juce::ProgressBar&, int w, int h, double progress, const juce::String&) override;
        void drawDocumentWindowTitleBar (juce::DocumentWindow&, juce::Graphics&, int w, int h, int titleSpaceX, int titleSpaceW,
                                         const juce::Image* icon, bool drawTitleTextOnLeft) override;
    };

    // the Obsidian gem (the app icon), drawn at any size
    void drawGem (juce::Graphics&, juce::Rectangle<float>);
    juce::Image appIcon();
}
