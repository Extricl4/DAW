#pragma once
#include <set>
#include <JuceHeader.h>

namespace te = tracktion;

class AudioSetup;
class HitFinder;
class WavePeaks;
enum class TrackKind { audio, instrument, fx, folder };

// Everything about the open project: loading/saving, tracks, clips, inputs, plugins, tempo.
// The UI talks to the engine through this class so the rules live in one place.
class Session : public juce::ChangeBroadcaster,
                private juce::Timer,
                private juce::ChangeListener,
                private juce::AsyncUpdater,
                private juce::ValueTree::Listener
{
public:
    Session (te::Engine&, juce::PropertiesFile& appSettings);
    ~Session() override;

    te::Engine& engine;
    juce::PropertiesFile& settings;
    AudioSetup* audio = nullptr;                    // which audio device is in use (set by the app)
    std::unique_ptr<HitFinder> hits;                // where the hits (attacks) are in audio files
    std::unique_ptr<WavePeaks> peaks;               // what audio files look like, for drawing waveforms

    te::Edit& edit() const                          { return *editPtr; }
    bool hasEdit() const                            { return editPtr != nullptr; }
    // Moves the playhead. (The engine takes a new place on its audio thread: with no sound flowing it would snap back
    // a moment later, so then it's held there.)
    void setPlayhead (te::TimePosition);
    void holdPlayhead();                            // a few times a second (see setPlayhead)
    bool holdingPlayhead() const                    { return heldFor != nullptr; }
    bool isFresh() const                            { return fresh; }     // the new project nothing was done to yet
    void rememberRecent (const juce::File&);        // top of the recent projects (the start window lists them)
    void renameTrack (te::AudioTrack&, juce::String newName);   // one undo step; its recordings ("<name>: 12") follow
    // New recordings (audio parts not in `before`) are named after their track and take: "Left guitar: 32" for the
    // track's 32nd take. The count never goes back (an undone or deleted take keeps its number). Returns how many.
    int nameTakes (const std::set<te::EditItemID>& before);

    // ---- markers: named places along the song (Intro, Verse, Solo), kept in the project, each change one undo step
    struct Marker { juce::ValueTree state; double beat; juce::String name; };
    std::vector<Marker> markers() const;                         // in order along the song
    juce::ValueTree addMarker (double beat, juce::String name = {});
    void moveMarker (juce::ValueTree, double beat, bool ownUndoStep = true);
    void renameMarker (juce::ValueTree, const juce::String&);
    void removeMarker (juce::ValueTree);
    te::TransportControl& transport() const         { return editPtr->getTransport(); }
    juce::File getFile() const                      { return file; }
    juce::String getTitle() const                   { return file.getFileNameWithoutExtension(); }

    // ---- projects (each project lives in its own folder; recordings are written next to it)
    static juce::File projectsFolder();
    void newProject();
    bool open (const juce::File&);
    bool save();
    bool saveAs (const juce::File& newFile);
    bool hasUnsavedChanges() const                  { return editPtr != nullptr && editPtr->hasChangedSinceSaved(); }
    juce::File lastProject() const;

    // ---- undo: call mark() before each user action so it becomes one undo step
    void mark (const juce::String& what)            { editPtr->getUndoManager().beginNewTransaction (what); }
    // (not while recording: an undo could take away the track or part being recorded into)
    void undo()                                     { if (canUndoNow()) editPtr->getUndoManager().undo(); }
    void redo()                                     { if (canUndoNow()) editPtr->getUndoManager().redo(); }
    bool canUndoNow()                               { return editPtr != nullptr && ! transport().isRecording(); }

    // ---- tracks
    juce::Array<te::AudioTrack*> tracks() const     { return te::getAudioTracks (*editPtr); }
    static TrackKind kindOf (const te::AudioTrack&);
    static bool isFolder (const te::Track&);
    bool isHidden (const te::AudioTrack&) const;               // in a folder that's folded
    // Moves a track (a folder: with its tracks) to just under `after` as the track list shows it (nullptr: to the top).
    // Under an open folder's row or one of its tracks it goes into that folder if `intoFolder` (else just below the
    // folder's tracks); elsewhere it comes out of its folder. A folder never lands inside another one. One undo step.
    void moveTrack (te::AudioTrack&, te::AudioTrack* after, bool intoFolder);
    te::AudioTrack* addTrack (TrackKind, int insertIndex = -1, juce::String name = {});
    void deleteTrack (te::AudioTrack&);
    te::AudioTrack* duplicateTrack (te::AudioTrack&);

    // ---- folders: a folder track holds the tracks under it (they play through it, so its fader and mute set them
    // all) and folds them away. One level: a folder doesn't go in a folder.
    te::AudioTrack* folderOf (const te::AudioTrack&) const;            // the folder it's in, or none
    juce::Array<te::AudioTrack*> tracksIn (const te::AudioTrack& folder) const;
    bool isFolded (const te::AudioTrack& folder) const;
    void setFolded (te::AudioTrack& folder, bool);
    te::AudioTrack* newFolderWith (juce::Array<te::AudioTrack*>);   // one undo step
    void putInFolder (te::AudioTrack&, te::AudioTrack& folder, bool ownUndoStep = true);
    void takeOutOfFolder (te::AudioTrack&, bool ownUndoStep = true);
    // Each track in a folder plays into it, the rest into the main output. (The engine keeps a destination as "track
    // 3", which undo and moved tracks can leave pointing at the wrong one: this puts them right, outside the undo
    // history.) Runs by itself a moment after any change to the tracks.
    void syncFolderOutputs();

    // ---- clips
    bool canImport (const juce::File&) const;
    // (a file that would run past the song's end is cut there; one placed after the end isn't imported)
    te::Clip* importFile (const juce::File&, te::AudioTrack&, te::TimePosition at);
    static constexpr int maxBars = 300;              // how long a song can be
    te::TimePosition songEnd() const                { return editPtr->tempoSequence.toTime (te::tempo::BarsAndBeats { maxBars, {} }); }
    te::MidiClip* createMidiClip (te::AudioTrack&, te::TimeRange);
    juce::Array<te::Clip*> splitAt (const juce::Array<te::Clip*>&, te::TimePosition);

    // ---- recording inputs and monitoring
    juce::StringArray inputNames (TrackKind) const;
    int inputIndex (te::AudioTrack&) const;          // -1 = none
    void setInput (te::AudioTrack&, int index);
    // mono / stereo (the channels button on audio and instrument tracks). Mono: the sound is summed to one channel
    // (an audio track also records from one input); stereo: left as it is (an audio track records from a pair).
    bool isStereo (te::AudioTrack&) const;
    void setStereo (te::AudioTrack&, bool, bool ownUndoStep = true);
    bool isStereoInput (te::AudioTrack& t) const    { return isStereo (t); }
    void setStereoInput (te::AudioTrack& t, bool b) { setStereo (t, b); }
    // an audio track's input, as the interface's channels: "Input 1"... (mono) or "Input 1 + 2"... (stereo)
    juce::StringArray inputChoices (te::AudioTrack&) const;
    int inputChoice (te::AudioTrack&) const;         // -1 = none
    void setInputChoice (te::AudioTrack&, int);
    void applyInputs();                              // pairs the channels stereo tracks use; puts each track on its input
    bool isArmed (te::AudioTrack&) const;
    te::InputDevice* armedInput (te::AudioTrack&) const;   // the input it records from, when armed
    void setArmed (te::AudioTrack&, bool);
    bool isMonitoring (te::AudioTrack&) const;
    static bool wantsMonitoring (const te::AudioTrack&);   // the track's own setting
    void applyLiveFlags();
    void setMonitoring (te::AudioTrack&, bool);
    void routeLiveMidiTo (te::AudioTrack*);          // the MIDI keyboard plays the selected instrument track (Settings > MIDI)
    void refreshLiveMidi();                          // that setting changed

    // ---- volume as the faders show it: -100 (silent) to +12 dB (see Headroom.h). nullptr: the master.
    float volumeDb (te::AudioTrack*) const;
    void setVolumeDb (te::AudioTrack*, float shownDb);
    // automation: a parameter's value <-> its height in a lane (0 bottom, 1 top), and as text
    static bool isVolume (const te::AutomatableParameter&);
    static float laneFromValue (const te::AutomatableParameter&, float value);
    static float valueFromLane (const te::AutomatableParameter&, float height);
    static juce::String valueText (te::AutomatableParameter&, float value);

    // ---- plugins (the track's own volume and meter plugins are hidden)
    static juce::Array<te::Plugin*> userPlugins (te::AudioTrack&);
    // These return the plugin made; one that didn't start (didNotStart) is returned but not put in the chain.
    static bool didNotStart (const te::Plugin*);
    te::Plugin::Ptr addPlugin (te::AudioTrack&, const juce::PluginDescription&, int index = -1);
    te::Plugin::Ptr addBuiltIn (te::AudioTrack&, const juce::String& xmlType, int index = -1);
    te::Plugin::Ptr addMasterPlugin (const juce::PluginDescription&, int index = -1);   // index among the master's plugins
    te::Plugin* instrumentOf (te::AudioTrack&) const;

    // ---- tempo / signature at the start of the song
    double bpm() const;
    void setBpm (double);
    juce::String timeSig() const;
    void setTimeSig (const juce::String&);

    // ---- FX tracks and sends (each FX track listens on its own bus)
    juce::Array<te::AudioTrack*> fxTracks() const;
    int busOf (te::AudioTrack& fx) const;
    int freeBus (te::AudioTrack* except) const;
    te::AuxSendPlugin* sendTo (te::AudioTrack& source, int bus) const;
    te::AuxSendPlugin* addSend (te::AudioTrack& source, te::AudioTrack& fx);
    void removeSend (te::AudioTrack& source, int bus);

    // ---- automation: volume, pan and sends
    static juce::Array<te::AutomatableParameter*> automationParams (te::AudioTrack&);
    juce::String paramName (te::AutomatableParameter&) const;

    // ---- copy / paste of clips (kept as copies, so cut works too)
    void copyClips (const juce::Array<te::Clip*>&);
    bool hasClipboard() const                       { return ! clipboard.empty(); }
    juce::Array<te::Clip*> paste (te::TimePosition at, te::AudioTrack* firstTrack);

    // ---- tempo / time signature changes along the song
    struct TempoMark { double beat; double bpm; int num, den; bool first; };
    std::vector<TempoMark> tempoMarks() const;
    void setTempoMark (double beat, double bpm, int num, int den);      // adds or changes the change at that beat
    void removeTempoMark (double beat);
    double moveTempoMark (double beat, int bar);                        // to the start of that bar (from 1); returns its new beat

    // ---- export
    struct ExportOptions
    {
        juce::File file;                 // for one file per track this is the base name; each track adds " - <track>"
        juce::String format = "WAV";     // WAV, FLAC or OGG
        int bitDepth = 24;
        double sampleRate = 48000.0;
        bool loopOnly = false, perTrack = false, normalise = false;
        double tailSeconds = 2.0;
    };
    juce::StringArray exportAudio (const ExportOptions&);              // returns the files written (replaces files of the same name)
    juce::Array<juce::File> exportTargets (const ExportOptions&) const;
    std::vector<std::pair<te::AudioTrack*, juce::File>> stemFiles (const juce::File& base) const; // the files an export would write

    // ---- crash recovery
    juce::File autosaveFile() const                 { return file.withFileExtension ("autosave" + juce::String (te::editFileSuffix)); }
    bool openRecovered (const juce::File& projectFile);                 // opens the autosave copy in place of the project

    std::function<void()> onEditChanged;             // a different project was loaded
    std::function<void()> onLookChanged;             // a setting that changes how things are drawn
    std::function<void()> onEditAboutToChange;       // the current project is about to be deleted: let go of it
    juce::String lastError;                          // why the last open() or saveAs() failed
    juce::String startupNote;                        // something to tell you once the window is up
    bool pluginsOff = false;                         // safe start: VST3 plugins aren't loaded this session
    te::EditItemID liveMidiTrack;                    // the track the MIDI keyboard should play
    int minutesSinceBackup = 0;

    // After a crash: write what's in memory to the backup file. Only touches the project data, never plugins.
    static void emergencySave() noexcept;

private:
    std::unique_ptr<te::Edit> editPtr;
    juce::File file;
    struct HoldTimer : public juce::Timer { Session& s; explicit HoldTimer (Session& x) : s (x) {} void timerCallback() override { s.holdPlayhead(); } };
    HoldTimer holdTimer { *this };
    // The engine won't move a track between inputs while one of them is writing a take (a track added mid-take), and
    // while it renders (an export, a freeze) there are no inputs at all. applyInputs() starts this when it couldn't
    // do its work, and it tries again until every track is on its input.
    juce::TimedCallback inputsRetry { [this]
    {
        if (editPtr == nullptr)                 inputsRetry.stopTimer();
        else if (! transport().isRecording())   applyInputs();
    } };
    te::TimePosition heldPlayhead;                   // where setPlayhead put it, while no sound is flowing
    te::Edit* heldFor = nullptr;
    friend class StressTest;
    struct FolderSync : public juce::AsyncUpdater { Session& s; explicit FolderSync (Session& x) : s (x) {} void handleAsyncUpdate() override { s.syncFolderOutputs(); } };
    FolderSync folderSync { *this };
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override;
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override;
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override;
    bool fresh = false;                              // a new project you haven't saved yet
    void swapEdit (std::unique_ptr<te::Edit> next, const juce::File& nextFile);

    void adopt (std::unique_ptr<te::Edit>, const juce::File&);
    te::Plugin::Ptr insert (te::AudioTrack&, te::Plugin::Ptr, int index);
    std::unique_ptr<te::Edit> loadProject (const juce::File&, const juce::File& as = {});     // a damaged file is put right first
    te::InputDeviceInstance* instanceOn (te::AudioTrack&) const;
    te::InputDeviceInstance* defaultMidiInput() const;
    bool applyingInputs = false;
    void applyMonoPlugin (te::AudioTrack&);
    void ensureHeadroom (te::AudioTrack*, bool olderProject);    // nullptr: the master
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;   // undo of mono / stereo or an input
    int numInputChannels() const;
    juce::String channelName (int) const;
    int inputChannelOf (te::AudioTrack&) const;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void handleAsyncUpdate() override;
    juce::Array<te::InputDeviceInstance*> instances (TrackKind) const;
    void timerCallback() override;                   // autosave to a backup file

    struct ClipCopy { juce::ValueTree state; int trackOffset; double beatOffset; bool audio; };
    std::vector<ClipCopy> clipboard;
};
