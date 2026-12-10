#pragma once
#include "ViewState.h"
#include "Widgets.h"

// Bar · beat · 16th and time, read straight from the transport every screen frame (text only repaints when it changes).
class PositionDisplay : public juce::Component, public juce::SettableTooltipClient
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
    void setPanels (bool left, bool bottom, bool right);

    std::function<void()> onFileMenu, onSettings, onUndo, onRedo, onZoomIn, onZoomOut, onToggleTracks, onToggleBrowser, onToggleBottom;
    DButton file { DButton::Kind::tbtn, "File" }, settings { DButton::Kind::tbtn, "Settings" };
private:
    ViewState& view;
    DButton undo { DButton::Kind::ib, {}, Theme::Icons::undo }, redo { DButton::Kind::ib, {}, Theme::Icons::redo };
    DButton tools[4] { { DButton::Kind::ibGrp, {}, Theme::Icons::select }, { DButton::Kind::ibGrp, {}, Theme::Icons::pencil },
                       { DButton::Kind::ibGrp, {}, Theme::Icons::eraser }, { DButton::Kind::ibGrp, {}, Theme::Icons::split } };
    DButton snap { DButton::Kind::ibGrp, {}, Theme::Icons::snap }, loop { DButton::Kind::ibLoop, {}, Theme::Icons::loop },
            zoomOut { DButton::Kind::ib, {}, Theme::Icons::zoomOut }, zoomIn { DButton::Kind::ib, {}, Theme::Icons::zoomIn },
            panelTracks { DButton::Kind::ibPanel, "left" }, panelBottom { DButton::Kind::ibPanel, "bottom" }, panelBrowser { DButton::Kind::ibPanel, "right" };
    juce::ComboBox grid;
    PositionDisplay position { view };
    juce::Rectangle<int> toolGrp, snapGrp, loopGrp, gem;
    std::vector<int> seps;
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override;                // undo / redo: greyed when there's nothing
};

// The bottom bar (.foot): the panel tabs at the left, the transport and tempo in the middle, CPU at the right.
class BottomBar : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit BottomBar (ViewState&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();
    void setTab (int);                            // -1: the panel is hidden (no tabs shown)

    std::function<void (int)> onTab;              // 0 mixer, 1 chain, 2 piano roll, 3 editor
    std::function<void()> onPlay, onRecord;
    std::function<void()> onNoAudio;              // the "No audio" sign was clicked
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
private:
    ViewState& view;
    DButton tabs[4] { { DButton::Kind::ftab, "Mixer" }, { DButton::Kind::ftab, "Chain" }, { DButton::Kind::ftab, "Piano roll" }, { DButton::Kind::ftab, "Editor" } };
    DButton play { DButton::Kind::tpPlay }, record { DButton::Kind::tpRec }, click { DButton::Kind::met, {}, Theme::Icons::metro };
    juce::TextEditor bpm, sig;
    float cpu = 0;
    bool noAudio = false;                         // no sound is flowing: the CPU meter becomes a "No audio" sign
    juce::Rectangle<int> cpuArea, transportGrp, metroGrp, bpmLabel;
    std::vector<int> seps;
    int tab = 0;
    void timerCallback() override;
    void commitBpm();
    void commitSig();
};
