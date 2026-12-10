#pragma once
#include "ViewState.h"
#include "Widgets.h"

class TrackHeader : public juce::Component
{
public:
    TrackHeader (ViewState&, te::AudioTrack&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void refresh (int number);
    bool tickMeter();

    te::AudioTrack::Ptr track;
    std::function<void (const juce::MouseEvent&, te::AudioTrack&)> onMenu;
    std::function<void (te::AudioTrack&)> onInstrumentClick;

private:
    ViewState& view;
    int number = 1, resizeFrom = -1;
    SquareButton mute { "M", SquareButton::Glyph::none, Theme::muteOn }, solo { "S", SquareButton::Glyph::none, Theme::soloOn },
                 arm { {}, SquareButton::Glyph::dot, Theme::armOn }, mon { {}, SquareButton::Glyph::speaker, Theme::monOn },
                 autoBtn { {}, SquareButton::Glyph::curve, Theme::autoOn };
    juce::Label name;
    juce::TextButton instrument;
    juce::ComboBox autoParam;
    juce::TextButton autoShape;                     // Straight / Smooth / Steps for this lane
    juce::Label autoValue;
    juce::ReferenceCountedArray<te::AutomatableParameter> params;     // held, so a removed send can't leave a dangling entry
    float shownVol = -1000.0f, shownPan = -1000.0f;
    juce::Slider vol, pan;
    LevelWatcher meter;
    InputLevelWatcher input { view.session.engine.getDeviceManager() };    // when armed, the meter shows the input
    juce::Rectangle<int> meterArea;
    bool compact() const        { return view.heightOf (*track) < 56; }
};

// The column of track headers, kept level with the lanes.
class TrackHeaders : public juce::Component,
                     public juce::DragAndDropTarget,
                     private juce::ChangeListener,
                     private juce::ValueTree::Listener,
                     private juce::AsyncUpdater,
                     private juce::Timer
{
public:
    explicit TrackHeaders (ViewState&);
    ~TrackHeaders() override;
    void editChanged();
    void releaseEdit();
    void paint (juce::Graphics&) override;
    void resized() override                     { layout(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    bool isInterestedInDragSource (const SourceDetails& d) override { return d.description.toString().startsWith ("plugin:"); }
    void itemDropped (const SourceDetails&) override;

    juce::Component* lanes = nullptr;                                    // used as the anchor for wheel zoom
    std::function<void (const juce::MouseEvent&, te::AudioTrack*)> onMenu;   // nullptr = empty area
    std::function<void (te::AudioTrack&)> onInstrumentClick;
    std::function<void (const juce::String&, te::AudioTrack*)> onPluginDropped;
    std::function<void()> onAddTrack;

private:
    ViewState& view;
    juce::OwnedArray<TrackHeader> headers;
    SquareButton add { {}, SquareButton::Glyph::plus };
    juce::ValueTree watched;

    void rebuild();
    void layout();
    void changeListenerCallback (juce::ChangeBroadcaster*) override  { layout(); for (auto* h : headers) h->repaint(); }
    void handleAsyncUpdate() override                                  { rebuild(); }
    void timerCallback() override;
    void valueTreePropertyChanged (juce::ValueTree& t, const juce::Identifier&) override;
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override        { triggerAsyncUpdate(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override  { triggerAsyncUpdate(); }
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override          { triggerAsyncUpdate(); }
};
