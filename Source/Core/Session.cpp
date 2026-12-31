#include "Session.h"
#include <map>
#include <set>
#include "MonoPlugin.h"
#include "CentrePlugin.h"
#include "Headroom.h"
#include "HitFinder.h"
#include "WavePeaks.h"
#include "AudioSetup.h"
#include "TrackColours.h"

static const juce::Identifier kindProp ("mydawKind");

static std::atomic<Session*> currentSession { nullptr };

// Mono / stereo and inputs, kept on each track (in the project): mono or stereo, the interface channel it records
// from, and whether it monitors. The interface's channels are paired only where a stereo track needs them.
static const juce::Identifier folderProp ("obsFolder"), foldedProp ("obsFolded");
static const juce::Identifier stereoProp ("obsStereo"), inputProp ("obsInput"), monitorProp ("obsMonitor");
static const juce::Identifier liveOffProp ("liveOff");       // (read by the engine: see applyInputs)

static int firstChannelOf (te::InputDeviceInstance* inst)
{
    if (inst != nullptr)
        if (auto* w = dynamic_cast<te::WaveInputDevice*> (&inst->getInputDevice()); w != nullptr && ! w->getChannels().empty())
            return (int) w->getChannels()[0].indexInDevice;
    return -1;
}

Session::Session (te::Engine& e, juce::PropertiesFile& s)
    : engine (e), settings (s), hits (std::make_unique<HitFinder> (e)),
      peaks (std::make_unique<WavePeaks> (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (APP_NAME " waveforms")))
{
    currentSession = this;
    startTimer (60 * 1000);
    engine.getDeviceManager().addChangeListener (this);
}

Session::~Session()
{
    engine.getDeviceManager().removeChangeListener (this);
    cancelPendingUpdate();
    stopTimer();
    inputsRetry.stopTimer();
    if (currentSession == this) currentSession = nullptr;
    swapEdit ({}, {});
}

// The project in use is let go, and the next one (if there is one) takes its place in the same breath: the session
// never points at nothing while the old project is being taken apart. (A plugin may run the app's timers and repaints
// while it closes. They must find a whole project, not none.)
void Session::swapEdit (std::unique_ptr<te::Edit> next, const juce::File& nextFile)
{
    std::unique_ptr<te::Edit> old;
    juce::File temp;
    const auto dir = file.getParentDirectory();
    const bool wasFresh = fresh;
    if (editPtr != nullptr)
    {
        if (onEditAboutToChange) onEditAboutToChange();       // the UI lets go of clips, tracks and plugins first
        editPtr->state.removeListener (this);
        cancelPendingUpdate();
        inputsRetry.stopTimer();
        transport().stop (false, true);
        temp = editPtr->getTempDirectory (false);         // the engine's scratch files for this project
        old = std::move (editPtr);
    }
    editPtr = std::move (next);
    file = nextFile;
    fresh = false;
    if (old == nullptr)
        return;
    old.reset();                                           // plugin windows of the old project close with it

    // A new project that was never saved and has nothing recorded or imported in it: don't leave an empty
    // "Untitled" folder behind every time.
    if (wasFresh && dir.getParentDirectory() == projectsFolder() && dir.getFileName().startsWith ("Untitled"))
    {
        bool onlyProjectFiles = true;
        for (auto& f : dir.findChildFiles (juce::File::findFiles, true))
            if (! f.hasFileExtension (te::editFileSuffix)) { onlyProjectFiles = false; break; }
        if (onlyProjectFiles)
        {
            dir.deleteRecursively();
            if (temp.isDirectory() && temp.getFileName().startsWith ("edit_"))
                temp.deleteRecursively();                  // its waveform caches go too
        }
    }
}

void Session::emergencySave() noexcept
{
    auto* s = currentSession.load();
    if (s == nullptr || s->editPtr == nullptr || s->file == juce::File())
        return;
    // the project data only (no flushState: that would ask the plugins, and one of them may be what crashed)
    if (auto xml = s->editPtr->state.createXml())
        xml->writeTo (s->autosaveFile());
}

juce::File Session::projectsFolder()
{
    auto f = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (APP_NAME).getChildFile ("Projects");
    f.createDirectory();
    return f;
}

juce::File Session::lastProject() const
{
    return juce::File (settings.getValue ("lastProject"));
}

void Session::adopt (std::unique_ptr<te::Edit> newEdit, const juce::File& f)
{
    swapEdit (std::move (newEdit), f);
    editPtr->playInStopEnabled = true;        // meters and live input keep running while stopped
    editPtr->setCountInMode ((te::Edit::CountIn) settings.getIntValue ("countIn", 0));
    editPtr->getAutomationRecordManager().setReadingAutomation (true);
    editPtr->getTransport().ensureContextAllocated();
    editPtr->state.addListener (this);
    for (auto* t : tracks())
    {
        // projects from before the mono/stereo switch: an audio track holding stereo files stays stereo
        if (kindOf (*t) == TrackKind::audio && ! t->state.hasProperty (stereoProp))
        {
            bool stereoFiles = false;
            for (auto* c : t->getClips())
                if (auto* w = dynamic_cast<te::WaveAudioClip*> (c); w != nullptr && w->getAudioFile().getNumChannels() > 1)
                    stereoFiles = true;
            t->state.setProperty (stereoProp, stereoFiles, nullptr);
        }
        applyMonoPlugin (*t);
        ensureHeadroom (t, true);
        if (kindOf (*t) == TrackKind::fx)
            t->setSoloIsolate (true);                     // solo never mutes the effects a soloed track sends to
    }
    // an FX track without the stage that takes its bus's sound (a damaged file): it gets one, on a bus of its own
    for (auto* t : fxTracks())
        if (busOf (*t) < 0)
            if (auto ret = editPtr->getPluginCache().createNewPlugin (te::AuxReturnPlugin::xmlTypeName, {}))
            {
                if (auto* ar = dynamic_cast<te::AuxReturnPlugin*> (ret.get()))
                    ar->busNumber = freeBus (t);
                t->pluginList.insertPlugin (ret, 0, nullptr);
                editPtr->setAuxBusName (busOf (*t), t->getName());
            }
    // two FX tracks on one bus (a copy made before copies got their own): each gets its own, the first keeps it
    {
        std::set<int> taken;
        for (auto* t : fxTracks())
            for (auto* p : t->pluginList.getPlugins())
                if (auto* ar = dynamic_cast<te::AuxReturnPlugin*> (p))
                {
                    if (taken.count (ar->busNumber.get()) > 0)
                    {
                        ar->busNumber = freeBus (t);
                        editPtr->setAuxBusName (ar->busNumber, t->getName());
                    }
                    taken.insert (ar->busNumber.get());
                }
    }
    for (auto* t : tracks())
    {
        // a track in a folder that's gone (or isn't one): back out on its own
        if (t->state.hasProperty (folderProp))
        {
            if (auto* folder = folderOf (*t)) { if (t->getOutput().getDestinationTrack() != folder) t->getOutput().setOutputToTrack (folder); }
            else { t->state.removeProperty (folderProp, nullptr); t->getOutput().setOutputToDefaultDevice (false); }
        }
    }
    ensureHeadroom (nullptr, true);
    editPtr->clickTrackEmphasiseBars = true;              // the metronome accents beat 1
    applyInputs();
    editPtr->getUndoManager().clearUndoHistory();        // nothing to undo in a project that just opened

    rememberRecent (f);

    settings.setValue ("lastProject", file.getFullPathName());
    settings.saveIfNeeded();

    if (onEditChanged) onEditChanged();
    sendChangeMessage();
}

void Session::newProject()
{
    auto dir = projectsFolder().getNonexistentChildFile ("Untitled", {}, false);
    dir.createDirectory();
    auto f = dir.getChildFile (dir.getFileName() + te::editFileSuffix);

    auto e = te::createEmptyEdit (engine, f);
    e->tempoSequence.getTempo (0)->setBpm (120.0);
    e->tempoSequence.getTimeSig (0)->setStringTimeSig ("4/4");
    if (auto mv = e->getMasterVolumePlugin()) mv->setVolumeDb (0.0f);     // master at 0 dB
    e->clickTrackEmphasiseBars = true;                                      // the metronome accents beat 1
    adopt (std::move (e), f);
    for (auto* t : tracks())                 // the engine's empty project comes with default tracks: start clean
        editPtr->deleteTrack (t);
    editPtr->getUndoManager().clearUndoHistory();
    te::EditFileOperations (*editPtr).save (false, true, false);
    fresh = true;
}

// A quick look at the start of the file: a damaged or foreign file is refused instead of half-loaded.
static bool looksLikeProject (const juce::File& f, juce::String& why)
{
    juce::FileInputStream in (f);
    if (! in.openedOk())
    {
        why = "The file can't be read.";
        return false;
    }
    juce::HeapBlock<char> head (8193, true);
    auto n = in.read (head.get(), 8192);
    if (n <= 0 || ! juce::String::fromUTF8 (head.get(), (int) n).contains ("<EDIT"))
    {
        why = "It isn't a project file, or it is damaged.";
        return false;
    }
    return true;
}

