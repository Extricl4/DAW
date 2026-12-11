#pragma once
#include "ViewState.h"
#include "Widgets.h"

// One row of the track list (.trow), and its automation row under it (.arow) when shown.
class TrackHeader : public juce::Component, public juce::SettableTooltipClient
{
public:
    TrackHeader (ViewState&, te::AudioTrack&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void refresh (int number);
    void tick();                                  // faders and the automation value follow playback
    void startRename();

    te::AudioTrack::Ptr track;
    std::function<void (const juce::MouseEvent&, te::AudioTrack&)> onMenu;
    std::function<void (te::AudioTrack&, float db, juce::Point<int> where)> onVolumeTip;   // dragging the volume: the dB bubble
    std::function<void()> onVolumeTipEnd;
    std::function<void (te::AudioTrack&)> onOpenChain;
    std::function<void (te::AudioTrack&)> onFolderMenu;                   // a folder's settings button

private:
    friend class UITest;
    ViewState& view;
    int number = 1;
    DButton mute { DButton::Kind::sq, "M", nullptr, DButton::Tone::m }, solo { DButton::Kind::sq, "S", nullptr, DButton::Tone::s },
            autoBtn { DButton::Kind::sq, {}, Theme::Icons::autoLine, DButton::Tone::au },
            arm { DButton::Kind::sq, {}, nullptr, DButton::Tone::arm }, mon { DButton::Kind::sq, {}, Theme::Icons::monitor, DButton::Tone::mon },
            channels { DButton::Kind::sq, {}, nullptr, DButton::Tone::ch },
            chainBtn { DButton::Kind::sq, {}, Theme::Icons::setPlugins };      // opens the track's chain
    DButton folderBtn { DButton::Kind::ib, {}, "M6 12h.01M12 12h.01M18 12h.01" };   // a folder's settings (a menu)
    bool isFolder = false;
    juce::Label name;
    WellSlider vol, pan { true };
    // automation row
    juce::ComboBox autoParam;
    DButton autoRead { DButton::Kind::sq, "R", nullptr, DButton::Tone::au }, autoShape { DButton::Kind::sq };
    juce::String autoValue;
    juce::ReferenceCountedArray<te::AutomatableParameter> params;     // held, so a removed send can't leave a dangling entry
    float shownVol = -1000.0f, shownPan = -1000.0f;

    bool compact() const        { return view.heightOf (*track) < 56; }
    juce::Rectangle<int> colourBox;             // the small box around the track's icon: click to pick its colour
    juce::Rectangle<int> foldBox;               // a folder's arrow: fold / unfold it
    int indent = 0;                             // tracks in a folder sit a little to the right
    void pickColour();
    // drag the line between two tracks to make the one above it taller or shorter
    te::AudioTrack* edgeAt (int y) const;
    te::EditItemID resizing;
    int resizeStart = 0, resizeDownY = 0;
    bool maybeMove = false, moving = false;     // held in the middle: dragged far enough, it moves
    juce::Rectangle<int> row (int which) const;
    juce::Rectangle<int> nameArea, folderTag, folderMark;      // folderTag: the folder's name chip, for a track in a folder
};

// The track list (.side): a 40 px cap level with the ruler, the rows, and empty space below (right-click: add a track).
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
    void paintOverChildren (juce::Graphics&) override;
    void resized() override                     { layout(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    bool isInterestedInDragSource (const SourceDetails& d) override { return d.description.toString().startsWith ("plugin:"); }
    void itemDropped (const SourceDetails&) override;

    static constexpr int capH = 58;            // level with the ruler (Ruler::height)
    juce::Component* lanes = nullptr;                                    // used as the anchor for wheel zoom
    std::function<void (const juce::MouseEvent&, te::AudioTrack*)> onMenu;   // nullptr = empty area
    std::function<void (const juce::String&, te::AudioTrack*)> onPluginDropped;
    std::function<void (te::AudioTrack&)> onOpenChain;                       // a track's chain button
    std::function<void (te::AudioTrack&)> onFolderMenu;                      // a folder's settings button
    void renameTrack (te::AudioTrack&);

    // moving a track: hold it in the middle and drag it up or down (a line shows where it goes)
    void trackDrag (TrackHeader&, juce::Point<int> screenPos);
    void trackDrop (TrackHeader&);
    void trackDragCancel()                      { dropLine = -1; dragImage = {}; dragging = {}; dragEdge = 0; repaint(); }

private:
    friend class UITest;
    int dropLine = -1, dropIndent = 0;          // where the dragged track would go (-1: nowhere)
    juce::Image dragImage;                      // the track being dragged, following the mouse
    juce::Rectangle<int> dragFrom;              // where its row is
    te::EditItemID dragging;
    int dragY = 0, grabOffset = 0;
    int dragEdge = 0;                           // held near the top (-1) or bottom (1) edge: the list scrolls by itself
    juce::Point<int> dragScreen;                // where the mouse is while a track is dragged
    void autoScrollDrag();
    te::EditItemID dropAfter;                   // the row it would go under (none: the top)
    bool dropInto = false;
    ViewState& view;
    juce::OwnedArray<TrackHeader> headers;
    juce::ValueTree watched;
    struct Bubble : public juce::Component                  // the volume bubble (.tip) while dragging a volume bar
    {
        Bubble()  { setInterceptsMouseClicks (false, false); setOpaque (false); }
        juce::String text;
        void paint (juce::Graphics&) override;
    } bubble;

    void rebuild();
    void layout();
    // the view changes all the time (scrolling sideways, zooming): the rows are only redrawn when they could look
    // different (another track picked, or a change from the project), not on every scroll step
    void changeListenerCallback (juce::ChangeBroadcaster* b) override
    {
        layout();
        if (b == &view && view.selectedTrack == shownSelected) return;
        shownSelected = view.selectedTrack;
        for (auto* h : headers) h->repaint();
    }
    te::EditItemID shownSelected;
    void handleAsyncUpdate() override                                  { rebuild(); }
    void timerCallback() override;
    void valueTreePropertyChanged (juce::ValueTree& t, const juce::Identifier&) override;
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override        { triggerAsyncUpdate(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override  { triggerAsyncUpdate(); }
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override          { triggerAsyncUpdate(); }
};

