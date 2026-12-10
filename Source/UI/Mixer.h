#pragma once
#include "ViewState.h"
#include "Widgets.h"

class MixerStrip : public juce::Component
{
public:
    MixerStrip (ViewState&, te::AudioTrack*);     // nullptr = master
    ~MixerStrip() override;
    void contextChanged();                         // the engine rebuilt its playback state: the master meter must let go
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void refresh();
    void tick();

    te::AudioTrack::Ptr track;
    std::function<void (const juce::MouseEvent&, te::AudioTrack&)> onMenu;
private:
    ViewState& view;
    SquareButton mute { "M", SquareButton::Glyph::none, Theme::muteOn }, solo { "S", SquareButton::Glyph::none, Theme::soloOn },
                 arm { {}, SquareButton::Glyph::dot, Theme::armOn }, mon { {}, SquareButton::Glyph::speaker, Theme::monOn };
    juce::Slider fader, pan;
    juce::OwnedArray<juce::Slider> sends;          // one knob per FX track
    juce::Array<int> sendBuses;
    juce::StringArray sendNames;
    LevelWatcher meter;
    InputLevelWatcher input { view.session.engine.getDeviceManager() };   // armed: the meter shows the input
    te::EditPlaybackContext* masterCtx = nullptr;  // the master meter listens to the output of this
    juce::Rectangle<int> meterArea, dbArea, nameArea;
    void buildSends();
    te::VolumeAndPanPlugin* vol() const;
};

class MixerPanel : public juce::Component,
                   private juce::ValueTree::Listener,
                   private juce::AsyncUpdater,
                   private juce::Timer,
                   private te::TransportControl::Listener
{
public:
    explicit MixerPanel (ViewState&);
    ~MixerPanel() override;
    void editChanged();
    void releaseEdit();                            // the project is about to close: let go of everything in it
    void resized() override;
    void paint (juce::Graphics& g) override        { g.fillAll (Theme::panel); }
    void visibilityChanged() override              { if (isVisible()) startTimerHz (30); else stopTimer(); }
    std::function<void (const juce::MouseEvent&, te::AudioTrack&)> onMenu;
private:
    ViewState& view;
    juce::Viewport viewport;
    juce::Component content;
    juce::OwnedArray<MixerStrip> strips;
    std::unique_ptr<MixerStrip> master;
    juce::ValueTree watched;
    te::TransportControl* transport = nullptr;
    void rebuild();
    void handleAsyncUpdate() override              { rebuild(); }
    void timerCallback() override;
    void playbackContextChanged() override         { if (master != nullptr) master->contextChanged(); }
    void valueTreePropertyChanged (juce::ValueTree& t, const juce::Identifier&) override { if (! t.hasType (te::IDs::TRANSPORT)) triggerAsyncUpdate(); }
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override        { triggerAsyncUpdate(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override  { triggerAsyncUpdate(); }
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override          { triggerAsyncUpdate(); }
};

// The selected track's plugins, in order: switch on/off, open, remove, move up/down.
class ChainPanel : public juce::Component,
                   public juce::DragAndDropTarget,
                   private juce::ChangeListener,
                   private juce::ValueTree::Listener,
                   private juce::AsyncUpdater
{
public:
    explicit ChainPanel (ViewState&);
    ~ChainPanel() override;
    void editChanged();
    void releaseEdit();
    void paint (juce::Graphics&) override;
    void resized() override;
    bool isInterestedInDragSource (const SourceDetails& d) override { return d.description.toString().startsWith ("plugin:"); }
    void itemDropped (const SourceDetails&) override;
    std::function<void (const juce::String&, te::AudioTrack*)> onPluginDropped;
    std::function<void()> onAddPlugin;
private:
    struct Row : public juce::Component
    {
        Row (ChainPanel&, te::Plugin&);
        void paint (juce::Graphics&) override;
        void resized() override;
        ChainPanel& owner;
        te::Plugin::Ptr plugin;
        SquareButton power { {}, SquareButton::Glyph::dot, Theme::autoOn };
        juce::TextButton open { "Open" }, up { "Up" }, down { "Down" }, remove { "Remove" };
    };
    ViewState& view;
    juce::OwnedArray<Row> rows;
    juce::TextButton add { "Add plugin..." };
    juce::Label title;
    juce::ValueTree watched;
    void rebuild();
    void move (te::Plugin&, int delta);
    void changeListenerCallback (juce::ChangeBroadcaster*) override { triggerAsyncUpdate(); }
    void handleAsyncUpdate() override              { rebuild(); }
    void valueTreePropertyChanged (juce::ValueTree& t, const juce::Identifier& id) override
    {
        if (t.hasType (te::IDs::PLUGIN) && id == te::IDs::enabled) triggerAsyncUpdate();
    }
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override        { triggerAsyncUpdate(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override  { triggerAsyncUpdate(); }
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override          { triggerAsyncUpdate(); }
};
