#pragma once
#include "ViewState.h"
#include "Widgets.h"

// One mixer strip (.strip, 104 px): name, pan, M S send, arm mon channels, the fader with its scale and
// meters, and the volume readout. nullptr = the master strip.
class MixerStrip : public juce::Component
{
public:
    MixerStrip (ViewState&, te::AudioTrack*);
    ~MixerStrip() override;
    void contextChanged();                         // the engine rebuilt its playback state: the master meter must let go
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void refresh();
    bool tick();                                   // true while its meter moves
    void showValues();

    te::AudioTrack::Ptr track;
    std::function<void (te::AudioTrack&)> onMenu;
    std::function<void()> onMixMap;                // the master's Mix Map button
    std::function<bool()> isMixMapOpen;
private:
    friend class UITest;
    ViewState& view;
    DButton mapBtn { DButton::Kind::btn, "Mix Map" };
    DButton mute { DButton::Kind::sq, "M", nullptr, DButton::Tone::m }, solo { DButton::Kind::sq, "S", nullptr, DButton::Tone::s },
            send { DButton::Kind::sq, {}, Theme::Icons::send, DButton::Tone::snd },
            arm { DButton::Kind::sq, {}, nullptr, DButton::Tone::arm }, mon { DButton::Kind::sq, {}, Theme::Icons::monitor, DButton::Tone::mon },
            channels { DButton::Kind::sq, {}, nullptr, DButton::Tone::ch };
    WellSlider pan { true };
    juce::Slider fader;
    juce::TextEditor rename;
    LevelWatcher meter;
    InputLevelWatcher input { view.session.engine.getDeviceManager() };   // armed: the meter shows the input
    te::EditPlaybackContext* masterCtx = nullptr;  // the master meter listens to the output of this
    juce::Rectangle<int> nameArea, fbox, ticksArea, meterL, meterR, readout;
    bool twoMeters = true;
    juce::String shownName;
    te::VolumeAndPanPlugin* vol() const;
    void commitRename();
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
    void paint (juce::Graphics& g) override;
    void visibilityChanged() override              { if (isVisible()) startTimerHz (30); else stopTimer(); }
    int quietTicks = 0;                            // how long nothing has moved: then the meters are looked at less often
    std::function<void (te::AudioTrack&)> onMenu;
    std::function<void()> onMixMap;                // the Stereo Out strip's Mix Map button
    std::function<bool()> isMixMapOpen;
private:
    friend class UITest;
    ViewState& view;
    juce::Viewport viewport;
    struct Content : juce::Component
    {
        std::function<void (juce::Graphics&)> painter;
        std::function<void()> onEmptyClick;
        void paint (juce::Graphics& g) override   { if (painter) painter (g); }
        void mouseDown (const juce::MouseEvent& e) override   { if (! e.mods.isPopupMenu() && onEmptyClick) onEmptyClick(); }
    } content;
    void paintFolders (juce::Graphics&);           // over the strips of a folder's tracks: the folder's name in its colour
    juce::OwnedArray<MixerStrip> strips;
    std::unique_ptr<MixerStrip> master;
    static constexpr int masterStripW = 80;        // the master (Stereo Out): narrower than a track's strip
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

// The chain (.chainw): input -> [instrument] -> plugin cards -> "Drop a plugin" -> output, for the selected
// track or the master. Cards switch on/off, open, close and drag to a new place.
class ChainPanel : public juce::Component,
                   private juce::ChangeListener,
                   private juce::ValueTree::Listener,
                   private juce::AsyncUpdater
{
public:
    void showSelectedTrack()                        { master = false; lastSelected = {}; changeListenerCallback (nullptr); }   // not the master
    explicit ChainPanel (ViewState&);
    ~ChainPanel() override;
    void editChanged();
    void releaseEdit();
    void paint (juce::Graphics&) override;
    void resized() override;

    std::function<void (const juce::String& key, te::AudioTrack*, int index)> onPluginDropped;   // nullptr track = master
    std::function<void()> onAddPlugin;
    std::function<void (te::AudioTrack&)> onChooseInstrument;

    bool showsMaster() const                       { return master; }
private:
    class Row;
    ViewState& view;
    juce::ComboBox target;
    DButton bypassAll { DButton::Kind::btn, "Bypass all" };
    juce::Viewport scroller;
    std::unique_ptr<Row> row;
    juce::ValueTree watched;
    bool master = false;
    te::EditItemID lastSelected;

    juce::Array<te::Plugin*> effects() const;      // the cards, in order
    void moveCard (int from, int to);              // to: the gap it was dropped in (0 = first)
    void rebuild();
    void fillTarget();
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void handleAsyncUpdate() override              { rebuild(); }
    void valueTreePropertyChanged (juce::ValueTree& t, const juce::Identifier& id) override
    {
        if ((t.hasType (te::IDs::PLUGIN) && id == te::IDs::enabled) || (t.hasType (te::IDs::TRACK) && id == te::IDs::name)) triggerAsyncUpdate();
    }
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override        { triggerAsyncUpdate(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override  { triggerAsyncUpdate(); }
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override          { triggerAsyncUpdate(); }
};

namespace Pops
{
    void sends (Session&, te::AudioTrack&, std::function<void()> changed);
    void instruments (te::Engine&, te::AudioTrack&, te::Plugin* current, std::function<void (const juce::String& key)> pick);
}