// A damaged or hand-edited file, put right before the engine builds a project from it. What's fixed is what would
// make the engine hang or misbehave: an automation point years away (it works through every moment up to it),
// tempos and time signatures that can't be (the app itself only makes 20-300 BPM and n/d with n 1-32, d a power
// of two up to 32), and parts at impossible times. Nothing in a file the app wrote itself is touched.
static void repairFileState (juce::ValueTree edit)
{
    const double maxT = te::Edit::maximumLength;
    auto num = [] (const juce::ValueTree& v, const juce::Identifier& id) { return (double) v[id]; };
    auto real = [] (double x) { return std::isfinite (x); };

    // IDs. Everything is told apart by its ID, and the engine counts on from the highest one for each new thing.
    //  - Two things with the same ID (a part and a plugin, two plugins on two tracks...): something meant for one
    //    (an automation lane, an edit) could land on the other. The later one gets a new ID of its own.
    //  - An ID that can't be (negative, or far beyond anything the app counts to): counting on from it wraps round
    //    to the start, and the things made after that get IDs that are already taken. It gets a new ID too, and what
    //    points at it (its input, the tracks in its folder) follows.
    // (The app never writes either.)
    {
        constexpr juce::uint64 sane = 1000000000000000ull;
        auto rawOf = [] (const juce::var& v) { return (juce::uint64) te::EditItemID::fromVar (v).getRawID(); };
        juce::uint64 highest = 1000;
        for (auto id : te::EditItemID::findAllIDs (edit))
            if ((juce::uint64) id.getRawID() < sane) highest = juce::jmax (highest, (juce::uint64) id.getRawID());
        std::set<juce::uint64> seen;
        std::map<juce::uint64, juce::var> moved;         // an ID that couldn't be -> the one its owner has now
        std::function<void (juce::ValueTree)> each = [&] (juce::ValueTree v)
        {
            if (v.hasProperty (te::IDs::id))
                if (const auto id = rawOf (v[te::IDs::id]); id != 0 && (id >= sane || ! seen.insert (id).second))
                {
                    const auto fresh = te::EditItemID::fromRawID (++highest);
                    if (id >= sane) moved.emplace (id, fresh.toVar());
                    fresh.writeID (v, nullptr);
                }
            if (v.hasProperty (te::IDs::groupID) && rawOf (v[te::IDs::groupID]) >= sane)
                v.removeProperty (te::IDs::groupID, nullptr);          // (the app makes no groups)
            for (auto c : v) each (c);
        };
        each (edit);
        // what pointed at one of those (the properties the engine keeps IDs in, and a track's folder)
        std::function<void (juce::ValueTree)> point = [&] (juce::ValueTree v)
        {
            for (auto& name : { te::IDs::targetID, te::IDs::sourceTrack, te::IDs::currentAutoParamPluginID, te::IDs::pluginID,
                                te::IDs::src, te::IDs::dst, folderProp })
                if (v.hasProperty (name))
                    if (auto it = moved.find (rawOf (v[name])); it != moved.end())
                        v.setProperty (name, it->second, nullptr);
            for (auto c : v) point (c);
        };
        if (! moved.empty())
            point (edit);
    }

    // tempo, time signature and key changes: at real places (one at the start), one per place, values in range
    auto marksOf = [&] (juce::ValueTree parent, const juce::Identifier& type)
    {
        juce::Array<juce::ValueTree> marks;
        for (auto c : parent) if (c.hasType (type)) marks.add (c);
        auto beat = [&] (const juce::ValueTree& m) { return num (m, te::IDs::startBeat); };
        for (int i = marks.size(); --i >= 0;)
            if (marks.size() > 1 && (! real (beat (marks[i])) || beat (marks[i]) < 0.0))
                { parent.removeChild (marks[i], nullptr); marks.remove (i); }
        std::sort (marks.begin(), marks.end(), [&] (const juce::ValueTree& x, const juce::ValueTree& y) { return beat (x) < beat (y); });
        for (int i = marks.size(); --i > 0;)
            if (beat (marks[i]) <= beat (marks[i - 1])) { parent.removeChild (marks[i], nullptr); marks.remove (i); }
        if (! marks.isEmpty() && beat (marks[0]) != 0.0) marks.getReference (0).setProperty (te::IDs::startBeat, 0.0, nullptr);
        return marks;
    };
    auto fixNumber = [&] (juce::ValueTree m, const juce::Identifier& id, double lo, double hi, double fallback)
    {
        const double x = num (m, id);
        if (m.hasProperty (id) && (! real (x) || x < lo || x > hi)) m.setProperty (id, real (x) ? juce::jlimit (lo, hi, x) : fallback, nullptr);
    };
    auto tempos = edit.getChildWithName (te::IDs::TEMPOSEQUENCE);
    for (auto m : marksOf (tempos, te::IDs::TEMPO))
    {
        fixNumber (m, te::IDs::bpm, te::TempoSetting::minBPM, te::TempoSetting::maxBPM, 120.0);
        fixNumber (m, te::IDs::curve, -1.0, 1.0, 0.0);
    }
    for (auto m : marksOf (tempos, te::IDs::TIMESIG))
    {
        const int n = (int) m[te::IDs::numerator], d = (int) m[te::IDs::denominator];
        if (m.hasProperty (te::IDs::numerator) && (n < 1 || n > 32)) m.setProperty (te::IDs::numerator, 4, nullptr);
        if (m.hasProperty (te::IDs::denominator) && d != 1 && d != 2 && d != 4 && d != 8 && d != 16 && d != 32) m.setProperty (te::IDs::denominator, 4, nullptr);
    }
    for (auto m : marksOf (edit.getChildWithName (te::IDs::PITCHSEQUENCE), te::IDs::PITCH))
        if (const double p = num (m, te::IDs::pitch); m.hasProperty (te::IDs::pitch) && (! real (p) || p < 0.0 || p > 127.0))
            m.setProperty (te::IDs::pitch, 60, nullptr);     // a key that can't be: C

    // automation points and parts at times that can't be
    std::function<void (juce::ValueTree)> walk = [&] (juce::ValueTree v)
    {
        for (int i = v.getNumChildren(); --i >= 0;)
        {
            auto c = v.getChild (i);
            if (c.hasType (te::IDs::POINT))
            {
                const double t = num (c, te::IDs::t);
                if (! real (t) || t < 0.0 || t > maxT || ! real (num (c, te::IDs::v)))
                    v.removeChild (i, nullptr);
                continue;
            }
            if (te::Clip::isClipState (c))
            {
                const double start = num (c, te::IDs::start), length = num (c, te::IDs::length), offset = num (c, te::IDs::offset);
                if (! real (start) || ! real (length) || ! real (offset) || start < 0.0 || length < 0.0 || start + length > maxT)
                {
                    v.removeChild (i, nullptr);
                    continue;
                }
            }
            walk (c);
        }
    };
    walk (edit);
}

// (as: the file the project is from now on, when that isn't the one read: a backup recovered as the project.
// Saving, and finding the audio, go by it.)
std::unique_ptr<te::Edit> Session::loadProject (const juce::File& f, const juce::File& as)
{
    auto state = te::loadEditFromFile (engine, f, te::ProjectItemID {});
    if (! state.isValid())
        return {};
    repairFileState (state);
    auto id = te::ProjectItemID::fromProperty (state, te::IDs::projectID);
    if (! id.isValid())
        id = te::ProjectItemID::createNewID (0);
    const auto is = as != juce::File() ? as : f;
    return te::Edit::createEdit (te::Edit::Options { engine, state, id, te::Edit::forEditing, nullptr,
                                                     te::Edit::getDefaultNumUndoLevels(), [is] { return is; }, {} });
}

bool Session::open (const juce::File& f)
{
    lastError = {};
    if (! f.existsAsFile())
    {
        lastError = "The file isn't there any more.";
        return false;
    }

    if (! looksLikeProject (f, lastError))
        return false;

    auto e = loadProject (f);
    if (e == nullptr)
    {
        lastError = "It is damaged and couldn't be read.";
        return false;
    }

    adopt (std::move (e), f);
    return true;
}

void Session::rememberRecent (const juce::File& f)
{
    auto recent = juce::StringArray::fromLines (settings.getValue ("recent"));
    recent.removeString (f.getFullPathName());
    recent.insert (0, f.getFullPathName());
    recent.removeEmptyStrings();
    while (recent.size() > 20) recent.remove (20);
    settings.setValue ("recent", recent.joinIntoString ("\n"));
    auto hidden = juce::StringArray::fromLines (settings.getValue ("startHidden"));   // taken off the start window, now back
    if (hidden.contains (f.getFullPathName()))
    {
        hidden.removeString (f.getFullPathName());
        settings.setValue ("startHidden", hidden.joinIntoString ("\n"));
    }
}

bool Session::save()
{
    if (editPtr == nullptr || ! te::EditFileOperations (*editPtr).save (true, true, false))
        return false;
    fresh = false;
    rememberRecent (file);
    autosaveFile().deleteFile();             // the backup is only needed while there are unsaved changes
    return true;
}

// From here on the project is the new file: saving goes there, and so do new recordings. The project finds its
// audio from where its file is, so when it's saved to another folder the audio in its own folder is copied along
// (to the same place under the new folder; nothing already there is overwritten) and audio kept elsewhere is
// pointed at by its full path. The new project stands on its own; the old one stays as it was.
bool Session::saveAs (const juce::File& newFile)
{
    lastError = {};
    if (editPtr == nullptr)
        return false;
    if (newFile == file)
        return save();
    const auto oldDir = file.getParentDirectory(), newDir = newFile.getParentDirectory();
    std::vector<std::pair<juce::ValueTree, juce::String>> rewrites;        // references that change, and what to

    if (newDir != oldDir)
    {
        if (! newDir.createDirectory())
        {
            lastError = "The folder couldn't be made:\n" + newDir.getFullPathName();
            return false;
        }
        std::map<juce::String, juce::File> copied;                             // each file once, however many parts use it
        bool ok = true;
        std::function<void (juce::ValueTree)> walk = [&] (juce::ValueTree v)
        {
            const auto src = v[te::IDs::source].toString();
            if (src.isNotEmpty() && ! juce::File::isAbsolutePath (src))
                if (auto f = te::SourceFileReference::findFileFromString (*editPtr, src); f.existsAsFile())
                {
                    if (! f.isAChildOf (oldDir))
                        rewrites.push_back ({ v, f.getFullPathName() });
                    else
                    {
                        auto& dest = copied[f.getFullPathName()];
                        if (dest == juce::File())
                        {
                            dest = newDir.getChildFile (f.getRelativePathFrom (oldDir));
                            if (! (dest.existsAsFile() && dest.getSize() == f.getSize() && dest.hasIdenticalContentTo (f)))
                            {
                                if (dest.exists()) dest = dest.getNonexistentSibling();
                                dest.getParentDirectory().createDirectory();
                                if (! f.copyFileTo (dest)) ok = false;
                            }
                        }
                        if (dest.getRelativePathFrom (newDir) != f.getRelativePathFrom (oldDir))
                            rewrites.push_back ({ v, dest.getRelativePathFrom (newDir) });
                    }
                }
            for (auto c : v) walk (c);
        };
        walk (editPtr->state);
        if (! ok)
        {
            lastError = "The project's audio couldn't be copied to the new folder (is the drive full?):\n" + newDir.getFullPathName();
            return false;
        }
    }

    auto oldRetriever = editPtr->editFileRetriever;
    editPtr->editFileRetriever = [newFile] { return newFile; };
    std::vector<juce::String> before;
    for (auto& [v, to] : rewrites)
    {
        before.push_back (v[te::IDs::source].toString());
        v.setProperty (te::IDs::source, to, nullptr);
    }
    if (! te::EditFileOperations (*editPtr).save (false, true, false))
    {
        for (size_t i = 0; i < rewrites.size(); ++i)                           // not saved: everything as it was
            rewrites[i].first.setProperty (te::IDs::source, before[i], nullptr);
        editPtr->editFileRetriever = oldRetriever;
        lastError = "The file couldn't be written:\n" + newFile.getFullPathName();
        return false;
    }
    editPtr->sendSourceFileUpdate();          // the parts look for their audio from the new place
    fresh = false;

    file = newFile;
    rememberRecent (file);
    settings.setValue ("lastProject", file.getFullPathName());
    sendChangeMessage();
    return true;
}

void Session::timerCallback()
{
    // A backup next to the project, written without touching the "unsaved changes" state (Settings > General > Autosave).
    const int every = settings.getIntValue ("autosaveMinutes", 5);
    if (every <= 0 || ++minutesSinceBackup < every)
        return;
    minutesSinceBackup = 0;
    if (editPtr != nullptr && ! editPtr->isRendering()
        && editPtr->hasChangedSinceSaved() && file != juce::File())
        te::EditFileOperations (*editPtr).writeToFile (file.withFileExtension ("autosave" + juce::String (te::editFileSuffix)), false);
}

//==============================================================================
bool Session::isFolder (const te::Track& t)
{
    return t.state.getProperty (kindProp).toString() == "folder";
}

TrackKind Session::kindOf (const te::AudioTrack& t)
{
    auto k = t.state.getProperty (kindProp).toString();
    return k == "inst" ? TrackKind::instrument : k == "fx" ? TrackKind::fx : k == "folder" ? TrackKind::folder : TrackKind::audio;
}

