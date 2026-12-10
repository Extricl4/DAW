#pragma once
#include "ViewState.h"
#include "Widgets.h"

// Bar · beat · 16th and time, read straight from the transport every screen frame (text only repaints when it changes).
class PositionDisplay : public juce::Component
{
public:
    explicit PositionDisplay (ViewState&);
    void paint (juce::Graphics&) override;
private:
    ViewState& view;
    juce::VBlankAttachment vblank;
    juce::String bar, beat, sub, time;
    te::TimePosition lastPos;
    void update();
};

class TopBar : public juce::Component, private juce::ChangeListener, private juce::Timer
{
public:
    explicit TopBar (ViewState&);
    ~TopBar() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();

    std::function<void()> onFileMenu, onSettings, onUndo, onRedo, onZoomIn, onZoomOut, onZoomFit, onToggleBrowser, onToggleBottom, onAddTrack;
    juce::TextButton file { "File" }, settings { "Settings" };
private:
    ViewState& view;
    SquareButton undo { {}, SquareButton::Glyph::none }, redo { {}, SquareButton::Glyph::none };
    SquareButton tools[4] { { {}, SquareButton::Glyph::pointer }, { {}, SquareButton::Glyph::pencil },
                            { {}, SquareButton::Glyph::eraser },  { {}, SquareButton::Glyph::scissors } };
    SquareButton snap { {}, SquareButton::Glyph::magnet, Theme::blue }, loop { {}, SquareButton::Glyph::loop, Theme::loop },
                 zoomOut { {}, SquareButton::Glyph::minus }, zoomIn { {}, SquareButton::Glyph::plus }, zoomFit { {}, SquareButton::Glyph::fit },
                 browserBtn { {}, SquareButton::Glyph::panelRight }, bottomBtn { {}, SquareButton::Glyph::panelBottom };
    juce::ComboBox grid;
    PositionDisplay position { view };
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override;                // undo / redo: greyed when there's nothing, tooltip says what
    juce::String lastUndo { "-" }, lastRedo { "-" };
};

// Bottom bar: which audio device is running, at what rate and buffer. Green = your device,
// amber = your device was busy so Windows audio stands in, red = nothing open. Click for options.
class DeviceStatus : public juce::Component, public juce::SettableTooltipClient
{
public:
    void set (int level, const juce::String& name, const juce::String& text, const juce::String& detail, bool warn = false);
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override  { if (onClick) onClick(); }
    std::function<void()> onClick;
private:
    int level = -1;
    bool warn = false;
    juce::String name, text;
};

class BottomBar : public juce::Component, private juce::Timer
{
public:
    explicit BottomBar (ViewState&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();
    void setTab (int);
    void metronomeMenu();                         // right-click the metronome: volume, accent, recording only, count-in

    std::function<void (int)> onTab;              // 0 mixer, 1 chain, 2 piano roll, 3 audio editor
    std::function<void()> onPlay, onRecord;
    DeviceStatus device;
    void refreshDevice();
private:
    ViewState& view;
    juce::TextButton tabs[4] { juce::TextButton ("Mixer"), juce::TextButton ("Chain"), juce::TextButton ("Piano roll"), juce::TextButton ("Editor") };
    SquareButton play { {}, SquareButton::Glyph::play, juce::Colours::white }, record { {}, SquareButton::Glyph::record, Theme::rec },
                 click { {}, SquareButton::Glyph::metronome, juce::Colours::white };
    juce::Label bpm, sig;
    float cpu = 0;
    juce::Rectangle<int> cpuArea;
    int tab = 0;
    void timerCallback() override;
};
