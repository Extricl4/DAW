#pragma once
#include "ViewState.h"
#include "Widgets.h"
#include "HumPanel.h"
#include <unordered_map>
#include <unordered_set>

// Note editor for one MIDI clip: draw, select, move, resize, erase, hear notes as you edit (through the track's
// instrument). In its own window it is bigger, with a Velocity tab that opens the velocity lane.
class PianoRoll : public juce::Component,
                  private juce::ValueTree::Listener,
                  private juce::AsyncUpdater,
                  private juce::ChangeListener
{
public:
    explicit PianoRoll (ViewState&);
    ~PianoRoll() override;

    void setClip (te::MidiClip*);
    te::MidiClip* getClip() const                       { return clip.get(); }
    void editChanged()                                  { setClip (nullptr); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;
    bool deleteSelected();
    void quantize();                                    // selected notes (or all) to the grid
    // Copy / cut the selected notes; paste them where the mouse is (in time, and in pitch unless it's a drum kit),
    // else at the playhead; duplicate them right after themselves. One clipboard for every piano roll.
    bool copyNotes (bool cut);
    bool pasteNotes();
    bool duplicateNotes();
    static bool hasCopiedNotes();
    std::function<void()> onPopOut;                     // open in its own window / put back
    void setBig (bool);                                 // in its own window: bigger rows and keys (.roll.big)
    int toolIndex() const                               { return (int) tool; }
    void setToolIndex (int);                            // 0 cursor, 1 pencil, 2 eraser (keys 1, 2, 3 while the roll is active)
    void transposeSelected (int semitones);
    void fitToView()                                    { if (clip != nullptr) { needsFit = true; resized(); repaint(); } }
    std::function<bool (const juce::KeyPress&)> onOtherKey;   // play/stop etc. still work while the roll has the keyboard

private:
    friend class StressTest;
    friend class UITest;
    friend class Bench;
    enum class Tool { select, draw, erase };
    enum class Mode { none, move, resize, box, erase, velocity, draw, keys, laneSize, scrub };
    bool inRuler (juce::Point<int> p) const   { auto g = gridArea(); return p.x >= keyW && p.x < g.getRight() && p.y >= g.getY() - rulerH && p.y < g.getY(); }
    void seekTo (int x);                       // the ruler: the playhead goes here (any tool)

    ViewState& view;
    te::MidiClip::Ptr clip;
    juce::ValueTree watched;
    juce::VBlankAttachment vblank;
    double headBeat = -1;
    bool needsFit = false;

    Tool tool = Tool::select;
    bool hear = true, big = false, rollSnap = true;
    double rollGrid = 0.25, noteLen = 0.0;   // the roll's own grid (beats) and the length new notes get (0 = the grid)
    DButton tools[3] { { DButton::Kind::ibGrp, {}, Theme::Icons::select }, { DButton::Kind::ibGrp, {}, Theme::Icons::pencil },
                       { DButton::Kind::ibGrp, {}, Theme::Icons::eraser } };
    DButton snapBtn { DButton::Kind::ibGrp, {}, Theme::Icons::snap }, hearBtn { DButton::Kind::ib, {}, Theme::Icons::monitor },
            quantizeBtn { DButton::Kind::btn, "Quantize" }, popBtn { DButton::Kind::ibGrp, {}, Theme::Icons::popout };
    DButton velTab { DButton::Kind::ibPanel, "bottom" };       // its own window: shows / hides the velocity lane
    DButton namesBtn { DButton::Kind::btn, "Note names" };      // names on the notes / on the keys (a menu)
    bool namesOnNotes = true, namesOnKeys = true;
    // drum kits: what each key plays (the plugin's own names, else the General MIDI drum map) in a column left of
    // the keys; drum mode draws each hit as a diamond, like Cubase's drum editor
    std::array<juce::String, 128> drumNames;
    bool hasDrumNames = false, drumMode = false, pluginNames = false;   // hasDrumNames: the names column shows (drum mode)
    te::EditItemID drumsFor;                       // the instrument the names were read from (by ID: a pointer could be reused)
    juce::String drumsTrackName;                   // and the track's name then
    bool drumCheckQueued = false;
    int namesW = 0;                                // the names column
    juce::Rectangle<int> titleArea;                // the track's name in the toolbar
    DButton drumBtn { DButton::Kind::ib, {}, "M12 3.5l8 8.5-8 8.5-8-8.5z" };
    // Hum to MIDI: the button opens a panel over the top-right of the grid; while recording, the take is drawn
    // on the grid (notes as they're found, the pitch line, where it's at)
    HumButton humBtn;
    std::unique_ptr<HumPanel> hum;
    void openHum();
    void closeHum();
    void keepHum (const std::vector<hum::Placed>&);
    void layoutHum();
    void followHum();                               // the take stays in view while it's recorded
    void paintHumTake (juce::Graphics&, juce::Rectangle<int> grid, double contentStart);
    void updateDrums (bool force = false);         // the part or its instrument changed
    void setDrumMode (bool on, bool remember);
    void layoutKeys();
    int pianoW() const                         { return keyW - namesW; }
    bool showVel = false;
    int laneH = 130;                           // the velocity lane's height in its own window (drag its top edge)
    static constexpr int tabsH = 0;            // (no tab bar any more: the velocity lane has a button in the top bar)
    juce::ComboBox gridBox, lenBox;
    juce::Rectangle<int> toolGrp, snapGrp, lenLabel;
    int sepX = 0;
    int litKey = -1;                         // a key you're holding down with the mouse

    double zoom = 60.0, scroll = 0.0;        // px per beat, first beat shown
    int topNote = 84;                        // highest note at the top edge
    static constexpr int barH = 36;          // the toolbar (.cbar)
    int rowH = 16, keyW = 72, velH = 0, rulerH = 22;    // velH: the velocity lane (only in its own window)

    juce::Array<juce::ValueTree> selected;       // notes are remembered by their state, which survives undo
    Mode mode = Mode::none;
    juce::ValueTree grabbed;
    juce::Point<int> downPos;
    double downBeat = 0, grabStart = 0, grabLen = 0, lastLen = 0.25;
    int grabPitch = 0, dPitch = 0;
    double dBeat = 0, dLen = 0;
    bool dragged = false;
    juce::Rectangle<int> band;
    int lastHeard = -1;

    juce::Rectangle<int> gridArea() const;
    juce::Rectangle<int> velRow() const;          // the whole velocity lane, its label column included
    juce::Rectangle<int> velArea() const;
    int bottomH() const                        { return big ? tabsH : 0; }
    void layoutVelocity();
    double contentStart() const;               // edit beat where the clip's note beat 0 sits
    double xToBeat (int x) const               { return (x - gridArea().getX()) / zoom + scroll; }
    int beatToX (double b) const               { return gridArea().getX() + (int) std::round ((b - scroll) * zoom); }
    int noteToY (int n) const                  { return gridArea().getY() + (topNote - n) * rowH; }
    int yToNote (int y) const                  { return topNote - (int) std::floor ((y - gridArea().getY()) / (double) rowH); }
    double snap (double b) const               { return rollSnap ? std::round (b / step()) * step() : b; }
    double step() const                        { return rollGrid; }
    double newNoteLength() const               { return noteLen > 0 ? noteLen : rollGrid; }
    juce::Rectangle<int> noteRect (te::MidiNote&) const;
    te::MidiNote* find (const juce::ValueTree&) const;
    bool isSel (const te::MidiNote& n) const   { return fastSel != nullptr ? fastSel->count (&n) > 0 : selected.contains (n.state); }
    // For the length of one pass over all the notes (drawing, finding the note under the mouse): which notes are
    // selected, worked out once, so a big selection doesn't make every note search the whole selection.
    mutable const std::unordered_set<const te::MidiNote*>* fastSel = nullptr;
    struct FastSelection
    {
        explicit FastSelection (const PianoRoll&);
        ~FastSelection();
        const PianoRoll& roll;
        std::unordered_set<const te::MidiNote*> notes;
        bool active = false;
    };
    juce::Array<te::MidiNote*> selectedNotes() const;
    int keyAt (juce::Point<int>) const;        // the key under the mouse (black keys are shorter, like a real one)
    void paintKeys (juce::Graphics&);
    te::MidiNote* noteAt (juce::Point<int>, bool& onEdge) const;
    // hearing notes: through the track's instrument, held while the mouse is down (or briefly, for key presses)
    void play (int note, int vel = 100, bool hold = true);
    void stopNotes();
    te::AudioTrack::Ptr soundingTrack;
    struct Releaser : juce::Timer { std::function<void()> fn; void timerCallback() override { stopTimer(); if (fn) fn(); } } releaser;
    int velocityAtKey (int x) const            { return juce::jlimit (30, 127, 30 + (int) std::round (97.0 * juce::jlimit (0, pianoW(), x - namesW) / juce::jmax (1, pianoW()))); }
    void fit();
    juce::UndoManager* um()                    { return &view.session.edit().getUndoManager(); }

    void handleAsyncUpdate() override          { repaint(); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); }
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { triggerAsyncUpdate(); }
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override        { triggerAsyncUpdate(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override  { triggerAsyncUpdate(); }
};