te::AudioTrack* Session::addTrack (TrackKind kind, int insertIndex, juce::String name)
{
    auto all = tracks();
    te::Track* preceding = nullptr;

    if (insertIndex < 0 || insertIndex >= all.size())
        preceding = te::getTopLevelTracks (*editPtr).getLast();
    else if (insertIndex > 0)
        preceding = all[insertIndex - 1];

    auto t = editPtr->insertNewAudioTrack (te::TrackInsertPoint (nullptr, preceding), nullptr);
    if (t == nullptr)
        return nullptr;

    if (name.isEmpty())
    {
        // the first free "Audio N" (the design's rule)
        const juce::String base = kind == TrackKind::instrument ? "Instrument " : kind == TrackKind::fx ? "FX " : kind == TrackKind::folder ? "Folder " : "Audio ";
        auto taken = [&] (const juce::String& nm) { for (auto* x : all) if (x->getName() == nm) return true; return false; };
        int n = 1;
        while (taken (base + juce::String (n))) ++n;
        name = base + juce::String (n);
    }

    t->setName (name);
    t->state.setProperty (kindProp, kind == TrackKind::instrument ? "inst" : kind == TrackKind::fx ? "fx"
                                    : kind == TrackKind::folder ? "folder" : "audio", &editPtr->getUndoManager());

    ensureHeadroom (t.get(), false);                      // the fader reaches +12 dB; a new track starts at 0 dB


    if (kind == TrackKind::fx)
    {
        t->setSoloIsolate (true);                         // solo never mutes the effects a soloed track sends to
        // an FX track takes its sound from its own bus; tracks send to it
        const int bus = freeBus (t.get());
        if (auto ret = editPtr->getPluginCache().createNewPlugin (te::AuxReturnPlugin::xmlTypeName, {}))
        {
            if (auto* ar = dynamic_cast<te::AuxReturnPlugin*> (ret.get()))
                ar->busNumber = bus;
            t->pluginList.insertPlugin (ret, 0, nullptr);
        }
        editPtr->setAuxBusName (bus, name);
        return t.get();
    }

    if (kind == TrackKind::audio)
    {
        // mono, on the first input channel no other track uses yet (or input 1)
        std::set<int> used;
        for (auto* o : all)
            if (o != t.get() && kindOf (*o) == TrackKind::audio)
                if (auto c = inputChannelOf (*o); c >= 0) { used.insert (c); if (isStereo (*o)) used.insert (c | 1); }
        const int n = numInputChannels();
        int pick = n > 0 ? 0 : -1;
        for (int c = 0; c < n; ++c)
            if (used.count (c) == 0) { pick = c; break; }
        t->state.setProperty (stereoProp, false, nullptr);
        t->state.setProperty (inputProp, pick, nullptr);
        applyMonoPlugin (*t);
        applyInputs();
    }
    else if (kind == TrackKind::instrument)
    {
        t->state.setProperty (stereoProp, true, nullptr);
        applyMonoPlugin (*t);
    }
    else if (kind == TrackKind::folder)
    {
        // a colour of its own straight away, so it's clear which tracks are in which folder
        static const int order[] = { 7, 6, 4, 1, 8, 3, 2, 5, 0, 9 };
        std::set<juce::uint32> used;
        for (auto* x : all) if (isFolder (*x)) used.insert (x->getColour().getARGB());
        auto pick = TrackColours::list[order[0]];
        for (int i : order)
            if (used.count (TrackColours::list[i].getARGB()) == 0) { pick = TrackColours::list[i]; break; }
        t->setColour (pick);
    }

    return t.get();
}

void Session::setPlayhead (te::TimePosition t)
{
    if (editPtr == nullptr) return;
    transport().setPosition (t);
    const bool soundFlowing = audio != nullptr && audio->running();
    heldPlayhead = t;
    heldFor = soundFlowing ? nullptr : editPtr.get();
    if (heldFor != nullptr && ! holdTimer.isTimerRunning())
        holdTimer.startTimerHz (20);                 // more often than the engine would put it back
}

void Session::holdPlayhead()
{
    // No sound flowing: the engine never takes the new place, and a moment later it puts the playhead back where it
    // was. Saying where it is again (a few times a second) keeps it where you put it.
    if (heldFor == nullptr || editPtr == nullptr || heldFor != editPtr.get()) { heldFor = nullptr; holdTimer.stopTimer(); return; }
    auto& tc = transport();
    if (heldFor != editPtr.get() || (audio != nullptr && audio->running()) || tc.isPlaying() || tc.isRecording())
    {
        heldFor = nullptr;
        holdTimer.stopTimer();
        return;
    }
    tc.setPosition (heldPlayhead);
}

//==============================================================================
static const juce::Identifier markersType ("OBSMARKERS"), markerType ("MARKER"), markerBeat ("beat"), markerName ("name");

std::vector<Session::Marker> Session::markers() const
{
    std::vector<Marker> out;
    if (editPtr == nullptr) return out;
    auto list = editPtr->state.getChildWithName (markersType);
    for (auto m : list)
        if (m.hasType (markerType))
            out.push_back ({ m, (double) m.getProperty (markerBeat), m.getProperty (markerName).toString() });
    std::stable_sort (out.begin(), out.end(), [] (const Marker& a, const Marker& b) { return a.beat < b.beat; });
    return out;
}

juce::ValueTree Session::addMarker (double beat, juce::String name)
{
    if (editPtr == nullptr) return {};
    auto* um = &editPtr->getUndoManager();
    mark ("Add marker");
    auto list = editPtr->state.getOrCreateChildWithName (markersType, um);
    if (name.trim().isEmpty())
    {
        // Marker 1, 2, 3... (the first number no marker uses)
        int n = 1;
        for (bool used = true; used; ++n)
        {
            used = false;
            for (auto& m : markers()) if (m.name == "Marker " + juce::String (n)) used = true;
            if (! used) break;
        }
        name = "Marker " + juce::String (n);
    }
    juce::ValueTree m (markerType);
    m.setProperty (markerBeat, juce::jmax (0.0, beat), nullptr);
    m.setProperty (markerName, name.trim().substring (0, 40), nullptr);
    list.appendChild (m, um);
    return m;
}

void Session::moveMarker (juce::ValueTree m, double beat, bool ownUndoStep)
{
    if (editPtr == nullptr || ! m.isValid()) return;
    if (ownUndoStep) mark ("Move marker");
    m.setProperty (markerBeat, juce::jmax (0.0, beat), &editPtr->getUndoManager());
}

void Session::renameMarker (juce::ValueTree m, const juce::String& name)
{
    if (editPtr == nullptr || ! m.isValid() || name.trim().isEmpty() || name.trim() == m.getProperty (markerName).toString()) return;
    mark ("Rename marker");
    m.setProperty (markerName, name.trim().substring (0, 40), &editPtr->getUndoManager());
}

void Session::removeMarker (juce::ValueTree m)
{
    if (editPtr == nullptr || ! m.isValid()) return;
    mark ("Delete marker");
    auto parent = m.getParent();
    if (parent.isValid()) parent.removeChild (m, &editPtr->getUndoManager());
}

int Session::nameTakes (const std::set<te::EditItemID>& before)
{
    static const juce::Identifier takesProp ("obsTakes"), takeProp ("obsTake");
    int named = 0;
    for (auto* t : tracks())
    {
        const auto name = t->getName();
        for (auto* c : t->getClips())
        {
            auto* w = dynamic_cast<te::WaveAudioClip*> (c);
            if (w == nullptr || before.count (c->itemID) != 0 || c->state.hasProperty (takeProp)
                || ! c->getName().contains (" Recording "))            // (the engine's name for a new recording: not an import)
                continue;
            // the count so far: kept on the track; for a project from before, the highest take its parts are named after
            if (! t->state.hasProperty (takesProp))
            {
                int most = 0;
                for (auto* o : t->getClips())
                    if (o != c)
                    {
                        const auto n = o->getName();
                        if (n.startsWith (name + ": "))                    most = juce::jmax (most, n.fromLastOccurrenceOf (": ", false, false).getIntValue());
                        else if (n.startsWith (name + " Recording "))      most = juce::jmax (most, n.fromLastOccurrenceOf (" ", false, false).getIntValue());
                    }
                t->state.setProperty (takesProp, most, nullptr);
            }
            // a loop recording holds one take per pass: it counts them all, and shows the last
            const int passes = w->hasAnyTakes() ? juce::jmax (1, w->getNumTakes (false)) : 1;
            const int number = (int) t->state[takesProp] + passes;
            t->state.setProperty (takesProp, number, nullptr);       // (not undone: a number is never given twice)
            c->state.setProperty (takeProp, number, nullptr);
            c->setName (name + ": " + juce::String (number));          // (part of the take's undo step)
            // a mono track that shares a stereo pair of inputs recorded both: its take plays only its own input
            if (kindOf (*t) == TrackKind::audio && ! isStereo (*t))
                if (auto* inst = instanceOn (*t))
                    if (auto* wd = dynamic_cast<te::WaveInputDevice*> (&inst->getInputDevice()); wd != nullptr && wd->isStereoPair())
                    {
                        const bool right = (inputChannelOf (*t) & 1) != 0;
                        w->setLeftChannelActive (! right);
                        w->setRightChannelActive (right);
                    }
            ++named;
        }
    }
    if (named > 0) sendChangeMessage();
    return named;
}

void Session::renameTrack (te::AudioTrack& t, juce::String newName)
{
    newName = newName.trim().substring (0, 40);
    const auto old = t.getName();
    if (newName.isEmpty() || newName == old)
        return;
    mark ("Rename track");
    // the parts named after the track (its recordings: "Audio 1 Recording 2") take the new name too
    for (auto* c : t.getClips())
    {
        const auto n = c->getName();
        if (n == old)                     c->setName (newName);
        else if (n.startsWith (old + " ") || n.startsWith (old + ":")) c->setName (newName + n.substring (old.length()));
    }
    t.setName (newName);
    if (kindOf (t) == TrackKind::fx)
        editPtr->setAuxBusName (busOf (t), newName);
    sendChangeMessage();
}

void Session::deleteTrack (te::AudioTrack& t)
{
    if (transport().isRecording())
        transport().stop (false, false);          // finish the take first: never pull a track out from under a recording
    if (kindOf (t) == TrackKind::folder)
        for (auto* c : tracksIn (t))
            takeOutOfFolder (*c, false);          // a folder goes; the tracks in it stay
    else if (folderOf (t) != nullptr)
        t.getOutput().setOutputToDefaultDevice (false);
    // an FX track goes with the sends to it (left behind, they'd reach the next FX track given its bus)
    if (kindOf (t) == TrackKind::fx)
        if (const int bus = busOf (t); bus >= 0)
            for (auto* other : tracks())
                if (other != &t)
                    if (auto* send = sendTo (*other, bus))
                        send->deleteFromParent();
    for (auto* inst : editPtr->getAllInputDevices())
        if (te::isOnTargetTrack (*inst, t, 0))
            [[maybe_unused]] auto r = inst->removeTarget (t.itemID, &editPtr->getUndoManager());

    editPtr->deleteTrack (&t);
}

//==============================================================================
te::AudioTrack* Session::folderOf (const te::AudioTrack& t) const
{
    if (editPtr == nullptr || ! t.state.hasProperty (folderProp)) return nullptr;
    auto id = te::EditItemID::fromVar (t.state.getProperty (folderProp));
    // looked up in place (no list built): this runs for every track on every repaint
    auto* x = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*editPtr, id));
    return x != nullptr && x != &t && isFolder (*x) ? x : nullptr;
}

juce::Array<te::AudioTrack*> Session::tracksIn (const te::AudioTrack& folder) const
{
    juce::Array<te::AudioTrack*> out;
    if (editPtr == nullptr || kindOf (folder) != TrackKind::folder) return out;
    const auto id = folder.itemID.toVar();
    for (auto* x : tracks())
        if (x != &folder && x->state.getProperty (folderProp) == id) out.add (x);
    return out;
}

