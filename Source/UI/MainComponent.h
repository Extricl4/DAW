#pragma once
#include "Arrangement.h"
#include "TrackHeaders.h"
#include "Mixer.h"
#include "PianoRoll.h"
#include "AudioEditor.h"
#include "Browser.h"
#include "Bars.h"
#include "StartWindow.h"
#include "MixMap.h"

class StressTest;
class Bench;

class MainComponent : public juce::Component,
                      public juce::DragAndDropContainer,
                      private juce::ChangeListener,
                      private juce::FocusChangeListener,
                      private juce::Timer
{
public:
    MainComponent (Session&, juce::PropertiesFile&);
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

    void showStartWindow();                         // the start window (your projects, New, Open other)
    std::function<void()> revealWindow;             // the main window, kept hidden while the start window came first

    // Unsaved changes? Asks Save / Don't save / Cancel (without blocking), then runs `then` unless cancelled.
    void whenSafeToDiscard (std::function<void()> then);
    std::function<void (const juce::String&)> setTitle;

private:
    friend class StressTest;
    friend class Bench;
    friend class UITest;
    Session& session;
    juce::PropertiesFile& settings;
    ViewState view { session };
    Theme::LookAndFeel laf;
    juce::TooltipWindow tooltips { this, 600 };

    TopBar top { view };
    BottomBar bottom { view };
    ArrangeView arrange { view };
    TrackHeaders headers { view };
    Browser browser { session.engine };
    MixerPanel mixer { view };
    ChainPanel chain { view };
    PianoRoll roll { view };
    AudioEditor editor { view };

    bool showBrowser = true, showBottom = true, showTracks = true, askingToDiscard = false, wasRecording = false;
    int dropoutsAtRecordStart = -1;
    juce::uint32 checkSoundAt = 0;                  // a moment after Play: is sound flowing? (0 = nothing to check)
    bool wasActive = true, noSoundShown = false;
    int updatePrompted = -1;                        // the build "Restart now?" was asked about
    juce::uint32 lastUpdateLook = 0;
    void restartIntoUpdate();                       // asks to save, then closes; the new version opens the same project
    void offerUpdateRestart();
    juce::uint32 lastAutoRetry = 0;
    std::map<juce::String, juce::uint32> brokenTold;      // track (or "master") -> when its broken sound was last mentioned
    void checkBrokenSound();
    te::TimePosition playFrom;                      // where Play / Record last started (numpad 0 goes back there)
    juce::uint32 lastReturnKey = 0;
    int bottomTab = 0, bottomH = 300, splitStart = 0;
    juce::Rectangle<int> splitter;
    // piano rolls in windows of their own, as many as you like, each keeping the part it was opened with
    // (the one in the bottom panel follows the selected track)
    struct RollWin { std::unique_ptr<PianoRoll> roll; std::unique_ptr<juce::DocumentWindow> window; };
    std::vector<RollWin> rollWins;
    PianoRoll* popRoll() const                      { return rollWins.empty() ? nullptr : rollWins.front().roll.get(); }
    void openRollWindow (te::MidiClip*);            // a window for this part (the one already showing it comes forward)
    void closeRollWindow (PianoRoll*);
    void closeAllRollWindows()                      { while (! rollWins.empty()) closeRollWindow (rollWins.back().roll.get()); }
    te::EditItemID rollFollows;                     // the track the bottom roll last followed
    te::EditItemID rollLost;                        // the bottom roll's part, deleted: undo brings it back into the roll
    struct LostWin { te::EditItemID part; juce::String place; };
    std::vector<LostWin> lostWins;                  // windows whose part was deleted: undo opens them again
    bool checkingEditors = false;
    std::unique_ptr<StartWindow> startWindow;
    // the Mix Map (from the Stereo Out strip, or Ctrl+Shift+M): a window of its own; what you chose in it is kept
    // while the app runs, so it opens again the way you left it
    MixMap::State mixMapState;
    std::unique_ptr<MixMap::Window> mixMap;
    void toggleMixMap();
    void setRollClip (te::MidiClip*);                     // the bottom panel's piano roll
    std::set<te::EditItemID> clipsBeforeTake;
    juce::uint32 nameTakesUntil = 0;           // just after a take: its recordings get their take numbers

    // the song ends after bar 300: playing and recording stop there, and a take is cut off right at the end
    struct SongEnd : public juce::Timer
    {
        explicit SongEnd (MainComponent& m) : mc (m) {}
        MainComponent& mc;
        int trimTicks = 0;
        void timerCallback() override;
    };
    SongEnd songEnd { *this };

    // the keyboard follows the mouse: a click in the piano roll makes it the active area (keys 1, 2, 3 pick its
    // tools), a click anywhere else in the window makes the arrangement active again
    struct FocusFollower : public juce::MouseListener
    {
        explicit FocusFollower (MainComponent& m) : mc (m) {}
        MainComponent& mc;
        void mouseDown (const juce::MouseEvent&) override;
    };
    FocusFollower focusFollower { *this };

    void editChanged();
    void releaseEdit();                           // before the old project is deleted: every panel lets go of it
    void checkEditors();                          // the piano roll / audio editor follow their clip through undo, or close
    void setBottomTab (int);
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void globalFocusChanged (juce::Component*) override;
public:
    void reclaimKeyboard();                       // the keyboard is in this window but nobody in it has it (a box closed): take it
private:
    juce::Component* bottomPanel (int tab);

    // actions
    void togglePlay();
    void goToBeat (double);                         // the playhead there (the view follows if it's out of sight)
    void toggleRecord();
    void addPluginByKey (const juce::String& key, te::AudioTrack* target, int index = -1, bool toMaster = false);
    void deleteSelectedClips();
    void duplicateSelectedClips();
    void copyClips (bool cut);
    void pasteClips();
    void splitAtPlayhead();
    void selectAllClips();
    void nudge (int direction, bool byBar);        // arrow keys: selected clips by the grid, else the playhead
    void quantizeSelected();
    void openClip (te::Clip&);
    void toggleRollWindow()                         { openRollWindow (roll.getClip()); }   // (the bottom roll's pop-out button)
    te::AudioTrack* newTrack (TrackKind);
    void fileMenu();
    void openSettings (int tab = 0);
    void addTrackMenu();
    void retryAudioDevice();
    void showAudioProblem();
    bool startAudioIfNeeded();                      // before Play/Record: no sound running? try to start it (true = running)
    void showNoSound();                             // Play was pressed but no sound comes out: why, and what to do
    void openProject();
public:
    bool isStartWindowOpen() const                  { return startWindow != nullptr; }
    void openFromOutside (const juce::File&);
    void takeStarted();
    void openFile (const juce::File&);       // a project double-clicked in Windows while the app is open
private:
    void chooseProjectToOpen();
    void saveProject();
    void saveProjectAs();
    void trackMenu (te::AudioTrack*);
    te::AudioTrack* trackById (te::EditItemID) const;
    te::Clip* clipById (te::EditItemID) const;
    void clipMenu (te::Clip&);
};
