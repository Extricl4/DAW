#pragma once
#include "ViewState.h"
#include <set>

// One clip on the timeline. It only draws; all mouse work is done by the lanes so clips can move between tracks.
class ClipView : public juce::Component
{
public:
    ClipView (ViewState&, te::Clip&);
    void paint (juce::Graphics&) override;
    te::Clip::Ptr clip;
    juce::Rectangle<int> preview;         // while dragging: where the clip will land (empty = not dragging)
    juce::int64 look = 0;                 // what it was last drawn for (see Lanes::lookOf): redrawn only when that changes
    bool stale = true;                    // the clip itself changed: draw it again
private:
    ViewState& view;
    void paintWave (juce::Graphics&, te::WaveAudioClip&, juce::Rectangle<int> body);
    void paintNotes (juce::Graphics&, te::MidiClip&, juce::Rectangle<int> body);
};

// Bar numbers, the loop strip, and click-or-drag to move the playhead.
class Ruler : public juce::Component
{
public:
    explicit Ruler (ViewState&);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    static constexpr int loopH = 16, barsBottom = 40, height = 58;    // loop strip, bar numbers, then the tempo row
private:
    ViewState& view;
    enum class Drag { none, scrub, loopNew, loopA, loopB, loopMove } drag = Drag::none;
    struct Chip { double beat; juce::Rectangle<int> area; bool first; };
    std::vector<Chip> chips;
    void tempoClick (const juce::MouseEvent&);
    double grabBeat = 0, loopA0 = 0, loopB0 = 0;
    void seek (double x);
};

// The playhead line on top of everything; it can be grabbed and dragged.
class Playhead : public juce::Component
{
public:
    explicit Playhead (ViewState& v) : view (v) { setMouseCursor (juce::MouseCursor::LeftRightResizeCursor); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    int rulerHeight = 40;
private:
    ViewState& view;
};

class TrackHeaders;

// Track lanes with their clips. Handles selecting, moving, trimming (crop), splitting, fades, drawing
// MIDI clips, box selection and resizing tracks from the line between them.
class Lanes : public juce::Component,
              public juce::FileDragAndDropTarget,
              public juce::DragAndDropTarget
{
public:
    explicit Lanes (ViewState&);
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override                         { layoutClips(); }
    void rebuild();
    void layoutClips();
    void releaseEdit();                                  // the project is closing: drop every clip view and drag
    void cancelDrag();
    void restyleClips()                                  { ++lookGeneration; layoutClips(); }   // something every clip shows changed
    void noteChange (const juce::ValueTree&);            // a part of the project changed: which clips that affects

    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override  { dropY = -1; repaint(); }
    void filesDropped (const juce::StringArray&, int x, int y) override;

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

    std::function<void (te::Clip&)> onOpenClip;          // double-click a MIDI clip
    std::function<void (const juce::String& pluginKey, te::AudioTrack*)> onPluginDropped;   // nullptr = dropped below the tracks
    std::function<void (const juce::MouseEvent&, te::AudioTrack*, te::Clip*)> onContextMenu;

private:
    friend class StressTest;
    ViewState& view;
    juce::OwnedArray<ClipView> clipViews;

    enum class Mode { none, move, trimStart, trimEnd, fadeIn, fadeOut, box, drawClip, resizeTrack, autoPoint };

    struct AutoLane { te::AudioTrack::Ptr track; te::AutomatableParameter::Ptr param; juce::Rectangle<int> area; };
    int lookGeneration = 0;
    std::set<te::EditItemID> changedClips;              // since the last rebuild
    bool allChanged = true;
    juce::int64 lookOf (const ClipView&) const;
    juce::int64 lookOf (const ClipView&, const te::Track*) const;
    void refreshLooks();
    AutoLane autoLaneAt (juce::Point<int>) const;
    int autoPointAt (const AutoLane&, juce::Point<int>) const;
    float autoY (const AutoLane&, float value) const;
    float autoValue (const AutoLane&, int y) const;
    void paintAuto (juce::Graphics&, te::AudioTrack&, juce::Rectangle<int>);
    AutoLane dragLane;
    int dragPoint = -1;
    Mode mode = Mode::none;
    te::Clip::Ptr grabbed;
    te::EditItemID resizeTarget;
    juce::Point<int> downPos;
    double downBeat = 0, deltaBeats = 0;
    int trackShift = 0, resizeStart = 0;
    bool dragged = false;
    juce::Rectangle<int> band;
    int dropY = -1;

    struct Hit { te::Clip* clip = nullptr; Mode mode = Mode::none; };
    Hit hitTest (juce::Point<int>) const;
    juce::Rectangle<int> clipBounds (te::Clip&) const;
    te::AudioTrack* trackAt (int y) const;
    te::AudioTrack* boundaryAbove (int y) const;      // the track whose bottom edge is under the mouse
    bool fits (te::Clip&, te::AudioTrack&) const;
    void updatePreviews();
    void commit();
};

// The whole timeline area: ruler, lanes, playhead and scroll bars.
class ArrangeView : public juce::Component,
                    private juce::ChangeListener,
                    private juce::ValueTree::Listener,
                    private juce::AsyncUpdater,
                    private juce::ScrollBar::Listener
{
    ViewState& view;                // first, so the members below can use it while being built
    friend class Bench;
    friend class StressTest;

public:
    explicit ArrangeView (ViewState&);
    ~ArrangeView() override;

    void resized() override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scale) override;
    void editChanged();                                  // a new project was loaded
    void releaseEdit();                                  // the old project is about to be closed
    std::function<void()> onRebuilt;                     // clips were added, removed or changed
    void zoomToFit();
    void scrollToPlayhead();

    Lanes lanes { view };
    Ruler ruler { view };

    // shared wheel handling, also used by the track headers so the whole area zooms the same way
    static void handleWheel (ViewState&, const juce::MouseEvent&, const juce::MouseWheelDetails&, juce::Component& lanesForAnchor);

private:
    Playhead playhead { view };
    juce::ScrollBar hbar { false }, vbar { true };
    juce::VBlankAttachment vblank;
    juce::ValueTree watched;
    double lastHeadX = -1;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void handleAsyncUpdate() override;
    void scrollBarMoved (juce::ScrollBar*, double) override;
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override;
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override;
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override;
    void onFrame();
    void updateScrollBars();
};