void Session::moveTrack (te::AudioTrack& t, te::AudioTrack* after, bool intoFolder)
{
    if (editPtr == nullptr || after == &t) return;
    juce::Array<te::AudioTrack*> moving { &t };
    if (isFolder (t)) moving.addArray (tracksIn (t));
    if (after != nullptr && moving.contains (after)) return;          // onto itself (or into its own folder)

    te::AudioTrack* joins = nullptr;
    if (after != nullptr)
    {
        auto* f = isFolder (*after) ? after : folderOf (*after);
        if (f != nullptr && isFolded (*f))
        {
            after = f;                                                // under a folded folder: after the tracks in it
            for (auto* c : tracksIn (*f)) after = c;
        }
        else if (f != nullptr && (isFolder (t) || ! intoFolder))
        {
            after = f;                                                // below the folder's tracks (a folder never goes inside one)
            for (auto* c : tracksIn (*f)) if (! moving.contains (c)) after = c;
        }
        else if (f != nullptr)
            joins = f;                                                // under an open folder's row or one of its tracks: into it
    }

    mark ("Move track");
    auto* um = &editPtr->getUndoManager();
    // straight in the project's list of tracks (the engine's own move puts "to the top" in the wrong place when
    // the project has other things before its first track)
    auto moveAfter = [this, um] (te::AudioTrack& m, te::Track* prev)
    {
        auto parent = m.state.getParent();
        const int cur = parent.indexOf (m.state);
        if (cur < 0) return;
        int target = -1;
        if (prev != nullptr)
        {
            const int p = parent.indexOf (prev->state);
            if (p < 0) return;
            target = p < cur ? p + 1 : p;
        }
        else
        {
            auto all = tracks();
            const int first = all.isEmpty() ? cur : parent.indexOf (all.getFirst()->state);
            target = first < cur ? first : cur;                       // where the first track is now
        }
        if (target >= 0 && target != cur)
            parent.moveChild (cur, target, um);
    };
    te::Track* prev = after;
    for (auto* m : moving)
    {
        moveAfter (*m, prev);
        prev = m;
    }
    if (! isFolder (t))
    {
        if (joins != nullptr && folderOf (t) != joins)
        {
            t.state.setProperty (folderProp, joins->itemID.toVar(), um);
            t.getOutput().setOutputToTrack (joins);
        }
        else if (joins == nullptr && folderOf (t) != nullptr)
        {
            t.state.removeProperty (folderProp, um);
            t.getOutput().setOutputToDefaultDevice (false);
        }
    }
    folderSync.triggerAsyncUpdate();                                  // the track numbers moved: the routing follows
    sendChangeMessage();
}

bool Session::isHidden (const te::AudioTrack& t) const
{
    auto* f = folderOf (t);
    return f != nullptr && isFolded (*f);
}

bool Session::isFolded (const te::AudioTrack& folder) const
{
    return (bool) folder.state.getProperty (foldedProp, false);
}

void Session::setFolded (te::AudioTrack& folder, bool folded)
{
    folder.state.setProperty (foldedProp, folded, nullptr);      // a view choice: kept in the project, not an undo step
    sendChangeMessage();
}

void Session::putInFolder (te::AudioTrack& t, te::AudioTrack& folder, bool ownUndoStep)
{
    if (editPtr == nullptr || &t == &folder || kindOf (folder) != TrackKind::folder || kindOf (t) == TrackKind::folder) return;
    if (ownUndoStep) mark ("Put in folder");
    auto* um = &editPtr->getUndoManager();
    // under the folder, after the tracks already in it
    te::Track* after = &folder;
    for (auto* c : tracksIn (folder)) if (c != &t) after = c;
    if (after != &t)
        editPtr->moveTrack (&t, te::TrackInsertPoint (nullptr, after));
    t.state.setProperty (folderProp, folder.itemID.toVar(), um);
    t.getOutput().setOutputToTrack (&folder);                  // it plays through the folder
    if (isFolded (folder))
        folder.state.setProperty (foldedProp, false, nullptr); // open, so the track you just put there can be seen
    sendChangeMessage();
}

void Session::takeOutOfFolder (te::AudioTrack& t, bool ownUndoStep)
{
    auto* folder = folderOf (t);
    if (editPtr == nullptr || (folder == nullptr && ! t.state.hasProperty (folderProp))) return;
    if (ownUndoStep) mark ("Take out of folder");
    auto* um = &editPtr->getUndoManager();
    if (folder != nullptr)
    {
        // just below the folder's other tracks, so they stay together
        te::Track* after = folder;
        for (auto* c : tracksIn (*folder)) if (c != &t) after = c;
        if (after != &t)
            editPtr->moveTrack (&t, te::TrackInsertPoint (nullptr, after));
    }
    t.state.removeProperty (folderProp, um);
    t.getOutput().setOutputToDefaultDevice (false);
    sendChangeMessage();
}

te::AudioTrack* Session::newFolderWith (juce::Array<te::AudioTrack*> list)
{
    if (editPtr == nullptr) return nullptr;
    mark ("New folder");
    list.removeIf ([this] (te::AudioTrack* t) { return t == nullptr || kindOf (*t) == TrackKind::folder; });
    const auto all = tracks();
    int at = list.isEmpty() ? -1 : all.size();
    for (auto* t : list) at = juce::jmin (at, all.indexOf (t));
    auto* folder = addTrack (TrackKind::folder, at);             // where the first of them was
    if (folder == nullptr) return nullptr;
    std::sort (list.begin(), list.end(), [&all] (te::AudioTrack* a, te::AudioTrack* b) { return all.indexOf (a) < all.indexOf (b); });
    for (auto* t : list)
        putInFolder (*t, *folder, false);
    return folder;
}

// A bus no FX track (but this one) takes its sound from: each FX track has its own, so a send reaches only it.
// (The engine has 32; past that, the last is shared.)
int Session::freeBus (te::AudioTrack* except) const
{
    std::set<int> used;
    for (auto* f : fxTracks()) if (f != except) used.insert (busOf (*f));
    for (auto* t : tracks())                          // (a send left over from an FX track that's gone: not its bus either)
        for (auto* p : t->pluginList.getPlugins())
            if (auto* as = dynamic_cast<te::AuxSendPlugin*> (p); as != nullptr && t != except)
                used.insert (as->getBusNumber());
    int bus = 0;
    while (used.count (bus) && bus < 31) ++bus;
    return bus;
}

te::AudioTrack* Session::duplicateTrack (te::AudioTrack& t)
{
    auto copy = editPtr->copyTrack (&t, te::TrackInsertPoint (nullptr, &t));
    auto* at = dynamic_cast<te::AudioTrack*> (copy.get());
    if (at == nullptr)
        return nullptr;
    at->setName (t.getName() + " copy");
    // the copy is a track of its own: it doesn't monitor the input along with the original (the guitar would be
    // heard through both), and a copied FX track gets its own bus (or the original's sends would reach both)
    if (kindOf (*at) == TrackKind::audio) at->state.setProperty (monitorProp, false, nullptr);
    else at->state.removeProperty (monitorProp, nullptr);          // (an instrument copy plays the keyboard when selected)
    if (kindOf (*at) == TrackKind::fx)
        for (auto* p : at->pluginList.getPlugins())
            if (auto* ar = dynamic_cast<te::AuxReturnPlugin*> (p))
            {
                ar->busNumber = freeBus (at);
                editPtr->setAuxBusName (ar->busNumber, at->getName());
            }
    return at;
}

//==============================================================================
bool Session::canImport (const juce::File& f) const
{
    if (f.hasFileExtension ("mid;midi"))
        return true;
    return engine.getAudioFileFormatManager().readFormatManager.findFormatForFileExtension (f.getFileExtension()) != nullptr;
}

static juce::File copyIntoProject (const juce::File& src, const juce::File& projectFile)
{
    // Imported audio is copied next to the project so the project still works if the original moves.
    auto dir = projectFile.getParentDirectory().getChildFile ("Audio");
    if (src.isAChildOf (projectFile.getParentDirectory()))
        return src;
    dir.createDirectory();
    auto dest = dir.getChildFile (src.getFileName());
    // already there (imported before): used again. Only when it really is the same file: a new version of a bounce
    // has the same name and often the same length, and must not be mistaken for the old one.
    if (dest.existsAsFile() && dest.getSize() == src.getSize() && dest.hasIdenticalContentTo (src))
        return dest;
    dest = dest.getNonexistentSibling();
    return src.copyFileTo (dest) ? dest : src;
}

te::Clip* Session::importFile (const juce::File& f, te::AudioTrack& track, te::TimePosition at)
{
    const auto end = songEnd();
    if (at >= end)
        return nullptr;
    if (f.hasFileExtension ("mid;midi"))
    {
        juce::FileInputStream in (f);
        juce::MidiFile mf;
        if (! in.openedOk() || ! mf.readFrom (in) || mf.getTimeFormat() <= 0)
            return nullptr;

        const double tpq = mf.getTimeFormat();
        struct N { int pitch, vel; double start, len; };
        std::vector<N> notes;
        double endBeat = 0;

        for (int i = 0; i < mf.getNumTracks(); ++i)
        {
            juce::MidiMessageSequence seq (*mf.getTrack (i));
            seq.updateMatchedPairs();
            for (auto* ev : seq)
                if (ev->message.isNoteOn() && ev->noteOffObject != nullptr)
                {
                    auto s = ev->message.getTimeStamp() / tpq;
                    auto l = juce::jmax (1.0 / 64.0, ev->noteOffObject->message.getTimeStamp() / tpq - s);
                    notes.push_back ({ ev->message.getNoteNumber(), ev->message.getVelocity(), s, l });
                    endBeat = juce::jmax (endBeat, s + l);
                }
        }

        auto& ts = editPtr->tempoSequence;
        auto startBeat = ts.toBeats (at);
        auto beatsPerBar = (double) ts.getTimeSigAt (at).numerator * 4.0 / (double) ts.getTimeSigAt (at).denominator;
        auto lenBeats = juce::jmax (beatsPerBar, std::ceil (endBeat / beatsPerBar) * beatsPerBar);
        auto clip = createMidiClip (track, { at, juce::jmin (end, ts.toTime (startBeat + te::BeatDuration::fromBeats (lenBeats))) });
        if (clip == nullptr)
            return nullptr;

        clip->setName (f.getFileNameWithoutExtension());
        auto& list = clip->getSequence();
        for (auto& n : notes)
            list.addNote (n.pitch, te::BeatPosition::fromBeats (n.start), te::BeatDuration::fromBeats (n.len), n.vel, 0, nullptr);
        return clip;
    }

    auto src = copyIntoProject (f, file);
    te::AudioFile af (engine, src);
    if (! af.isValid())
        return nullptr;

    auto len = te::TimeDuration::fromSeconds (af.getLength());
    auto clip = track.insertWaveClip (f.getFileNameWithoutExtension(), src, { { at, juce::jmin (end, at + len) }, {} }, false);
    // a stereo file on a mono track would be squashed to mono: the track becomes stereo
    if (clip != nullptr && af.getNumChannels() > 1 && kindOf (track) == TrackKind::audio && ! isStereo (track))
        setStereo (track, true, false);         // part of the import's undo step
    return clip.get();
}

te::MidiClip* Session::createMidiClip (te::AudioTrack& track, te::TimeRange range)
{
    auto clip = track.insertMIDIClip (range, nullptr);
    if (clip != nullptr)
        clip->setName (track.getName());
    return clip.get();
}

juce::Array<te::Clip*> Session::splitAt (const juce::Array<te::Clip*>& clips, te::TimePosition t)
{
    juce::Array<te::Clip*> made;
    for (auto* c : clips)
    {
        auto r = c->getEditTimeRange();
        if (t > r.getStart() && t < r.getEnd())
            if (auto* ct = c->getClipTrack())
                if (auto* right = ct->splitClip (*c, t))
                    made.add (right);
    }
    return made;
}

//==============================================================================
juce::Array<te::InputDeviceInstance*> Session::instances (TrackKind kind) const
{
    juce::Array<te::InputDeviceInstance*> list;
    for (auto* inst : editPtr->getAllInputDevices())
    {
        auto type = inst->getInputDevice().getDeviceType();
        if (kind == TrackKind::audio ? type == te::InputDevice::waveDevice
                                     : (type == te::InputDevice::physicalMidiDevice || type == te::InputDevice::virtualMidiDevice))
            list.add (inst);
    }
    return list;
}

juce::StringArray Session::inputNames (TrackKind kind) const
{
    juce::StringArray names;
    for (auto* inst : instances (kind))
        names.add (inst->getInputDevice().getAlias());
    return names;
}

te::InputDeviceInstance* Session::instanceOn (te::AudioTrack& t) const
{
    for (auto* inst : instances (kindOf (t)))
        if (te::isOnTargetTrack (*inst, t, 0))
            return inst;
    return nullptr;
}

int Session::inputIndex (te::AudioTrack& t) const
{
    return instances (kindOf (t)).indexOf (instanceOn (t));
}

void Session::setInput (te::AudioTrack& t, int index)
{
    auto list = instances (kindOf (t));
    if (kindOf (t) == TrackKind::audio)
    {
        // remembered as the channel(s) of that input, then applied like any other input choice
        auto* inst = list[index];
        auto* wd = inst != nullptr ? dynamic_cast<te::WaveInputDevice*> (&inst->getInputDevice()) : nullptr;
        if (wd != nullptr && wd->isStereoPair() != isStereo (t))
            setStereo (t, wd->isStereoPair());          // its own undo step: the setting and the hidden mono stage go back together
        t.state.setProperty (inputProp, firstChannelOf (inst), nullptr);
        applyInputs();
        return;
    }
    const bool wasArmed = isArmed (t);
    for (auto* inst : list)
        if (te::isOnTargetTrack (*inst, t, 0))
            [[maybe_unused]] auto r = inst->removeTarget (t.itemID, &editPtr->getUndoManager());

    if (auto* inst = list[index])
    {
        [[maybe_unused]] auto r = inst->setTarget (t.itemID, false, &editPtr->getUndoManager(), 0);
        inst->setRecordingEnabled (t.itemID, wasArmed);
    }
    editPtr->restartPlayback();
}

//==============================================================================
// Mono / stereo and inputs. Each track remembers its own choice (in the project): mono or stereo, and the
// interface channel it records from. The interface's channels are then paired (Input 1 + 2) only where a stereo
// track needs them, and every track is put back on its input whenever the inputs change.

bool Session::isStereo (te::AudioTrack& t) const
{
    if (t.state.hasProperty (stereoProp))
        return (bool) t.state.getProperty (stereoProp);
    return kindOf (t) != TrackKind::audio;          // audio tracks start mono, instruments and FX stereo
}

void Session::applyMonoPlugin (te::AudioTrack& t)
{
    // The track's hidden stages (none keeps settings of its own):
    //  - mono: a mono audio or instrument track is summed to mono after its plugins, just before its volume and pan
    //    (mono all the way, like in Cubase, and its pan places that one channel)
    //  - centre "in": before an audio track's plugins (a single input of a stereo pair reaches them on both sides)
    //  - centre "out": after a stereo track's plugins (a plugin set to mono, playing on the left only)
    // Exactly one of each that's wanted, where it belongs, and none of the rest. A damaged file can hold two, or one
    // in the wrong place: those go and a new one is made.
    const auto kind = kindOf (t);
    const bool stereo = isStereo (t);
    const bool wantMono = ! stereo && kind != TrackKind::fx && kind != TrackKind::folder;
    const bool wantIn = kind == TrackKind::audio;
    const bool wantOut = (kind == TrackKind::audio || kind == TrackKind::instrument) && stereo;

    auto& list = t.pluginList;
    int lastUser = -1;
    for (auto* u : userPlugins (t)) lastUser = juce::jmax (lastUser, list.indexOf (u));
    MonoPlugin* mono = nullptr;
    CentrePlugin* in = nullptr;
    CentrePlugin* out = nullptr;
    te::Plugin::Array extra;
    for (int i = 0; i < list.size(); ++i)
    {
        auto* p = list[i];
        auto keep = [&extra, p] (auto*& slot, auto* it, bool ok) { if (ok && slot == nullptr) slot = it; else extra.add (p); };
        if (auto* m = dynamic_cast<MonoPlugin*> (p))
            keep (mono, m, wantMono && i > lastUser);
        else if (auto* c = dynamic_cast<CentrePlugin*> (p))
            c->isInput() ? keep (in, c, wantIn && i == 0) : keep (out, c, wantOut && i > lastUser);
    }
    for (auto& p : extra)
        p->deleteFromParent();

    auto beforeHeadroom = [&list, &t]
    {
        int at = list.indexOf (t.getVolumePlugin());
        for (auto* x : list.getPlugins())
            if (dynamic_cast<HeadroomPlugin*> (x) != nullptr) at = list.indexOf (x);
        return at < 0 ? list.size() : at;
    };
    auto centre = [this] (const char* role)
    {
        juce::ValueTree v (te::IDs::PLUGIN);
        v.setProperty (te::IDs::type, CentrePlugin::xmlTypeName, nullptr);
        v.setProperty ("role", role, nullptr);
        return editPtr->getPluginCache().createNewPlugin (v);
    };
    if (wantMono && mono == nullptr)
        if (auto p = editPtr->getPluginCache().createNewPlugin (MonoPlugin::xmlTypeName, {}))
            list.insertPlugin (p, beforeHeadroom(), nullptr);
    if (wantIn && in == nullptr)
        if (auto p = centre ("in"))
        {
            list.insertPlugin (p, 0, nullptr);
            triggerAsyncUpdate();                    // (applyInputs tells a new one which input is the track's own)
        }
    if (wantOut && out == nullptr)
        if (auto p = centre ("out"))
            list.insertPlugin (p, beforeHeadroom(), nullptr);
}

void Session::setStereo (te::AudioTrack& t, bool stereo, bool ownUndoStep)
{
    if (kindOf (t) == TrackKind::fx || kindOf (t) == TrackKind::folder || isStereo (t) == stereo)
        return;
    // one undo step: the setting and the hidden mono plugin go back together
    if (ownUndoStep)
        editPtr->getUndoManager().beginNewTransaction ("Mono / stereo");
    t.state.setProperty (stereoProp, stereo, &editPtr->getUndoManager());
    if (stereo && t.state.hasProperty (inputProp) && (int) t.state.getProperty (inputProp) >= 0)
        t.state.setProperty (inputProp, (int) t.state.getProperty (inputProp) & ~1, nullptr);   // pairs start on an odd input (1 + 2, 3 + 4)
    applyMonoPlugin (t);
    if (kindOf (t) == TrackKind::audio)
        applyInputs();
    sendChangeMessage();
}

int Session::numInputChannels() const
{
    int n = 0;
    for (auto* w : engine.getDeviceManager().getWaveInputDevices())
        if (! w->isTrackDevice())
            for (auto& c : w->getChannels())
                n = juce::jmax (n, (int) c.indexInDevice + 1);
    return n;
}

juce::String Session::channelName (int index) const
{
    if (auto* dev = engine.getDeviceManager().deviceManager.getCurrentAudioDevice())
    {
        auto names = dev->getInputChannelNames();
        if (index >= 0 && index < names.size() && names[index].trim().isNotEmpty())
            return names[index].trim();
    }
    return "Input " + juce::String (index + 1);
}

int Session::inputChannelOf (te::AudioTrack& t) const
{
    if (t.state.hasProperty (inputProp))
        return (int) t.state.getProperty (inputProp);
    return firstChannelOf (instanceOn (t));
}

juce::StringArray Session::inputChoices (te::AudioTrack& t) const
{
    juce::StringArray names;
    const int n = numInputChannels();
    if (isStereo (t))
    {
        for (int c = 0; c + 1 < n; c += 2)
        {
            auto a = channelName (c), b = channelName (c + 1);
            names.add (a.startsWith ("Input ") && b.startsWith ("Input ") ? "Input " + juce::String (c + 1) + " + " + juce::String (c + 2) : a + " + " + b);
        }
    }
    else
        for (int c = 0; c < n; ++c)
            names.add (channelName (c));
    return names;
}

int Session::inputChoice (te::AudioTrack& t) const
{
    auto c = inputChannelOf (t);
    if (c < 0 || c >= numInputChannels()) return -1;
    return isStereo (t) ? c / 2 : c;
}

void Session::setInputChoice (te::AudioTrack& t, int choice)
{
    t.state.setProperty (inputProp, choice < 0 ? -1 : (isStereo (t) ? choice * 2 : choice), nullptr);
    applyInputs();
    sendChangeMessage();
}

void Session::applyInputs()
{
    if (applyingInputs || editPtr == nullptr)
        return;
    // While the engine renders (an export, a freeze) it takes the inputs away, and brings them back as they were.
    // Until then there's nothing to put the tracks on: everything is left as it is, and done when they're back.
    // (Going on would find no input for any track, and tell each one it has none.)
    if (editPtr->getCurrentPlaybackContext() == nullptr)
    {
        inputsRetry.startTimerHz (4);
        return;
    }
    const juce::ScopedValueSetter<bool> guard (applyingInputs, true);
    auto& dm = engine.getDeviceManager();

    // what each audio track wants (read before anything is rebuilt)
    struct Want { te::EditItemID id; int chan; bool stereo, armed, monitor; };
    std::vector<Want> wants;
    std::set<int> pairs;
    for (auto* t : tracks())
        if (kindOf (*t) == TrackKind::audio)
        {
            Want w { t->itemID, inputChannelOf (*t), isStereo (*t), isArmed (*t), (bool) t->state.getProperty (monitorProp, false) };
            if (! t->state.hasProperty (inputProp) && w.chan >= 0)
                t->state.setProperty (inputProp, w.chan, nullptr);
            if (w.stereo && w.chan >= 0) pairs.insert (w.chan & ~1);
            wants.push_back (w);
        }

    // pair the interface's channels where a stereo track needs them, split them everywhere else
    bool changed = false;
    const int n = numInputChannels();
    for (int p = 0; p + 1 < n; p += 2)
    {
        const bool want = pairs.count (p) > 0;
        if (dm.isDeviceInChannelStereo (p) != want)
        {
            dm.setDeviceInChannelStereo (p, want);
            changed = true;
        }
    }
    if (changed)
    {
        if (transport().isRecording())
            transport().stop (false, false);
        dm.dispatchPendingUpdates();                 // the inputs are rebuilt now, not later
    }

    // each track on its input, armed as it was; a device monitors when a track on it asks for it
    auto list = instances (TrackKind::audio);
    std::map<te::InputDevice*, bool> monitor;
    bool refused = false;
    for (auto& w : wants)
    {
        auto* t = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*editPtr, w.id));
        if (t == nullptr) continue;
        te::InputDeviceInstance* target = nullptr, *shared = nullptr;
        if (w.chan >= 0)
            for (auto* inst : list)
                if (auto* wd = dynamic_cast<te::WaveInputDevice*> (&inst->getInputDevice()); wd != nullptr && ! wd->isTrackDevice())
                {
                    auto& ch = wd->getChannels();
                    if (w.stereo ? (ch.size() == 2 && (int) ch[0].indexInDevice == (w.chan & ~1))
                                 : (ch.size() == 1 && (int) ch[0].indexInDevice == w.chan))
                        target = inst;
                    else if (! w.stereo && ch.size() == 2 && (int) ch[0].indexInDevice == (w.chan & ~1))
                        shared = inst;        // a stereo track has paired this channel: a mono track is put on the pair
                }
        if (target == nullptr) target = shared;

        // off every other input, then onto its own. The engine refuses while an input is still writing a take: the
        // track then stays where it is (never on two inputs, never half moved) and this is done again after the take
        bool moved = true;
        for (auto* inst : list)
            if (inst != target && te::isOnTargetTrack (*inst, *t, 0))
                moved = inst->removeTarget (t->itemID, nullptr).wasOk() && moved;
        if (moved && target != nullptr && ! te::isOnTargetTrack (*target, *t, 0))
            moved = target->setTarget (t->itemID, false, nullptr, 0).has_value();
        refused = refused || ! moved;

        // everything else follows where the track really is
        auto* on = moved ? target : instanceOn (*t);
        if (on != nullptr)
        {
            on->setRecordingEnabled (t->itemID, w.armed);
            monitor[&on->getInputDevice()] |= w.monitor;
        }
        // on a pair a stereo track made, only its own channel is its sound: the other one belongs to another track
        // (CentrePlugin.h)
        auto* wave = on != nullptr ? dynamic_cast<te::WaveInputDevice*> (&on->getInputDevice()) : nullptr;
        const int side = ! w.stereo && wave != nullptr && wave->getChannels().size() == 2 ? (w.chan & 1) : -1;
        for (auto* p : t->pluginList.getPlugins())
            if (auto* c = dynamic_cast<CentrePlugin*> (p); c != nullptr && c->isInput())
                c->setPick (side);
    }
    if (refused) inputsRetry.startTimerHz (4);
    else         inputsRetry.stopTimer();
    for (auto* inst : list)
    {
        auto& d = inst->getInputDevice();
        const auto mode = monitor[&d] ? te::InputDevice::MonitorMode::on : te::InputDevice::MonitorMode::off;
        if (d.getMonitorMode() != mode)
            d.setMonitorMode (mode);
    }

    // The engine monitors per input, so a track that doesn't monitor is told not to play it live even when another
    // track on the same input does (or the guitar would be heard through both tracks' plugins). The flag is read by
    // the engine (cmake/JucePatches.cmake).
    applyLiveFlags();
}

//==============================================================================
static te::VolumeAndPanPlugin* volumeOf (te::Edit& e, te::AudioTrack* t)
{
    return t != nullptr ? t->getVolumePlugin() : e.getMasterVolumePlugin().get();
}

float Session::volumeDb (te::AudioTrack* t) const
{
    auto* vp = volumeOf (*editPtr, t);
    return vp != nullptr ? Headroom::shownFromEngine (vp->getVolumeDb()) : 0.0f;
}

void Session::setVolumeDb (te::AudioTrack* t, float shown)
{
    if (auto* vp = volumeOf (*editPtr, t))
        vp->setVolumeDb (Headroom::engineFromShown (juce::jlimit (Headroom::silent, Headroom::topDb, shown)));
}

bool Session::isVolume (const te::AutomatableParameter& p)
{
    auto* vp = dynamic_cast<te::VolumeAndPanPlugin*> (p.getPlugin());
    return vp != nullptr && vp->volParam.get() == &p;
}

float Session::laneFromValue (const te::AutomatableParameter& p, float v)
{
    if (isVolume (p))
        return Headroom::posFromDb (Headroom::shownFromEngine (te::volumeFaderPositionToDB (v)));
    auto r = p.getValueRange();
    return juce::jlimit (0.0f, 1.0f, (v - r.getStart()) / juce::jmax (1.0e-6f, r.getLength()));
}

float Session::valueFromLane (const te::AutomatableParameter& p, float n)
{
    n = juce::jlimit (0.0f, 1.0f, n);
    if (isVolume (p))
        return juce::jlimit (0.0f, 1.0f, te::decibelsToVolumeFaderPosition (Headroom::engineFromShown (Headroom::dbFromPos (n))));
    auto r = p.getValueRange();
    return r.getStart() + n * r.getLength();
}

juce::String Session::valueText (te::AutomatableParameter& p, float v)
{
    if (isVolume (p))
    {
        auto db = Headroom::shownFromEngine (te::volumeFaderPositionToDB (v));
        return db <= -99.0f ? juce::String ("-inf dB") : (db > 0.005f ? "+" : "") + juce::String (db, 1) + " dB";
    }
    return p.valueToString (v);
}

void Session::ensureHeadroom (te::AudioTrack* t, bool olderProject)
{
    auto& list = t != nullptr ? t->pluginList : editPtr->getMasterPluginList();
    te::Plugin::Array found;
    for (auto* p : list.getPlugins())
        if (dynamic_cast<HeadroomPlugin*> (p) != nullptr)
            found.add (p);
    for (int i = 1; i < found.size(); ++i)
        found[i]->deleteFromParent();              // (two, from a damaged file, would make it 6 dB louder)
    if (! found.isEmpty())
        return;
    auto* vp = volumeOf (*editPtr, t);
    auto p = editPtr->getPluginCache().createNewPlugin (HeadroomPlugin::xmlTypeName, {});
    if (p == nullptr || vp == nullptr)
        return;
    // tracks: just before the volume (after the effects, before the sends); the master: after its plugins
    const int at = t != nullptr ? list.indexOf (vp) : list.size();
    list.insertPlugin (p, at < 0 ? list.size() : at, nullptr);

    // the engine's volume goes 6 dB down, so the fader shows (and plays) what it did before
    if (olderProject)
    {
        // the curve is taken off while the setting moves (the engine moves a lone automation point with it)
        auto& curve = vp->volParam->getCurve();
        auto lower = [] (float pos) { return te::decibelsToVolumeFaderPosition (juce::jmax (Headroom::silent, te::volumeFaderPositionToDB (pos) - Headroom::boostDb)); };
        struct Pt { te::TimePosition t; float v, c; };
        std::vector<Pt> points;
        for (int i = 0; i < curve.getNumPoints(); ++i)
            points.push_back ({ curve.getPointTime (i), lower (curve.getPointValue (i)), curve.getPointCurve (i) });
        curve.clear();
        vp->setVolumeDb (juce::jmax (Headroom::silent, te::volumeFaderPositionToDB (vp->volParam->getCurrentExplicitValue()) - Headroom::boostDb));
        for (auto& pt : points)
            curve.addPoint (pt.t, pt.v, pt.c);
    }
    else
        vp->setVolumeDb (Headroom::engineFromShown (0.0f));     // a new track starts at 0 dB
}

void Session::valueTreePropertyChanged (juce::ValueTree& v, const juce::Identifier& id)
{
    // undo / redo of mono / stereo or an input: put the tracks back on their inputs
    if ((id == stereoProp || id == inputProp || id == monitorProp) && v.hasType (te::IDs::TRACK) && ! applyingInputs)
        triggerAsyncUpdate();
    // a folder or a track's output changed (undo / redo too): check every track plays where it belongs
    if ((id == folderProp && v.hasType (te::IDs::TRACK)) || (id == te::IDs::name && v.hasType (te::IDs::DEVICE)))
        folderSync.triggerAsyncUpdate();
}

// a track added or taken away (undo / redo too): it plays where it belongs, and every input is put right (a track
// brought back by undo goes back on its input; an input a deleted track monitored stops monitoring)
void Session::valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree& child)
{
    if (editPtr != nullptr && parent == editPtr->state && child.hasType (te::IDs::TRACK)) { folderSync.triggerAsyncUpdate(); triggerAsyncUpdate(); }
}

void Session::valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree& child, int)
{
    if (editPtr != nullptr && parent == editPtr->state && child.hasType (te::IDs::TRACK)) { folderSync.triggerAsyncUpdate(); triggerAsyncUpdate(); }
}

void Session::valueTreeChildOrderChanged (juce::ValueTree& parent, int, int)
{
    if (editPtr != nullptr && parent == editPtr->state) folderSync.triggerAsyncUpdate();
}

void Session::syncFolderOutputs()
{
    if (editPtr == nullptr) return;
    auto quietly = [] (te::AudioTrack& t, const juce::String& name)
    {
        auto device = t.state.getChildWithName (te::IDs::OUTPUTDEVICES).getChildWithName (te::IDs::DEVICE);
        if (device.isValid() && device.getProperty (te::IDs::name).toString() != name)
            device.setProperty (te::IDs::name, name, nullptr);
        else
            t.getOutput().updateOutput();      // the right name already, read while its folder wasn't there yet (an undo
                                               // puts things back one by one): look it up again
    };
    for (auto* t : tracks())
    {
        auto* f = folderOf (*t);
        auto* dest = t->getOutput().getDestinationTrack();
        if (f != nullptr && kindOf (*t) != TrackKind::folder)
        {
            if (dest != f) quietly (*t, "track " + juce::String (f->getAudioTrackNumber()));
        }
        else if (dest != nullptr)
            quietly (*t, te::DeviceManager::getDefaultAudioOutDeviceName (false));
    }
}

void Session::changeListenerCallback (juce::ChangeBroadcaster*)
{
    triggerAsyncUpdate();                            // the interface or its channels changed: put the tracks back on their inputs
}

void Session::handleAsyncUpdate()
{
    applyInputs();
    sendChangeMessage();
}

te::InputDevice* Session::armedInput (te::AudioTrack& t) const
{
    if (auto* inst = instanceOn (t); inst != nullptr && inst->isRecordingEnabled (t.itemID))
        return &inst->getInputDevice();
    return nullptr;
}

bool Session::isArmed (te::AudioTrack& t) const
{
    if (auto* inst = instanceOn (t))
        return inst->isRecordingEnabled (t.itemID);
    return false;
}

void Session::setArmed (te::AudioTrack& t, bool arm)
{
    auto* inst = instanceOn (t);
    if (inst == nullptr && arm)
    {
        if (kindOf (t) == TrackKind::audio)
        {
            if (inputChannelOf (t) < 0 && numInputChannels() > 0) t.state.setProperty (inputProp, 0, nullptr);
            applyInputs();
        }
        else
            setInput (t, juce::jmax (0, instances (TrackKind::instrument).indexOf (defaultMidiInput())));   // (every keyboard)
        inst = instanceOn (t);
    }
    if (inst != nullptr)
        inst->setRecordingEnabled (t.itemID, arm);
    sendChangeMessage();
}

// Monitoring is each track's own (an audio track's is off until switched on; an instrument track's is on, so the
// keyboard plays the selected one). The engine monitors per input, so applyLiveFlags tells each track whether to
// play its input live.
bool Session::wantsMonitoring (const te::AudioTrack& t)
{
    return (bool) t.state.getProperty (monitorProp, kindOf (t) == TrackKind::instrument);
}

bool Session::isMonitoring (te::AudioTrack& t) const
{
    if (kindOf (t) == TrackKind::audio)
        return wantsMonitoring (t);
    if (auto* inst = instanceOn (t))
        return inst->isLivePlayEnabled (t);          // (a MIDI input on "automatic" plays an armed track live too)
    return false;
}

void Session::applyLiveFlags()
{
    if (editPtr == nullptr) return;
    bool changed = false;
    for (auto* t : tracks())
    {
        const auto kind = kindOf (*t);
        const bool off = (kind == TrackKind::audio || kind == TrackKind::instrument) && ! wantsMonitoring (*t);
        if ((bool) t->state.getProperty (liveOffProp, false) != off)
        {
            t->state.setProperty (liveOffProp, off, nullptr);
            changed = true;
        }
    }
    if (changed)
        editPtr->restartPlayback();                  // the live inputs are part of the sound's set-up
}

void Session::setMonitoring (te::AudioTrack& t, bool on)
{
    if (kindOf (t) == TrackKind::audio)
    {
        t.state.setProperty (monitorProp, on, nullptr);
        if (on && inputChannelOf (t) < 0 && numInputChannels() > 0)
            t.state.setProperty (inputProp, 0, nullptr);
        applyInputs();
        sendChangeMessage();
        return;
    }
    // an instrument track: on its own too. A MIDI input that wasn't monitoring starts for this track only (the
    // others on it keep not monitoring); switching off leaves the input alone for the tracks that still monitor.
    auto* inst = instanceOn (t);
    if (inst == nullptr && on)
    {
        setInput (t, juce::jmax (0, instances (TrackKind::instrument).indexOf (defaultMidiInput())));   // (every keyboard)
        inst = instanceOn (t);
    }
    if (inst != nullptr && on && inst->getInputDevice().getMonitorMode() != te::InputDevice::MonitorMode::on)
    {
        for (auto id : inst->getTargets())
            if (auto* other = te::findTrackForID (*editPtr, id); other != nullptr && id != t.itemID)
                other->state.setProperty (monitorProp, inst->isLivePlayEnabled (*other), nullptr);    // as it was
        inst->getInputDevice().setMonitorMode (te::InputDevice::MonitorMode::on);
    }
    t.state.setProperty (monitorProp, on, nullptr);
    applyLiveFlags();
    sendChangeMessage();
}

void Session::refreshLiveMidi()
{
    routeLiveMidiTo (dynamic_cast<te::AudioTrack*> (te::findTrackForID (*editPtr, liveMidiTrack)));
}

// The MIDI input a track gets when it has none of its own: every keyboard at once (the engine's "All MIDI Ins"),
// else the first one there is.
te::InputDeviceInstance* Session::defaultMidiInput() const
{
    auto list = instances (TrackKind::instrument);
    for (auto* inst : list)
        if (auto* v = dynamic_cast<te::VirtualMidiInputDevice*> (&inst->getInputDevice()); v != nullptr && v->useAllInputs)
            return inst;
    return list.getFirst();
}

void Session::routeLiveMidiTo (te::AudioTrack* target)
{
    liveMidiTrack = target != nullptr ? target->itemID : te::EditItemID();
    if (! settings.getBoolValue ("midiThru", true))
        target = nullptr;                            // only armed tracks hear the keyboard
    auto list = instances (TrackKind::instrument);
    for (auto* inst : list)
        for (auto id : inst->getTargets())
            if (target == nullptr || id != target->itemID)
            {
                auto* t = dynamic_cast<te::AudioTrack*> (te::findTrackForID (*editPtr, id));
                if (t == nullptr || ! isArmed (*t))      // armed tracks keep their input for recording
                    [[maybe_unused]] auto r = inst->removeTarget (id, nullptr);
            }

    // One MIDI input per track. On two (a keyboard's own input and "All MIDI Ins", which carries that keyboard
    // too), every note would reach the instrument twice. A track on several keeps the one it records from, else
    // the one every keyboard comes through.
    for (auto* t : tracks())
        if (kindOf (*t) == TrackKind::instrument)
        {
            juce::Array<te::InputDeviceInstance*> on;
            for (auto* inst : list)
                if (te::isOnTargetTrack (*inst, *t, 0)) on.add (inst);
            if (on.size() < 2) continue;
            auto* keep = on.getFirst();
            for (auto* inst : on) if (inst == defaultMidiInput()) keep = inst;
            for (auto* inst : on) if (inst->isRecordingEnabled (t->itemID)) { keep = inst; break; }
            for (auto* inst : on)
                if (inst != keep && ! inst->isRecording())
                    [[maybe_unused]] auto r = inst->removeTarget (t->itemID, nullptr);
        }

    // the selected instrument track plays the keyboard: put on an input if it's on none
    if (target != nullptr && kindOf (*target) == TrackKind::instrument && instanceOn (*target) == nullptr)
        if (auto* inst = defaultMidiInput())
            [[maybe_unused]] auto r = inst->setTarget (target->itemID, false, nullptr, 0);
}

//==============================================================================
juce::Array<te::Plugin*> Session::userPlugins (te::AudioTrack& t)
{
    juce::Array<te::Plugin*> list;
    for (auto* p : t.pluginList.getPlugins())
        if (p != t.getVolumePlugin() && p != t.getLevelMeterPlugin() && dynamic_cast<MonoPlugin*> (p) == nullptr
            && dynamic_cast<HeadroomPlugin*> (p) == nullptr && dynamic_cast<CentrePlugin*> (p) == nullptr
            && dynamic_cast<te::AuxSendPlugin*> (p) == nullptr && dynamic_cast<te::AuxReturnPlugin*> (p) == nullptr
            && dynamic_cast<te::FreezePointPlugin*> (p) == nullptr)        // (the engine's own marker while a track is frozen)
            list.add (p);
    return list;
}

te::Plugin* Session::instrumentOf (te::AudioTrack& t) const
{
    for (auto* p : userPlugins (t))
        if (p->isSynth())
            return p;
    return nullptr;
}

// A VST3 that didn't start (missing, damaged, or plugins are off this session). The engine makes it straight away.
bool Session::didNotStart (const te::Plugin* p)
{
    auto* ext = dynamic_cast<const te::ExternalPlugin*> (p);
    return ext != nullptr && ext->getAudioPluginInstance() == nullptr && ! ext->isInitialisingAsync();
}

te::Plugin::Ptr Session::insert (te::AudioTrack& t, te::Plugin::Ptr p, int index)
{
    if (p == nullptr || didNotStart (p.get()))
        return p;                                  // left out: nothing changes (an instrument it would replace stays)

    if (p->isSynth())
    {
        if (auto* old = instrumentOf (t))          // one instrument per track: it replaces the old one
            old->deleteFromParent();
        index = 0;
        t.state.setProperty (kindProp, "inst", &editPtr->getUndoManager());
    }
    else
    {
        auto users = userPlugins (t);
        if (index < 0 || index > users.size())
            index = users.size();
        // the index counts only the track's own plugins; volume and meter stay last
        // effects go before the track's own hidden stages (mono, headroom) and its volume
        int before = t.pluginList.indexOf (t.getVolumePlugin());
        for (auto* x : t.pluginList.getPlugins())
            if (dynamic_cast<HeadroomPlugin*> (x) != nullptr || dynamic_cast<MonoPlugin*> (x) != nullptr
                || (dynamic_cast<CentrePlugin*> (x) != nullptr && ! dynamic_cast<CentrePlugin*> (x)->isInput()))
                before = juce::jmin (before < 0 ? 1 << 30 : before, t.pluginList.indexOf (x));
        index = users.isEmpty() ? before
                                : (index < users.size() ? t.pluginList.indexOf (users[index]) : t.pluginList.indexOf (users.getLast()) + 1);
        if (index < 0) index = 0;
    }

    t.pluginList.insertPlugin (p, index, nullptr);
    if (p->isSynth())
        applyMonoPlugin (t);                       // an instrument track: no input stage, the output stage when stereo
    return p;
}

te::Plugin::Ptr Session::addPlugin (te::AudioTrack& t, const juce::PluginDescription& d, int index)
{
    return insert (t, editPtr->getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, d), index);
}

te::Plugin::Ptr Session::addMasterPlugin (const juce::PluginDescription& d, int index)
{
    auto p = editPtr->getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, d);
    if (p == nullptr || didNotStart (p.get())) return p;     // left out (see insert)
    auto& list = editPtr->getMasterPluginList();
    juce::Array<te::Plugin*> mine;
    int end = list.size();
    for (auto* x : list.getPlugins())
    {
        if (dynamic_cast<HeadroomPlugin*> (x) != nullptr) end = list.indexOf (x);
        else if (dynamic_cast<te::VolumeAndPanPlugin*> (x) == nullptr && dynamic_cast<te::LevelMeterPlugin*> (x) == nullptr)
            mine.add (x);
    }
    int at = index < 0 || index >= mine.size() ? (mine.isEmpty() ? end : list.indexOf (mine.getLast()) + 1) : list.indexOf (mine[index]);
    list.insertPlugin (p, juce::jmax (0, at), nullptr);
    return p;
}

te::Plugin::Ptr Session::addBuiltIn (te::AudioTrack& t, const juce::String& xmlType, int index)
{
    return insert (t, editPtr->getPluginCache().createNewPlugin (xmlType, {}), index);
}

//==============================================================================
double Session::bpm() const                     { return editPtr->tempoSequence.getTempo (0)->getBpm(); }
void Session::setBpm (double b)                 { editPtr->tempoSequence.getTempo (0)->setBpm (juce::jlimit (20.0, 300.0, b)); }
juce::String Session::timeSig() const           { return editPtr->tempoSequence.getTimeSig (0)->getStringTimeSig(); }
void Session::setTimeSig (const juce::String& s) { editPtr->tempoSequence.getTimeSig (0)->setStringTimeSig (s); }

//==============================================================================
juce::Array<te::AudioTrack*> Session::fxTracks() const
{
    juce::Array<te::AudioTrack*> list;
    for (auto* t : tracks())
        if (kindOf (*t) == TrackKind::fx) list.add (t);
    return list;
}

int Session::busOf (te::AudioTrack& fx) const
{
    for (auto* p : fx.pluginList.getPlugins())
        if (auto* ar = dynamic_cast<te::AuxReturnPlugin*> (p))
            return ar->busNumber;
    return -1;
}

te::AuxSendPlugin* Session::sendTo (te::AudioTrack& src, int bus) const
{
    for (auto* p : src.pluginList.getPlugins())
        if (auto* as = dynamic_cast<te::AuxSendPlugin*> (p); as != nullptr && as->getBusNumber() == bus)
            return as;
    return nullptr;
}

te::AuxSendPlugin* Session::addSend (te::AudioTrack& src, te::AudioTrack& fx)
{
    auto bus = busOf (fx);
    if (bus < 0 || &src == &fx) return nullptr;
    if (auto* existing = sendTo (src, bus)) return existing;
    auto p = editPtr->getPluginCache().createNewPlugin (te::AuxSendPlugin::xmlTypeName, {});
    auto* as = dynamic_cast<te::AuxSendPlugin*> (p.get());
    if (as == nullptr) return nullptr;
    as->busNumber = bus;
    as->setGainDb (-6.0f);
    // after the track's volume: the send follows the fader
    {
        auto idx = src.pluginList.indexOf (src.getVolumePlugin());
        src.pluginList.insertPlugin (p, idx < 0 ? src.pluginList.size() : idx + 1, nullptr);
    }
    return as;
}

void Session::removeSend (te::AudioTrack& src, int bus)
{
    if (auto* as = sendTo (src, bus))
        as->deleteFromParent();
}

//==============================================================================
void Session::copyClips (const juce::Array<te::Clip*>& list)
{
    clipboard.clear();
    if (list.isEmpty()) return;
    auto all = tracks();
    int firstTrack = INT_MAX;
    double firstBeat = 1e18;
    for (auto* c : list)
    {
        firstTrack = juce::jmin (firstTrack, all.indexOf (dynamic_cast<te::AudioTrack*> (c->getTrack())));
        firstBeat = juce::jmin (firstBeat, c->getStartBeat().inBeats());
    }
    firstTrack = juce::jmax (0, firstTrack);
    for (auto* c : list)
    {
        c->flushStateToValueTree();
        auto v = c->state.createCopy();
        // the audio file by its full path, so a paste into another project still finds it
        if (auto* w = dynamic_cast<te::WaveAudioClip*> (c))
            if (auto f = w->getOriginalFile(); f.existsAsFile())
                v.setProperty (te::IDs::source, te::SourceFileReference::findPathFromFile (*editPtr, f, false), nullptr);
        clipboard.push_back ({ v, juce::jmax (0, all.indexOf (dynamic_cast<te::AudioTrack*> (c->getTrack())) - firstTrack),
                               c->getStartBeat().inBeats() - firstBeat, dynamic_cast<te::WaveAudioClip*> (c) != nullptr });
    }
}

juce::Array<te::Clip*> Session::paste (te::TimePosition at, te::AudioTrack* firstTrack)
{
    juce::Array<te::Clip*> made;
    auto all = tracks();
    auto base = juce::jmax (0, all.indexOf (firstTrack));
    auto& ts = editPtr->tempoSequence;
    auto atBeat = ts.toBeats (at).inBeats();

    for (auto& cc : clipboard)
    {
        // the clip keeps its place relative to the others; it lands on the first track below that fits its kind
        int idx = base + cc.trackOffset;
        auto wanted = cc.audio ? TrackKind::audio : TrackKind::instrument;
        while (idx < all.size() && (kindOf (*all[idx]) != wanted || isHidden (*all[idx]))) ++idx;   // not onto a track folded away
        auto* t = idx < all.size() ? all[idx] : addTrack (wanted);
        all = tracks();
        if (t == nullptr) continue;

        auto v = cc.state.createCopy();
        te::EditItemID::remapIDs (v, nullptr, *editPtr);
        if (auto* c = t->insertClipWithState (v))
        {
            auto len = c->getEditTimeRange().getLength();
            auto start = ts.toTime (te::BeatPosition::fromBeats (atBeat + cc.beatOffset));
            c->setPosition ({ { start, start + len }, c->getPosition().getOffset() });
            made.add (c);
        }
    }
    return made;
}

//==============================================================================
std::vector<Session::TempoMark> Session::tempoMarks() const
{
    std::map<double, TempoMark> marks;
    auto& ts = editPtr->tempoSequence;
    for (int i = 0; i < ts.getNumTempos(); ++i)
    {
        auto* t = ts.getTempo (i);
        auto b = t->getStartBeat().inBeats();
        auto& sig = ts.getTimeSigAt (t->getStartBeat());
        marks[b] = { b, t->getBpm(), sig.numerator, sig.denominator, i == 0 };
    }
    for (int i = 0; i < ts.getNumTimeSigs(); ++i)
    {
        auto* sg = ts.getTimeSig (i);
        auto b = sg->getStartBeat().inBeats();
        if (marks.count (b)) { marks[b].num = sg->numerator; marks[b].den = sg->denominator; }
        else marks[b] = { b, ts.getTempoAt (sg->getStartBeat()).getBpm(), sg->numerator, sg->denominator, i == 0 };
    }
    std::vector<TempoMark> list;
    for (auto& [b, m] : marks) list.push_back (m);
    return list;
}

void Session::setTempoMark (double beat, double bpm, int num, int den)
{
    auto& ts = editPtr->tempoSequence;
    auto bp = te::BeatPosition::fromBeats (beat);
    bpm = juce::jlimit (20.0, 300.0, bpm);

    te::TempoSetting* tempo = nullptr;
    for (int i = 0; i < ts.getNumTempos(); ++i)
        if (std::abs (ts.getTempo (i)->getStartBeat().inBeats() - beat) < 1e-6) tempo = ts.getTempo (i);
    if (tempo == nullptr) tempo = ts.insertTempo (bp, bpm, 0.0f).get();
    if (tempo != nullptr) tempo->setBpm (bpm);

    te::TimeSigSetting* sig = nullptr;
    for (int i = 0; i < ts.getNumTimeSigs(); ++i)
        if (std::abs (ts.getTimeSig (i)->getStartBeat().inBeats() - beat) < 1e-6) sig = ts.getTimeSig (i);
    auto& current = ts.getTimeSigAt (bp);
    if (sig == nullptr && (current.numerator != num || current.denominator != den))
        sig = ts.insertTimeSig (bp).get();
    if (sig != nullptr)
        sig->setStringTimeSig (juce::String (num) + "/" + juce::String (den));
}

void Session::removeTempoMark (double beat)
{
    auto& ts = editPtr->tempoSequence;
    for (int i = ts.getNumTempos(); --i > 0;)
        if (std::abs (ts.getTempo (i)->getStartBeat().inBeats() - beat) < 1e-6) ts.removeTempo (i, false);
    for (int i = ts.getNumTimeSigs(); --i > 0;)
        if (std::abs (ts.getTimeSig (i)->getStartBeat().inBeats() - beat) < 1e-6) ts.removeTimeSig (i);
}

// A tempo change moved to the start of another bar (counted from 1). Where that bar starts is worked out with the
// change taken away first: its own time signature must not count for the bars before its new place.
double Session::moveTempoMark (double beat, int bar)
{
    auto& ts = editPtr->tempoSequence;
    const auto at = te::BeatPosition::fromBeats (beat);
    const double bpm = ts.getTempoAt (at).getBpm();
    const int num = ts.getTimeSigAt (at).numerator.get(), den = ts.getTimeSigAt (at).denominator.get();
    removeTempoMark (beat);
    te::tempo::BarsAndBeats to;
    to.bars = juce::jlimit (1, maxBars - 1, bar - 1);
    const double newBeat = ts.toBeats (to).inBeats();
    setTempoMark (newBeat, bpm, num, den);
    return newBeat;
}

//==============================================================================
static const char* exportExtension (const juce::String& format)   { return format == "FLAC" ? "flac" : format == "OGG" ? "ogg" : "wav"; }

// One file per track (not FX tracks, folders or tracks with nothing on them), named after it. Two tracks with the
// same name get " 2", " 3"..., so each track's file is its own (one would overwrite the other).
std::vector<std::pair<te::AudioTrack*, juce::File>> Session::stemFiles (const juce::File& base) const
{
    std::vector<std::pair<te::AudioTrack*, juce::File>> list;
    std::set<juce::String> used;
    for (auto* t : tracks())
    {
        if (kindOf (*t) == TrackKind::fx || kindOf (*t) == TrackKind::folder || t->getClips().isEmpty()) continue;
        auto name = juce::File::createLegalFileName (t->getName()).trim();
        if (name.isEmpty()) name = "Track " + juce::String (tracks().indexOf (t) + 1);
        auto unique = name;
        for (int n = 2; used.count (unique.toLowerCase()) > 0; ++n)
            unique = name + " " + juce::String (n);
        used.insert (unique.toLowerCase());
        list.push_back ({ t, base.getSiblingFile (base.getFileNameWithoutExtension() + " - " + unique).withFileExtension (base.getFileExtension()) });
    }
    return list;
}

juce::Array<juce::File> Session::exportTargets (const ExportOptions& o) const
{
    juce::Array<juce::File> list;
    auto base = o.file.withFileExtension (exportExtension (o.format));
    if (! o.perTrack)
        list.add (base);
    else
        for (auto& [t, f] : stemFiles (base))
            list.add (f);
    return list;
}

juce::StringArray Session::exportAudio (const ExportOptions& o)
{
    juce::StringArray written;
    auto& fm = engine.getAudioFileFormatManager().writeFormatManager;
    auto ext = exportExtension (o.format);
    auto* fmt = fm.findFormatForFileExtension (ext);
    if (fmt == nullptr) return written;
    for (auto& f : exportTargets (o))
        f.deleteFile();                       // already agreed to in the export window (the engine would stop and ask mid-export)

    auto& tc = transport();
    tc.stop (false, true);

    te::Renderer::Parameters p (*editPtr);
    p.audioFormat = fmt;
    p.bitDepth = o.format == "OGG" ? 16 : o.bitDepth;
    p.sampleRateForAudio = o.sampleRate;
    p.time = o.loopOnly ? tc.getLoopRange() : te::TimeRange (te::TimePosition(), editPtr->getLength());
    p.endAllowance = te::TimeDuration::fromSeconds (o.tailSeconds);
    p.shouldNormalise = o.normalise;
    p.normaliseToLevelDb = -0.1f;
    p.usePlugins = true;
    p.useMasterPlugins = true;
    p.canRenderInMono = false;
    p.checkNodesForAudio = false;
    p.quality = o.format == "OGG" ? 8 : 0;

    auto base = o.file.withFileExtension (ext);
    auto all = te::getAllTracks (*editPtr);
    if (! o.perTrack)
    {
        for (auto* t : tracks()) p.tracksToDo.setBit (all.indexOf (t));      // everything: the mix
        p.destFile = base;
        if (te::Renderer::renderToFile ("Export", p).existsAsFile())
            written.add (base.getFullPathName());
        return written;
    }

    for (auto& [t, f] : stemFiles (base))
    {
        p.destFile = f;
        p.tracksToDo.clear();
        p.tracksToDo.setBit (all.indexOf (t));
        if (auto* folder = folderOf (*t))
            p.tracksToDo.setBit (all.indexOf (folder));   // it plays through its folder: without it the file would be silent
        if (te::Renderer::renderToFile ("Export " + t->getName(), p).existsAsFile())
            written.add (f.getFullPathName());
    }
    return written;
}

bool Session::openRecovered (const juce::File& projectFile)
{
    auto backup = projectFile.withFileExtension ("autosave" + juce::String (te::editFileSuffix));
    if (! backup.existsAsFile() || ! looksLikeProject (backup, lastError)) return false;
    auto e = loadProject (backup, projectFile);
    if (e == nullptr) return false;
    // keep the last saved version next to it, then the recovered one becomes the project
    projectFile.copyFileTo (projectFile.withFileExtension ("before-recovery" + juce::String (te::editFileSuffix)));
    adopt (std::move (e), projectFile);
    te::EditFileOperations (*editPtr).save (true, true, false);
    return true;
}

juce::Array<te::AutomatableParameter*> Session::automationParams (te::AudioTrack& t)
{
    juce::Array<te::AutomatableParameter*> list;
    if (auto* vp = t.getVolumePlugin())
    {
        list.add (vp->volParam.get());
        list.add (vp->panParam.get());
    }
    for (auto* p : t.pluginList.getPlugins())
        if (auto* as = dynamic_cast<te::AuxSendPlugin*> (p))
            if (auto params = as->getAutomatableParameters(); ! params.isEmpty())
                list.add (params[0]);
    return list;
}

juce::String Session::paramName (te::AutomatableParameter& p) const
{
    if (auto* as = dynamic_cast<te::AuxSendPlugin*> (p.getPlugin()))
        return "Send to " + editPtr->getAuxBusName (as->getBusNumber());
    auto n = p.getParameterName();
    return n.containsIgnoreCase ("volume") ? juce::String ("Volume") : n.containsIgnoreCase ("pan") ? juce::String ("Pan") : n;
}
