#include <thread>
// --stress[=steps] [--seed=N]: thousands of random edits with the whole UI live and a fake audio device
// running the engine on its own thread, the way a real interface would. Built for finding crashes
// (run it in a build made with -DMYDAW_ASAN=ON). Prints what it did and quits.

#include "MainComponent.h"
#include "../Core/MonoPlugin.h"
#include "../Core/CentrePlugin.h"
#include "../Core/HitFinder.h"
#include "../Core/WavePeaks.h"
#include "PluginWindows.h"

namespace
{
    // A stand-in for an audio interface: calls the engine from its own thread, in real time,
    // with a little noise on the inputs so recordings have something in them (input 1 at -20 dB, input 2 at -32 dB:
    // different, so a test can tell which one a track is given).
    class FakeAudioThread : public juce::Thread
    {
    public:
        explicit FakeAudioThread (te::Engine& e) : juce::Thread ("fake audio"), engine (e) {}
        ~FakeAudioThread() override { stopThread (2000); }
        void run() override
        {
            auto& hosted = engine.getDeviceManager().getHostedAudioDeviceInterface();
            juce::AudioBuffer<float> buf (2, block);
            juce::MidiBuffer midi;
            juce::Random r;
            hosted.prepareToPlay (rate, block);
            auto next = juce::Time::getMillisecondCounterHiRes();
            while (! threadShouldExit())
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < block; ++i)
                        buf.setSample (c, i, (r.nextFloat() - 0.5f) * (c == 0 ? 0.2f : 0.05f));
                hosted.processBlock (buf, midi);
                ++blocks;
                next += block * 1000.0 / rate;
                auto wait = next - juce::Time::getMillisecondCounterHiRes();
                if (wait > 0) juce::Thread::sleep ((int) wait);
                else next = juce::Time::getMillisecondCounterHiRes();
            }
        }
        static constexpr double rate = 48000.0;
        static constexpr int block = 256;
        std::atomic<int64_t> blocks { 0 };
    private:
        te::Engine& engine;
    };
}

class StressTest : private juce::Timer
{
public:
    StressTest (MainComponent& m, Session& s, int numSteps, juce::int64 seed)
        : mc (m), session (s), steps (numSteps), rng (seed)
    {
        // test media
        dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mydaw-stress");
        dir.deleteRecursively();
        dir.createDirectory();
        wav = dir.getChildFile ("tone.wav");
        {
            juce::WavAudioFormat fmt;
            std::unique_ptr<juce::OutputStream> out (wav.createOutputStream().release());
            if (auto w = std::unique_ptr<juce::AudioFormatWriter> (fmt.createWriterFor (out.get(), 48000.0, 2, 24, {}, 0)))
            {
                out.release();
                juce::AudioBuffer<float> b (2, 48000);
                for (int i = 0; i < b.getNumSamples(); ++i)
                    b.setSample (0, i, 0.4f * std::sin (i * 0.05f)), b.setSample (1, i, 0.4f * std::sin (i * 0.031f));
                w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            }
        }
        plucks = dir.getChildFile ("plucks.wav");                  // something with hits in it
        {
            juce::WavAudioFormat fmt;
            std::unique_ptr<juce::OutputStream> out (plucks.createOutputStream().release());
            if (auto w = std::unique_ptr<juce::AudioFormatWriter> (fmt.createWriterFor (out.get(), 48000.0, 1, 24, {}, 0)))
            {
                out.release();
                juce::AudioBuffer<float> b (1, 48000 * 3);
                b.clear();
                for (int n = 0; n < 12; ++n)
                    for (int i = 0; i < 20000 && n * 12000 + i < b.getNumSamples(); ++i)
                        b.addSample (0, n * 12000 + i, 0.5f * std::sin (i * 0.02f) * std::exp (-i / 4000.0f));
                w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            }
        }
        saved = dir.getChildFile ("Saved").getChildFile ("Saved" + juce::String (te::editFileSuffix));
        saved.getParentDirectory().createDirectory();

        auto& hosted = session.engine.getDeviceManager().getHostedAudioDeviceInterface();
        te::HostedAudioDeviceInterface::Parameters p;
        p.sampleRate = FakeAudioThread::rate;
        p.blockSize = FakeAudioThread::block;
        p.inputChannels = 2;
        p.outputChannels = 2;
        hosted.initialise (p);
        audio = std::make_unique<FakeAudioThread> (session.engine);
        audio->startThread (juce::Thread::Priority::highest);

        started = juce::Time::getMillisecondCounterHiRes();
        startTimer (4);
    }

    ~StressTest() override
    {
        stopTimer();
        audio.reset();
    }

private:
    MainComponent& mc;
    Session& session;
    int steps, done = 0;
    juce::Random rng;

    // A damaged copy of the saved project (parts missing, odd values, cut off mid-write): it opens or is refused,
    // and whatever opens must work like any other project.
    juce::File damagedCopy()
    {
        auto xml = saved.existsAsFile() ? juce::parseXML (saved) : nullptr;
        if (xml == nullptr) return {};
        auto tree = juce::ValueTree::fromXml (*xml);
        juce::Array<juce::ValueTree> all;
        std::function<void (juce::ValueTree)> walk = [&] (juce::ValueTree v) { all.add (v); for (auto c : v) walk (c); };
        walk (tree);
        static const char* junk[] = { "", "-1", "0", "nan", "inf", "1e30", "abc", "999999999", "-999999999" };
        for (int n = 1 + rng.nextInt (3); --n >= 0;)
        {
            auto v = all[rng.nextInt (all.size())];
            const int props = v.getNumProperties();
            switch (rng.nextInt (3))
            {
                case 0:  if (v.getParent().isValid()) v.getParent().removeChild (v, nullptr); break;
                case 1:  if (props > 0) v.setProperty (v.getPropertyName (rng.nextInt (props)), junk[rng.nextInt ((int) std::size (junk))], nullptr); break;
                default: if (props > 0) v.removeProperty (v.getPropertyName (rng.nextInt (props)), nullptr); break;
            }
        }
        auto text = tree.toXmlString();
        if (rng.nextInt (6) == 0) text = text.substring (0, rng.nextInt (text.length()));
        auto f = saved.getSiblingFile ("Damaged" + juce::String (te::editFileSuffix));
        f.replaceWithText (text);
        if (keepDamaged)          // OBSIDIAN_KEEP_DAMAGED: each one kept (with the project it came from) to look at later
        {
            auto keep = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ObsidianDAW-damaged");
            keep.createDirectory();
            f.copyFileTo (keep.getChildFile ("step " + juce::String (done) + juce::String (te::editFileSuffix)));
            saved.copyFileTo (keep.getChildFile ("step " + juce::String (done) + " from" + juce::String (te::editFileSuffix)));
        }
        return f;
    }
    juce::File dir, wav, plucks, saved;
    std::unique_ptr<FakeAudioThread> audio;
    std::map<juce::String, int> counts;
    double started = 0;
    int modalTicks = 0;

    ViewState& view()                    { return mc.view; }
    juce::Array<te::AudioTrack*> tracks()  { return session.tracks(); }
    te::AudioTrack* anyTrack()             { auto t = tracks(); return t.isEmpty() ? nullptr : t[rng.nextInt (t.size())]; }
    te::AudioTrack* trackOf (TrackKind k)
    {
        juce::Array<te::AudioTrack*> list;
        for (auto* t : tracks()) if (Session::kindOf (*t) == k) list.add (t);
        return list.isEmpty() ? nullptr : list[rng.nextInt (list.size())];
    }
    juce::Array<te::Clip*> allClips()
    {
        juce::Array<te::Clip*> list;
        for (auto* t : tracks()) for (auto* c : t->getClips()) list.add (c);
        return list;
    }
    te::Clip* anyClip()                    { auto c = allClips(); return c.isEmpty() ? nullptr : c[rng.nextInt (c.size())]; }
    te::TimePosition anyTime()             { return te::TimePosition::fromSeconds (rng.nextDouble() * 20.0); }

    // First of all: notes played in the piano roll sound through the track's instrument (its meter must move while
    // a note is held, and fall back when it's let go).
    int guideStage = 0, guideTicks = 0;
    float guideOn = -100.0f, guideOff = -100.0f;
    bool guideFailed = false;
    LevelWatcher guideMeter;
    te::AudioTrack::Ptr guideTrack;
    float rawLevel()
    {
        float l = -100.0f;
        if (guideMeter.measurer != nullptr)
            for (int ch = 0; ch < 2; ++ch) l = juce::jmax (l, guideMeter.client.getAndClearAudioLevel (ch).dB);
        return l;
    }
    bool checkingGuideNotes()
    {
        switch (guideStage)
        {
            case 0:
            {
                auto* t = session.addTrack (TrackKind::instrument);
                if (t == nullptr) { guideStage = 4; return false; }
                session.addBuiltIn (*t, "4osc");
                auto* c = session.createMidiClip (*t, { te::TimePosition(), te::TimePosition::fromSeconds (4.0) });
                mc.roll.setClip (c);
                guideTrack = t;
                if (auto* lm = t->getLevelMeterPlugin()) guideMeter.attach (*lm);
                guideStage = 1;
                guideTicks = 0;
                return true;
            }
            case 1:
                rawLevel();
                if (++guideTicks < 60) return true;                 // the engine picks up the new track
                mc.roll.play (60, 110, true);
                guideStage = 2; guideTicks = 0;
                return true;
            case 2:
                guideOn = juce::jmax (guideOn, rawLevel());
                if (++guideTicks < 80) return true;                 // held for a moment
                mc.roll.stopNotes();
                guideStage = 3; guideTicks = 0;
                return true;
            case 3:
            {
                const float l = rawLevel();
                if (guideTicks > 200) guideOff = juce::jmax (guideOff, l);
                if (++guideTicks < 260) return true;               // let it ring out, then listen
                guideFailed = ! (guideOn > -40.0f && guideOff < guideOn - 30.0f);
                std::cout << (guideFailed ? "FAILED" : "PASS") << "  piano roll notes sound through the instrument (held "
                          << juce::String (guideOn, 1) << " dB, after letting go " << juce::String (guideOff, 1) << " dB)" << std::endl;
                guideMeter.detach();
                mc.roll.setClip (nullptr);
                if (guideTrack != nullptr) session.deleteTrack (*guideTrack);
                guideTrack = nullptr;
                session.edit().getUndoManager().clearUndoHistory();
                guideStage = 4;
                return false;
            }
            default: return false;
        }
    }

    // Then: two audio tracks on the same input, only one monitoring. Only that one plays the live input (its meter
    // moves); the other stays silent until it monitors too (the engine monitors per input: see Session::applyInputs).
    int monStage = 0, monTicks = 0;
    float monA = -100.0f, monB = -100.0f, monAOn = -100.0f, monShared = -100.0f, monAfterRender = -100.0f;
    bool monFailed = false;
    LevelWatcher monMeterA, monMeterB;
    te::AudioTrack::Ptr monTrackA, monTrackB;
    static float levelOf (LevelWatcher& w)
    {
        float l = -100.0f;
        if (w.measurer != nullptr)
            for (int ch = 0; ch < 2; ++ch) l = juce::jmax (l, w.client.getAndClearAudioLevel (ch).dB);
        return l;
    }
    bool checkingMonitoring()
    {
        switch (monStage)
        {
            case 0:
            {
                monTrackA = session.addTrack (TrackKind::audio);
                monTrackB = session.addTrack (TrackKind::audio);
                if (monTrackA == nullptr || monTrackB == nullptr || session.numInputChannels() < 1) { monStage = 9; return false; }
                for (auto* t : { monTrackA.get(), monTrackB.get() })
                {
                    session.setStereo (*t, false, false);
                    session.setInputChoice (*t, 0);
                }
                session.setMonitoring (*monTrackA, false);
                session.setMonitoring (*monTrackB, true);
                if (auto* lm = monTrackA->getLevelMeterPlugin()) monMeterA.attach (*lm);
                if (auto* lm = monTrackB->getLevelMeterPlugin()) monMeterB.attach (*lm);
                monStage = 1; monTicks = 0;
                return true;
            }
            case 1:
                levelOf (monMeterA); levelOf (monMeterB);
                if (++monTicks < 60) return true;                   // the engine picks up the new tracks
                monStage = 2; monTicks = 0;
                return true;
            case 2:
                monA = juce::jmax (monA, levelOf (monMeterA));
                monB = juce::jmax (monB, levelOf (monMeterB));
                if (++monTicks < 60) return true;
                session.setMonitoring (*monTrackA, true);
                monStage = 3; monTicks = 0;
                return true;
            case 3:
                if (++monTicks > 60) monAOn = juce::jmax (monAOn, levelOf (monMeterA)); else levelOf (monMeterA);
                if (monTicks < 120) return true;
                monFailed = ! (monB > -40.0f && monA < -80.0f && monAOn > -40.0f);
                std::cout << (monFailed ? "FAILED" : "PASS") << "  only the monitoring track plays the live input (monitoring "
                          << juce::String (monB, 1) << " dB, the other on the same input " << juce::String (monA, 1)
                          << " dB, then monitoring too " << juce::String (monAOn, 1) << " dB)" << std::endl;
                // next: the other track goes stereo (inputs 1 + 2 become a pair), and this mono one moves to input 2:
                // it must be given input 2 only (-32 dB), not the louder input 1 or the two mixed
                session.setStereo (*monTrackB, true, false);
                session.setInputChoice (*monTrackA, 1);
                monStage = 4; monTicks = 0;
                return true;
            case 4:
            {
                const float l = levelOf (monMeterA);
                if (++monTicks > 80) monShared = juce::jmax (monShared, l);
                if (monTicks < 160) return true;
                const bool ok = monShared > -35.0f && monShared < -29.0f;
                monFailed = monFailed || ! ok;
                std::cout << (ok ? "PASS" : "FAILED") << "  a mono track sharing a stereo pair of inputs gets only its own input (input 2 is at -32 dB: "
                          << juce::String (monShared, 1) << " dB)" << std::endl;
                // next: the engine takes the inputs away while it renders (an export, a freeze), and a timer or a
                // message from the interface can ask for the tracks to be put on their inputs right then. Nothing may
                // come of it: afterwards the track still gets input 2 only
                {
                    const te::Edit::ScopedRenderStatus rendering (session.edit(), true);
                    session.applyInputs();
                }
                monStage = 5; monTicks = 0;
                return true;
            }
            case 5:
            {
                const float l = levelOf (monMeterA);
                if (++monTicks > 80) monAfterRender = juce::jmax (monAfterRender, l);
                if (monTicks < 160) return true;
                const bool ok = monAfterRender > -35.0f && monAfterRender < -29.0f;
                monFailed = monFailed || ! ok;
                std::cout << (ok ? "PASS" : "FAILED") << "  ... also after the inputs were asked for during a render ("
                          << juce::String (monAfterRender, 1) << " dB)" << std::endl;
                monMeterA.detach(); monMeterB.detach();
                for (auto* t : { monTrackA.get(), monTrackB.get() }) session.deleteTrack (*t);
                monTrackA = monTrackB = nullptr;
                session.edit().getUndoManager().clearUndoHistory();
                monStage = 9;
                return false;
            }
            default: return false;
        }
    }

    void timerCallback() override
    {
        // a render is running (exporting from the dialog): the app is waiting for it, and so does the test
        if (AppUIBehaviour::rendering)
            return;
        if (checkingGuideNotes() || checkingMonitoring())
            return;
        // a dialog or progress window is up: you couldn't touch the project either
        if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
        {
            auto* top = juce::ModalComponentManager::getInstance()->getModalComponent (0);
            if (auto* task = dynamic_cast<TaskProgressWindow*> (top))
            {
                // exporting or freezing: wait for it, or now and then press Cancel like a user would
                if (++modalTicks == 30 && rng.nextInt (3) == 0) { task->closeButtonPressed(); counts["cancelled a render"]++; }
                return;
            }
            if (auto* sw = dynamic_cast<StartWindow*> (top); sw != nullptr && ++modalTicks > 20)
            {
                sw->closeButtonPressed();                       // the start window: closed like a user would
                counts["closed the start window"]++;
                modalTicks = 0;
                return;
            }
            if (++modalTicks > 120)      // close it like a user would
                if (auto* m = top)
                {
                    if (verbose) std::cout << "   closing dialog: " << m->getName() << std::endl;
                    m->exitModalState (0);
                    counts["closed a dialog"]++;
                    modalTicks = 0;
                }
            return;
        }
        modalTicks = 0;
        for (int i = 0; i < 3 && done < steps; ++i, ++done)
        {
            // a step that holds the app up for seconds is a freeze in the making: say which
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            step();
            if (const auto ms = juce::Time::getMillisecondCounterHiRes() - t0; ms > 2000.0)
            {
                std::cout << "SLOW STEP " << done << " (" << lastWhat << "): " << (int) ms << " ms" << std::endl;
                auto keep = juce::File::getSpecialLocation (juce::File::tempDirectory);
                saved.copyFileTo (keep.getChildFile ("ObsidianDAW-slow-saved" + juce::String (te::editFileSuffix)));
                saved.getSiblingFile ("Damaged" + juce::String (te::editFileSuffix))
                     .copyFileTo (keep.getChildFile ("ObsidianDAW-slow-damaged" + juce::String (te::editFileSuffix)));
            }
        }
        checkMono();
        checkSongEnd();
        checkFolders();
        checkInputs();
        checkSeparate();

        if (done % 5 == 0 && done % 25 != 0)
            checkClipPictures();
        if (done % 25 == 0)
        {
            checkClipPictures();   // first: the half-size picture below makes every clip draw itself again
            // paint everything right now, the slow way, so every paint path runs against the latest state
            auto img = mc.createComponentSnapshot (mc.getLocalBounds(), false, 0.5f);
            juce::ignoreUnused (img);
        }
        if (done % 500 == 0)
            std::cout << "  " << done << " / " << steps << " steps, " << tracks().size() << " tracks, " << allClips().size()
                      << " clips, audio blocks " << (long long) audio->blocks.load() << std::endl;

        if (done >= steps)
            finish();
    }

    // The timeline keeps a picture of each clip and redraws it only when something it shows has changed.
    // Check that: the timeline as shown must look exactly like the timeline with every clip drawn afresh.
    void checkClipPictures()
    {
        auto& lanes = mc.arrange.lanes;
        if (lanes.getWidth() <= 0 || lanes.getHeight() <= 0 || session.peaks == nullptr || session.peaks->busy())
            return;
        if (session.hits != nullptr) session.hits->deliverNow();   // what the app would do before the next frame anyway
        session.peaks->deliverNow();
        mc.arrange.handleUpdateNowIfNeeded();
        auto shown = lanes.createComponentSnapshot (lanes.getLocalBounds(), true, 1.0f);
        for (auto* cv : lanes.clipViews)
            if (auto* cache = cv->getCachedComponentImage())
                cache->invalidateAll();
        auto fresh = lanes.createComponentSnapshot (lanes.getLocalBounds(), true, 1.0f);
        counts["checked the clip pictures"]++;

        // (a take being recorded isn't a kept picture: it's drawn from the recording as it grows, so two looks at it
        // a moment apart are allowed to differ)
        juce::RectangleList<int> live;
        for (auto& lt : lanes.liveTakes) live.add (lt.drawn.expanded (2));
        juce::Image::BitmapData a (shown, juce::Image::BitmapData::readOnly), b (fresh, juce::Image::BitmapData::readOnly);
        int differing = 0;
        for (int y = 0; y < a.height; ++y)
            for (int x = 0; x < a.width; ++x)
            {
                if (! live.isEmpty() && live.containsPoint (x, y)) continue;
                // (smoothed edges can come out a level or two apart where a redraw's pieces meet: the same picture)
                const auto p = a.getPixelColour (x, y), q = b.getPixelColour (x, y);
                if (std::max ({ std::abs (p.getRed() - q.getRed()), std::abs (p.getGreen() - q.getGreen()),
                                  std::abs (p.getBlue() - q.getBlue()), std::abs (p.getAlpha() - q.getAlpha()) }) > 6) ++differing;
            }
        if (differing == 0)
            return;
        if ((session.hits != nullptr && session.hits->hasNews()) || session.peaks->hasNews() || session.peaks->busy())
        {
            counts["hits or a waveform arrived during a picture check"]++;   // the two pictures were taken either side of it: not a fault
            return;
        }
        ++stalePictures;
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory);
        for (auto [img, name] : { std::pair { shown, "shown" }, std::pair { fresh, "fresh" } })
        {
            juce::FileOutputStream out (dir.getChildFile ("ObsidianDAW-stale-" + juce::String (stalePictures) + "-" + name + ".png"));
            out.setPosition (0); out.truncate();
            juce::PNGImageFormat().writeImageToStream (img, out);
        }
        std::cout << "STALE CLIP PICTURE after step " << done << ": " << differing << " pixels differ (saved ObsidianDAW-stale-"
                  << stalePictures << "-*.png in the temp folder)" << std::endl;
    }
    int stalePictures = 0;

    // every audio / instrument track: mono exactly when its hidden mono plugin is there (also after undo / redo)
    int monoMismatches = 0, pastEnd = 0, folderMismatches = 0;
    // a track in a folder plays through it; folders aren't in folders; folded-away tracks take no room
    void checkFolders()
    {
        session.folderSync.handleUpdateNowIfNeeded();     // what the app does a moment after a change
        for (auto* t : tracks())
        {
            auto* f = session.folderOf (*t);
            const bool ok = (f == nullptr || (t->getOutput().getDestinationTrack() == f && Session::kindOf (*t) != TrackKind::folder))
                         && (f != nullptr || t->getOutput().getDestinationTrack() == nullptr)
                         && (! mc.view.isFoldedAway (*t) || mc.view.rowHeight (*t) == 0)
                         && (! Session::isFolder (*t) || (Session::userPlugins (*t).isEmpty() && mc.view.heightOf (*t) == (mc.view.isFoldedAway (*t) ? 0 : ViewState::folderH)));
            if (! ok && ++folderMismatches <= 5)
            {
                auto* dest = t->getOutput().getDestinationTrack();
                std::cout << "FOLDER MISMATCH after step " << done << " on " << t->getName() << ": folder "
                          << (f != nullptr ? f->getName() : juce::String ("none")) << ", plays into " << (dest != nullptr ? dest->getName() : juce::String ("master"))
                          << ", kind " << (int) Session::kindOf (*t) << ", folded away " << (int) mc.view.isFoldedAway (*t)
                          << ", row " << mc.view.rowHeight (*t) << ", prop " << t->state.getProperty ("obsFolder").toString()
                          << ", plugins " << Session::userPlugins (*t).size() << std::endl;
            }
        }
    }
    // the song ends after bar 300: stopped, the playhead is never past it (playing, only for a moment); nor the view
    void checkSongEnd()
    {
        mc.arrange.handleUpdateNowIfNeeded();        // what the app does a moment after a change (before the next frame)
        mc.songEnd.timerCallback();
        auto& v = mc.view;
        const auto at = session.transport().getPosition(), end = v.endTime();
        const bool moving = session.transport().isPlaying() || session.transport().isRecording();
        if ((! moving && at > end + te::TimeDuration::fromSeconds (1.0e-6)) || at > end + te::TimeDuration::fromSeconds (1.0)
            || v.scrollBeats > v.maxScroll() + 1.0e-6)
            if (++pastEnd <= 5)
                std::cout << "PAST THE END after step " << done << ": playhead " << at.inSeconds() << " s (end " << end.inSeconds() << ", playing " << (int) moving << ", looping " << (int) session.transport().looping.get() << ", dragging " << (int) session.transport().isUserDragging()
                          << " s), scroll " << v.scrollBeats << " (max " << v.maxScroll() << ")" << std::endl;
    }
    void checkMono()
    {
        for (auto* t : tracks())
        {
            if (Session::kindOf (*t) == TrackKind::fx) continue;
            int monos = 0;
            for (auto* p : t->pluginList.getPlugins()) if (dynamic_cast<MonoPlugin*> (p)) ++monos;
            if (monos != (session.isStereo (*t) ? 0 : 1))
            {
                if (++monoMismatches <= 5)
                    std::cout << "MONO MISMATCH after step " << done << " on " << t->getName() << ": stereo " << (int) session.isStereo (*t)
                              << ", mono plugins " << monos << std::endl;
            }
            // the stages that keep one-sided sound in the middle: "in" first on an audio track, "out" after the
            // plugins of a stereo audio or instrument track
            const auto kind = Session::kindOf (*t);
            int ins = 0, outs = 0, inAt = -1, outAt = -1, lastUser = -1;
            auto& pl = t->pluginList;
            for (int i = 0; i < pl.size(); ++i)
                if (auto* c = dynamic_cast<CentrePlugin*> (pl[i])) { if (c->isInput()) { ++ins; inAt = i; } else { ++outs; outAt = i; } }
            for (auto* u : session.userPlugins (*t)) lastUser = juce::jmax (lastUser, pl.indexOf (u));
            const bool wantIn = kind == TrackKind::audio;
            const bool wantOut = (kind == TrackKind::audio || kind == TrackKind::instrument) && session.isStereo (*t);
            if (ins != (wantIn ? 1 : 0) || outs != (wantOut ? 1 : 0) || (wantIn && inAt != 0) || (wantOut && outAt < lastUser))
            {
                if (++monoMismatches <= 5)
                    std::cout << "CENTRE MISMATCH after step " << done << " on " << t->getName() << ": kind " << (int) kind
                              << ", stereo " << (int) session.isStereo (*t) << ", in " << ins << " at " << inAt << ", out " << outs
                              << " at " << outAt << ", last plugin at " << lastUser << ":";
                    for (auto* p : pl.getPlugins()) std::cout << " " << p->getPluginType();
                    std::cout << std::endl;
            }
        }
    }

    // every audio track: plays its input live exactly when it monitors (its own setting, whatever other tracks on the
    // same input do), and an input monitors exactly when a track on it does (also after undo / redo, open, delete)
    int inputMismatches = 0, inputsBusy = 0;
    // everything about the inputs in one line: each input with its channels and the tracks on it, which pairs are
    // paired, and what each audio track wants and has
    juce::String inputsNow()
    {
        juce::String text;
        auto& dm = session.engine.getDeviceManager();
        if (session.edit().getCurrentPlaybackContext() == nullptr) text << "(no inputs: rendering " << (int) session.edit().isRendering() << ") ";
        for (auto* inst : session.instances (TrackKind::audio))
        {
            text << "[" << inst->getInputDevice().getName() << " ch";
            if (auto* wd = dynamic_cast<te::WaveInputDevice*> (&inst->getInputDevice()))
                for (auto& ch : wd->getChannels()) text << " " << (int) ch.indexInDevice;
            text << (inst->isRecording() ? " writing" : "") << " ->";
            for (auto id : inst->getTargets())
                if (auto* x = te::findTrackForID (session.edit(), id)) text << " " << x->getName(); else text << " ?" << id.toString();
            text << "] ";
        }
        text << "paired:";
        for (int p = 0; p + 1 < session.numInputChannels(); p += 2) text << " " << (int) dm.isDeviceInChannelStereo (p);
        for (auto* t : tracks())
            if (Session::kindOf (*t) == TrackKind::audio)
            {
                text << " | " << t->getName() << (session.isStereo (*t) ? " st" : " mono") << " in " << session.inputChannelOf (*t)
                     << (session.isMonitoring (*t) ? " mon" : "") << (t->isFrozen (te::Track::anyFreeze) ? " frozen" : "");
                for (auto* p : t->pluginList.getPlugins())
                    if (auto* c = dynamic_cast<CentrePlugin*> (p); c != nullptr && c->isInput())
                        text << " pick " << c->pick.load() << "/" << c->state.getProperty ("pick", -99).toString();
            }
        if (session.inputsRetry.isTimerRunning()) text << " (retrying)";
        if (session.transport().isRecording()) text << " (recording)";
        return text;
    }
    void checkInputs()
    {
        // what the app does a moment after a change: the interface's inputs finish being rebuilt, the session hears
        // of it, and puts the tracks on their inputs
        session.engine.getDeviceManager().dispatchPendingUpdates();
        session.engine.getDeviceManager().dispatchPendingMessages();
        session.handleUpdateNowIfNeeded();
        if (session.transport().isRecording())
            return;                                       // tracks stay on their inputs until the take ends
        if (session.inputsRetry.isTimerRunning())
            session.applyInputs();                        // ... and are put right a moment after it
        if (session.inputsRetry.isTimerRunning())
        {
            // the engine is still writing the take: the tracks are moved when it's done (tried again 4 times a second)
            if (++inputsBusy <= 3) std::cout << "(inputs busy after a take at step " << done << ")" << std::endl;
            return;
        }
        std::map<te::InputDevice*, bool> wanted;
        for (auto* inst : session.instances (TrackKind::audio))
            for (auto* t : tracks())
                if (Session::kindOf (*t) == TrackKind::audio && inst->getTargets().contains (t->itemID))
                    wanted[&inst->getInputDevice()] |= session.isMonitoring (*t);
        // each audio track with an input is on exactly one input device (and none without one)
        for (auto* t : tracks())
            if (Session::kindOf (*t) == TrackKind::audio)
            {
                int on = 0;
                for (auto* inst : session.instances (TrackKind::audio))
                    if (inst->getTargets().contains (t->itemID)) ++on;
                const bool hasInput = session.inputChoice (*t) >= 0;
                if (on != (hasInput ? 1 : 0) && ++inputMismatches <= 5)
                {
                    std::cout << "INPUT MISMATCH after step " << done << " on " << t->getName() << ": input " << session.inputChoice (*t)
                              << " (channel " << session.inputChannelOf (*t) << ", stereo " << (int) session.isStereo (*t) << "), on " << on << " input devices;";
                    for (auto* inst : session.instances (TrackKind::audio))
                    {
                        std::cout << " [" << inst->getInputDevice().getName() << ":";
                        for (auto id : inst->getTargets())
                            if (auto* x = te::findTrackForID (session.edit(), id)) std::cout << " " << x->getName();
                        std::cout << "]";
                    }
                    std::cout << std::endl;
                }
            }
        for (auto* inst : session.instances (TrackKind::audio))
        {
            auto& d = inst->getInputDevice();
            const bool on = d.getMonitorMode() == te::InputDevice::MonitorMode::on;
            if (on != wanted[&d] && ++inputMismatches <= 5)
                std::cout << "INPUT MISMATCH after step " << done << ": " << d.getName() << " monitors " << (int) on
                          << ", tracks on it want " << (int) wanted[&d] << std::endl;
            for (auto* t : tracks())
                if (Session::kindOf (*t) == TrackKind::audio && inst->getTargets().contains (t->itemID)
                    && inst->isLivePlayEnabled (*t) != (on && session.isMonitoring (*t)) && ++inputMismatches <= 5)
                    std::cout << "INPUT MISMATCH after step " << done << " on " << t->getName() << ": monitoring "
                              << (int) session.isMonitoring (*t) << ", plays " << d.getName() << " live "
                              << (int) inst->isLivePlayEnabled (*t) << std::endl;
        }
        // a mono track on a stereo pair of inputs (a stereo track uses the pair) takes only its own input
        for (auto* t : tracks())
            if (Session::kindOf (*t) == TrackKind::audio)
            {
                int expected = -1;
                if (! session.isStereo (*t))
                    if (auto* inst = session.instanceOn (*t))
                        if (auto* wd = dynamic_cast<te::WaveInputDevice*> (&inst->getInputDevice()); wd != nullptr && wd->isStereoPair())
                            expected = session.inputChannelOf (*t) & 1;
                for (auto* p : t->pluginList.getPlugins())
                    if (auto* c = dynamic_cast<CentrePlugin*> (p); c != nullptr && c->isInput() && c->pick.load() != expected && ++inputMismatches <= 5)
                        std::cout << "INPUT MISMATCH after step " << done << " (" << recent.joinIntoString (", ") << ") on " << t->getName() << ": takes input side "
                                  << c->pick.load() << " of its pair, should be " << expected << "\n   " << inputsNow() << std::endl;
            }
        // ... and putting the tracks on their inputs again changes nothing (it's done after every change, so what it
        // leaves is where things must stay). Now and then only: the rest of the time the test just looks.
        if (done % 30 == 0)
        {
            const auto before = inputsNow();
            session.applyInputs();
            if (const auto after = inputsNow(); after != before && ++inputMismatches <= 5)
                std::cout << "INPUT MISMATCH after step " << done << " (" << recent.joinIntoString (", ") << "): the inputs changed when they were applied again\n   before: "
                          << before << "\n   after:  " << after << std::endl;
        }
        // an instrument track is on one MIDI input at most (on two, each note would reach it twice)
        for (auto* t : tracks())
            if (Session::kindOf (*t) == TrackKind::instrument)
            {
                int on = 0;
                for (auto* inst : session.instances (TrackKind::instrument))
                    if (inst->getTargets().contains (t->itemID)) ++on;
                if (on > 1 && ++inputMismatches <= 5)
                    std::cout << "INPUT MISMATCH after step " << done << " on " << t->getName() << ": on " << on << " MIDI inputs at once" << std::endl;
            }
        // instrument tracks the same: one plays the keyboard live exactly when it monitors (not because another does)
        for (auto* inst : session.instances (TrackKind::instrument))
            for (auto* t : tracks())
                if (Session::kindOf (*t) == TrackKind::instrument && inst->getTargets().contains (t->itemID))
                {
                    const auto mode = inst->getInputDevice().getMonitorMode();
                    const bool expected = Session::wantsMonitoring (*t) && (mode == te::InputDevice::MonitorMode::on
                                              || (mode == te::InputDevice::MonitorMode::automatic && inst->isRecordingEnabled (t->itemID)));
                    if (inst->isLivePlayEnabled (*t) != expected && ++inputMismatches <= 5)
                        std::cout << "INPUT MISMATCH after step " << done << " on " << t->getName() << ": monitoring "
                                  << (int) Session::wantsMonitoring (*t) << ", plays " << inst->getInputDevice().getName() << " live "
                                  << (int) inst->isLivePlayEnabled (*t) << std::endl;
                }
    }

    // every track is its own: no two tracks, parts or plugins share an ID (a plugin window or an automation lane
    // would reach the other one), no two FX tracks share a bus (a send would reach both), and a track's automation
    // lane shows one of its own settings
    int sharedThings = 0;
    void checkSeparate()
    {
        std::map<te::EditItemID, juce::String> seen;
        auto note = [&] (te::EditItemID id, const juce::String& what)
        {
            auto [it, isNew] = seen.emplace (id, what);
            if (! isNew && ++sharedThings <= 5)
                std::cout << "SHARED after step " << done << " (" << recent.joinIntoString (", ") << "): " << what << " has the same ID as " << it->second << std::endl;
        };
        std::map<int, juce::String> buses;
        for (auto* t : tracks())
        {
            note (t->itemID, "track " + t->getName());
            for (auto* c : t->getClips()) note (c->itemID, "part " + c->getName() + " on " + t->getName());
            for (auto* p : t->pluginList.getPlugins()) note (p->itemID, p->getName() + " on " + t->getName());
            if (Session::kindOf (*t) == TrackKind::fx)
            {
                const int bus = session.busOf (*t);
                if (auto [it, isNew] = buses.emplace (bus, t->getName()); ! isNew && ++sharedThings <= 5)
                    std::cout << "SHARED after step " << done << ": FX tracks " << t->getName() << " and " << it->second << " on bus " << bus << std::endl;
            }
            if (auto* p = mc.view.autoParamOf (*t); p != nullptr && p->getPlugin() != nullptr
                && t->pluginList.indexOf (p->getPlugin()) < 0 && ++sharedThings <= 5)
                std::cout << "SHARED after step " << done << ": " << t->getName() << "'s automation lane shows " << p->getPlugin()->getName()
                          << " of another track" << std::endl;
        }
        for (auto* p : session.edit().getMasterPluginList().getPlugins()) note (p->itemID, p->getName() + " on the master");
        // a send reaches an FX track that's there (one left over would reach whichever FX track gets its bus next)
        for (auto* t : tracks())
            for (auto* p : t->pluginList.getPlugins())
                if (auto* as = dynamic_cast<te::AuxSendPlugin*> (p); as != nullptr && buses.count (as->getBusNumber()) == 0 && ++sharedThings <= 5)
                    std::cout << "SHARED after step " << done << ": " << t->getName() << " sends to bus " << as->getBusNumber() << ", which no FX track has" << std::endl;
    }

    int failures() const { return stalePictures + monoMismatches + pastEnd + folderMismatches + inputMismatches + sharedThings + (guideFailed ? 1 : 0) + (monFailed ? 1 : 0); }

    void finish()
    {
        stopTimer();
        if (stay) { std::cout << "STRESS DONE (staying open with the fake interface running)" << std::endl; return; }
        session.transport().stop (false, false);
        auto secs = (juce::Time::getMillisecondCounterHiRes() - started) / 1000.0;
        std::cout << "STRESS DONE: " << done << " steps in " << juce::String (secs, 1) << " s, audio blocks processed "
                  << (long long) audio->blocks.load() << "\n";
        for (auto& [k, v] : counts) std::cout << "  " << k << ": " << v << "\n";
        if (stalePictures > 0) std::cout << "FAILED: " << stalePictures << " times a clip showed an out-of-date picture\n";
        if (monoMismatches > 0) std::cout << "FAILED: " << monoMismatches << " times a track's mono setting and its mono plugin disagreed\n";
        if (pastEnd > 0) std::cout << "FAILED: " << pastEnd << " times the playhead or the view was past the song's end\n";
        if (folderMismatches > 0) std::cout << "FAILED: " << folderMismatches << " times a folder and its tracks disagreed\n";
        if (inputMismatches > 0) std::cout << "FAILED: " << inputMismatches << " times a track's monitoring and what it played live disagreed\n";
        if (sharedThings > 0) std::cout << "FAILED: " << sharedThings << " times two tracks shared something that should be their own\n";
        if (guideFailed) std::cout << "FAILED: notes played in the piano roll made no sound\n";
        if (monFailed) std::cout << "FAILED: the live input reached a track it shouldn't have (the checks at the start)\n";
        std::cout << std::flush;
        audio.reset();
        juce::JUCEApplication::getInstance()->setApplicationReturnValue (failures() > 0 ? 1 : 0);
        juce::MessageManager::callAsync ([this] { delete this; });     // before the app (and the engine) close
        juce::JUCEApplication::quit();
       #if JUCE_LINUX
        // JUCE's Linux message loop can miss a quit that arrives while a nested loop has just run (it then waits
        // for an event that never comes). Only a test run ends this way, so it ends itself if that happens.
        const int code = failures() > 0 ? 1 : 0;
        std::thread ([code]
        {
            std::this_thread::sleep_for (std::chrono::seconds (20));
            std::cout << "STRESS: the app didn't close by itself after the run (a Linux message-loop quirk); ending it" << std::endl;
            std::_Exit (code);
        }).detach();
       #endif
    }

    void step()
    {
        auto& s = session;
        auto& v = view();
        int pick = rng.nextInt (mouseWeight > 0 ? 100 + mouseWeight : 100);
        if (focusNew && rng.nextInt (4) == 0) pick = 98;          // --focus-new: much more of the newest things
        if (damage && rng.nextInt (6) == 0) pick = 95;            // --damage: save / reopen, mostly damaged copies
        juce::String what;
        if (verbose) std::cout << "step " << done << " pick " << pick << std::endl;

        if (pick < 6)
        {
            what = "add track";
            s.mark (what);
            auto kind = (TrackKind) rng.nextInt (3);
            if (auto* t = s.addTrack (kind, rng.nextInt (juce::jmax (1, tracks().size() + 1))))
                if (kind == TrackKind::instrument && rng.nextBool()) mc.addPluginByKey ("builtin:4osc", t);
        }
        else if (pick < 9)
        {
            what = "delete track";
            if (tracks().size() > 1) if (auto* t = anyTrack()) { s.mark (what); s.deleteTrack (*t); }
        }
        else if (pick < 11)
        {
            what = "duplicate track";
            if (auto* t = anyTrack(); t != nullptr && tracks().size() < 24) { s.mark (what); s.duplicateTrack (*t); }
        }
        else if (pick < 17)
        {
            what = "import audio";
            if (auto* t = trackOf (TrackKind::audio)) { s.mark (what); s.importFile (rng.nextBool() ? wav : plucks, *t, anyTime()); }
        }
        else if (pick < 22)
        {
            what = "midi clip + notes";
            if (auto* t = trackOf (TrackKind::instrument))
            {
                s.mark (what);
                auto a = anyTime();
                if (auto* c = s.createMidiClip (*t, { a, a + te::TimeDuration::fromSeconds (2.0 + rng.nextDouble() * 4.0) }))
                    for (int n = rng.nextInt (12); --n >= 0;)
                        c->getSequence().addNote (36 + rng.nextInt (48), te::BeatPosition::fromBeats (rng.nextInt (16) * 0.25),
                                                  te::BeatDuration::fromBeats (0.25 + rng.nextInt (4) * 0.25), 30 + rng.nextInt (97), 0, &s.edit().getUndoManager());
            }
        }
        else if (pick < 26)
        {
            what = "split";
            if (auto* c = anyClip()) { s.mark (what); auto r = c->getEditTimeRange(); s.splitAt ({ c }, r.getStart() + r.getLength() * rng.nextDouble()); }
        }
        else if (pick < 31)
        {
            what = "move clip";
            if (auto* c = anyClip())
            {
                s.mark (what);
                if (rng.nextInt (3) == 0)
                    if (auto* t = trackOf (dynamic_cast<te::MidiClip*> (c) != nullptr ? TrackKind::instrument : TrackKind::audio))
                        c->moveTo (*t);
                c->setStart (anyTime(), false, true);
            }
        }
        else if (pick < 34)
        {
            what = "trim clip";
            if (auto* c = anyClip())
            {
                s.mark (what);
                auto r = c->getEditTimeRange();
                if (rng.nextBool()) c->setStart (r.getStart() + r.getLength() * (rng.nextDouble() * 0.5), true, false);
                else                c->setEnd (r.getStart() + r.getLength() * (0.5 + rng.nextDouble() * 0.5), true);
            }
        }
        else if (pick < 37)
        {
            what = "delete clip";
            if (auto* c = anyClip()) { s.mark (what); c->removeFromParent(); }
        }
        else if (pick < 45)
        {
            what = "undo";
            for (int n = 1 + rng.nextInt (4); --n >= 0;) s.undo();
        }
        else if (pick < 49)
        {
            what = "redo";
            for (int n = 1 + rng.nextInt (3); --n >= 0;) s.redo();
        }
        else if (pick < 54)
        {
            what = "select + clip command";
            v.selectedClips.clear();
            for (auto* c : allClips()) if (rng.nextInt (3) == 0) v.selectedClips.insert (c->itemID);
            v.changed();
            switch (rng.nextInt (6))
            {
                case 0: mc.deleteSelectedClips(); break;
                case 1: mc.duplicateSelectedClips(); break;
                case 2: mc.copyClips (rng.nextBool()); break;
                case 3: mc.pasteClips(); break;
                case 4: mc.quantizeSelected(); break;
                default: mc.splitAtPlayhead(); break;
            }
        }
        else if (pick < 58)
        {
            what = "open in editor";
            if (auto* c = anyClip()) mc.openClip (*c);
            if (rng.nextInt (8) == 0) { if (mc.rollWins.size() < 3 && rng.nextBool()) mc.toggleRollWindow(); else if (! mc.rollWins.empty()) mc.closeRollWindow (mc.rollWins[(size_t) rng.nextInt ((int) mc.rollWins.size())].roll.get()); }
        }
        else if (pick < 62)
        {
            what = "automation";
            if (auto* t = anyTrack())
            {
                v.autoShown.insert (t->itemID);
                auto params = Session::automationParams (*t);
                if (! params.isEmpty())
                {
                    auto* p = params[rng.nextInt (params.size())];
                    v.autoParam[t->itemID] = ViewState::laneKey (*p);
                    s.mark (what);
                    auto& curve = p->getCurve();
                    if (curve.getNumPoints() > 0 && rng.nextInt (3) == 0) curve.removePoint (rng.nextInt (curve.getNumPoints()));
                    else if (rng.nextInt (4) == 0) v.setShape (*t, (ViewState::Shape) rng.nextInt (3));
                    else curve.addPoint (anyTime(), p->getValueRange().getStart() + rng.nextFloat() * p->getValueRange().getLength(),
                                         ViewState::curveFor (v.shapeOf (*t)));
                }
                v.changed();
            }
        }
        else if (pick < 66)
        {
            what = "sends";
            auto* src = trackOf (rng.nextBool() ? TrackKind::audio : TrackKind::instrument);
            auto* fx = trackOf (TrackKind::fx);
            if (src != nullptr && fx != nullptr)
            {
                s.mark (what);
                auto bus = s.busOf (*fx);
                if (s.sendTo (*src, bus) != nullptr) s.removeSend (*src, bus);
                else if (auto* as = s.addSend (*src, *fx)) as->setGainDb (-60.0f + rng.nextFloat() * 66.0f);
            }
        }
        else if (pick < 71)
        {
            what = "plugins";
            static const char* keys[] = { "builtin:4bandEq", "builtin:compressor", "builtin:reverb", "builtin:delay", "builtin:chorus",
                                          "builtin:phaser", "builtin:lowpass", "builtin:pitchShifter", "builtin:4osc", "builtin:sampler" };
            auto* t = anyTrack();
            if (t != nullptr)
            {
                auto list = Session::userPlugins (*t);
                if (! list.isEmpty() && rng.nextInt (3) == 0)
                {
                    s.mark ("Remove plugin");
                    list[rng.nextInt (list.size())]->deleteFromParent();
                }
                else if (! list.isEmpty() && rng.nextInt (3) == 0)
                    list[rng.nextInt (list.size())]->setEnabled (rng.nextBool());
                else
                {
                    // on a folder: an instrument (it gets a new track in the folder); an effect would only show a notice
                    juce::String key = keys[rng.nextInt ((int) std::size (keys))];
                    if (Session::isFolder (*t) && key != "builtin:4osc" && key != "builtin:sampler") key = "builtin:4osc";
                    mc.addPluginByKey (key, t);
                }
                // close any window it opened, now or a little later
                for (auto* p : t->pluginList.getPlugins())
                    if (rng.nextBool()) p->hideWindowForShutdown();
            }
        }
        else if (pick < 74)
        {
            what = "tempo";
            s.mark (what);
            switch (rng.nextInt (4))
            {
                case 0: s.setBpm (60.0 + rng.nextInt (140)); break;
                case 1: s.setTimeSig (rng.nextBool() ? "3/4" : (rng.nextBool() ? "7/8" : "4/4")); break;
                case 2: s.setTempoMark (4.0 * (1 + rng.nextInt (16)), 70.0 + rng.nextInt (120), 3 + rng.nextInt (3), 4); break;
                default: { auto marks = s.tempoMarks(); if (marks.size() > 1) s.removeTempoMark (marks[1 + (size_t) rng.nextInt ((int) marks.size() - 1)].beat); break; }
            }
        }
        else if (pick < 80)
        {
            what = "view";
            switch (rng.nextInt (8))
            {
                case 6: mc.toggleMixMap(); counts["mix map"]++; break;
                case 7:
                    if (mc.mixMap != nullptr)
                    {
                        // the map's own choices: 2D / 3D, hide, solo, open a folder; and a frame of it
                        auto& st = mc.mixMapState;
                        auto flip = [] (std::set<te::EditItemID>& set, te::EditItemID id) { if (set.count (id) > 0) set.erase (id); else set.insert (id); };
                        auto* t = anyTrack();
                        switch (rng.nextInt (5))
                        {
                            case 0: mc.mixMap->content().setView (rng.nextBool(), rng.nextBool()); break;
                            case 1: if (t != nullptr) flip (st.hidden, t->itemID); break;
                            case 2: if (t != nullptr) flip (st.solo, t->itemID); break;
                            case 3: if (t != nullptr) flip (st.open, t->itemID); mc.mixMap->content().layoutTree(); break;
                            default: break;
                        }
                        mc.mixMap->content().tick();
                        mc.mixMap->content().repaint();
                        counts["mix map choice"]++;
                    }
                    break;
                case 0: v.zoomAround (std::exp ((rng.nextDouble() - 0.5) * 3.0), rng.nextInt (1000)); break;
                case 1: v.scaleHeights (std::exp ((rng.nextDouble() - 0.5) * 2.0)); v.changed(); break;
                case 2: v.scrollBeats = rng.nextDouble() * 64.0; v.scrollY = rng.nextInt (400); v.changed(); break;
                case 3: mc.setBottomTab (rng.nextInt (4)); mc.showBottom = rng.nextInt (5) != 0; mc.resized(); break;
                case 4: if (auto* t = anyTrack()) { v.setHeight (*t, 20 + rng.nextInt (300)); v.changed(); } break;
                default: if (auto* t = anyTrack()) v.selectTrack (t); break;
            }
        }
        else if (pick < 88)
        {
            what = "transport";
            auto& tc = s.transport();
            switch (rng.nextInt (9))
            {
                case 6: case 7: case 8:
                {
                    // the channels button, monitoring and the input, on any audio or instrument track
                    auto* t = rng.nextBool() ? trackOf (TrackKind::audio) : trackOf (TrackKind::instrument);
                    if (t == nullptr) break;
                    if (rng.nextInt (3) == 0) { s.setStereo (*t, ! s.isStereo (*t)); counts["mono/stereo"]++; }
                    else if (rng.nextBool())  { s.setMonitoring (*t, ! s.isMonitoring (*t)); counts["monitor"]++; }
                    else if (Session::kindOf (*t) == TrackKind::audio)
                    {
                        s.setInputChoice (*t, rng.nextInt (juce::jmax (1, s.inputChoices (*t).size() + 1)) - 1);
                        counts["input"]++;
                    }
                    break;
                }
                case 0: mc.togglePlay(); break;
                case 1: tc.setPosition (anyTime()); break;
                case 2: tc.looping = ! tc.looping.get(); tc.setLoopRange ({ anyTime(), te::TimeDuration::fromSeconds (1.0 + rng.nextDouble() * 4.0) }); break;
                case 3: s.edit().clickTrackEnabled = ! s.edit().clickTrackEnabled.get(); break;
                case 4:
                {
                    // record a little: arm a track on an input, record, stop
                    if (auto* t = trackOf (TrackKind::audio))
                    {
                        s.setInput (*t, rng.nextInt (2));
                        s.setArmed (*t, true);
                        if (! tc.isRecording()) tc.record (false); else tc.stop (false, false);
                        counts["record"]++;
                    }
                    break;
                }
                default: tc.stop (false, false); break;
            }
        }
        else if (pick < 91)
        {
            what = "keys";
            static const juce::KeyPress keys[] = {
                juce::KeyPress (juce::KeyPress::spaceKey), juce::KeyPress (juce::KeyPress::deleteKey), juce::KeyPress (juce::KeyPress::homeKey),
                juce::KeyPress (juce::KeyPress::escapeKey), juce::KeyPress ('x'), juce::KeyPress ('q'), juce::KeyPress ('1'), juce::KeyPress ('2'),
                juce::KeyPress ('3'), juce::KeyPress ('4'), juce::KeyPress ('+'), juce::KeyPress ('-'), juce::KeyPress ('f'), juce::KeyPress ('m'),
                juce::KeyPress ('s'), juce::KeyPress ('l'), juce::KeyPress ('c'),
                juce::KeyPress (juce::KeyPress::leftKey), juce::KeyPress (juce::KeyPress::rightKey), juce::KeyPress (juce::KeyPress::upKey),
                juce::KeyPress (juce::KeyPress::downKey), juce::KeyPress (juce::KeyPress::rightKey, juce::ModifierKeys::shiftModifier, 0),
                juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0), juce::KeyPress ('y', juce::ModifierKeys::commandModifier, 0),
                juce::KeyPress ('d', juce::ModifierKeys::commandModifier, 0), juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0),
                juce::KeyPress ('c', juce::ModifierKeys::commandModifier, 0), juce::KeyPress ('x', juce::ModifierKeys::commandModifier, 0),
                juce::KeyPress ('v', juce::ModifierKeys::commandModifier, 0), juce::KeyPress ('t', juce::ModifierKeys::commandModifier, 0),
                juce::KeyPress (juce::KeyPress::numberPad0), juce::KeyPress (juce::KeyPress::numberPad0), juce::KeyPress (juce::KeyPress::insertKey),
            };
            mc.keyPressed (keys[rng.nextInt ((int) std::size (keys))]);
        }
        else if (pick >= 94 && pick < 97)
        {
            what = "save / reopen";
            switch (damage && rng.nextBool() ? 3 : rng.nextInt (5))
            {
                case 0: s.saveAs (saved); break;
                case 1: if (saved.existsAsFile()) s.open (saved); break;
                case 2: s.newProject(); break;
                case 3: if (auto f = damagedCopy(); f.existsAsFile()) { what = "open a damaged project"; s.open (f); } break;
                default: if (saved.existsAsFile()) { s.open (saved); Session::emergencySave(); s.openRecovered (saved); } break;
            }
        }
        else if (pick >= 100)
        {
            what = mouseStep();
        }
        else if (pick < 94)
        {
            what = "keys in the piano roll";
            if (mc.roll.getClip() == nullptr)
                for (auto* c : allClips()) if (dynamic_cast<te::MidiClip*> (c) != nullptr) { mc.openClip (*c); break; }
            static const juce::KeyPress keys[] = {
                juce::KeyPress (juce::KeyPress::deleteKey), juce::KeyPress (juce::KeyPress::backspaceKey), juce::KeyPress (juce::KeyPress::homeKey),
                juce::KeyPress (juce::KeyPress::endKey), juce::KeyPress (juce::KeyPress::escapeKey), juce::KeyPress ('q'),
                juce::KeyPress (juce::KeyPress::leftKey), juce::KeyPress (juce::KeyPress::rightKey), juce::KeyPress (juce::KeyPress::upKey),
                juce::KeyPress (juce::KeyPress::downKey), juce::KeyPress (juce::KeyPress::spaceKey),
                juce::KeyPress (juce::KeyPress::upKey, juce::ModifierKeys::shiftModifier, 0),
                juce::KeyPress (juce::KeyPress::leftKey, juce::ModifierKeys::shiftModifier, 0),
                juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0), juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0),
                juce::KeyPress ('1'), juce::KeyPress ('2'), juce::KeyPress ('3'), juce::KeyPress ('4'), juce::KeyPress (juce::KeyPress::numberPad0),
            };
            mc.roll.keyPressed (keys[rng.nextInt ((int) std::size (keys))]);
        }
        else if (rng.nextBool())
        {
            // tonight's additions: renaming, track heights, the song's end, the start window
            what = "rename / height / song end / start window";
            auto list = tracks();
            switch (rng.nextInt (10))
            {
                case 8:
                {
                    // markers: add (by key or directly), move, rename, remove, jump to them
                    counts["markers"]++;
                    auto ms = s.markers();
                    const int op = rng.nextInt (6);
                    if (op == 0 || ms.empty())
                    {
                        if (rng.nextBool()) mc.keyPressed (juce::KeyPress ('m', juce::ModifierKeys::commandModifier, 0));
                        else s.addMarker (rng.nextDouble() * mc.view.endBeat());
                    }
                    else
                    {
                        auto m = ms[(size_t) rng.nextInt ((int) ms.size())];
                        if (op == 1) s.moveMarker (m.state, rng.nextDouble() * mc.view.endBeat(), true);
                        else if (op == 2) s.renameMarker (m.state, rng.nextBool() ? "Chorus" : "Verse " + juce::String (rng.nextInt (5)));
                        else if (op == 3) { s.removeMarker (m.state); }
                        else
                        {
                            static const juce::KeyPress keys[] = {
                                juce::KeyPress (juce::KeyPress::numberPad1), juce::KeyPress (juce::KeyPress::numberPad2), juce::KeyPress (juce::KeyPress::numberPad9),
                                juce::KeyPress (juce::KeyPress::leftKey, juce::ModifierKeys::commandModifier, 0),
                                juce::KeyPress (juce::KeyPress::rightKey, juce::ModifierKeys::commandModifier, 0) };
                            mc.keyPressed (keys[rng.nextInt ((int) std::size (keys))]);
                        }
                    }
                    break;
                }
                case 9:
                {
                    // the piano roll's drum mode, for whatever part is open
                    counts["drum mode"]++;
                    if (mc.roll.getClip() == nullptr)
                        for (auto* c : allClips()) if (dynamic_cast<te::MidiClip*> (c) != nullptr) { mc.openClip (*c); break; }
                    if (mc.roll.getClip() != nullptr)
                    {
                        if (rng.nextBool()) mc.roll.setDrumMode (! mc.roll.drumMode, true);
                        else mc.roll.updateDrums (true);
                    }
                    break;
                }
                case 5: case 6:
                {
                    // folders: a new one, a track in or out, fold / unfold, or a folder removed (keeping its tracks)
                    counts["folders"]++;
                    auto* t = list[rng.nextInt (juce::jmax (1, list.size()))];
                    if (t == nullptr) break;
                    te::AudioTrack* folder = nullptr;
                    for (auto* x : list) if (Session::kindOf (*x) == TrackKind::folder) folder = x;
                    const int op = rng.nextInt (8);
                    if (verbose) std::cout << "   folder op " << op << " on " << t->getName() << (folder != nullptr ? " folder " + folder->getName() : juce::String()) << std::endl;
                    switch (op)
                    {
                        case 0: if (Session::kindOf (*t) != TrackKind::folder) s.newFolderWith ({ t }); break;
                        case 1: if (folder != nullptr) s.putInFolder (*t, *folder); break;
                        case 2: s.takeOutOfFolder (*t); break;
                        case 3: if (folder != nullptr) { s.setFolded (*folder, ! s.isFolded (*folder)); mc.view.refreshFolders(); mc.view.changed(); } break;
                        case 5: if (folder != nullptr) { s.mark ("Mute"); if (rng.nextBool()) folder->setMute (! folder->isMuted (false)); else folder->setSolo (! folder->isSolo (false)); } break;
                        case 6:
                            // the folder's settings › Add a track to it
                            if (folder != nullptr && s.tracks().size() < 24)
                            {
                                if (s.isFolded (*folder)) { s.setFolded (*folder, false); mc.view.refreshFolders(); }
                                mc.view.selectTrack (folder);
                                mc.newTrack (rng.nextBool() ? TrackKind::audio : TrackKind::instrument);
                            }
                            break;
                        default: if (folder != nullptr && rng.nextInt (3) == 0) { s.mark ("Remove track"); mc.setRollClip (nullptr); mc.editor.setClip (nullptr); s.deleteTrack (*folder); } break;
                    }
                    break;
                }
                case 7: if (auto* t = list[rng.nextInt (juce::jmax (1, list.size()))]) { s.mark ("Track colour"); t->setColour (rng.nextBool() ? Theme::trackColours[rng.nextInt (10)] : juce::Colour()); } break;
                case 0: if (auto* t = list[rng.nextInt (juce::jmax (1, list.size()))]) s.renameTrack (*t, rng.nextBool() ? "Lead" : "Rhythm " + juce::String (rng.nextInt (9))); break;
                case 1: if (auto* t = list[rng.nextInt (juce::jmax (1, list.size()))]) mc.view.setHeight (*t, 20 + rng.nextInt (180)); break;
                case 2:
                {
                    // near the end of bar 300, then play: it must stop there by itself
                    s.setPlayhead (mc.view.toTime (mc.view.endBeat() - rng.nextDouble() * 2.0));
                    if (! s.transport().isPlaying()) mc.togglePlay();
                    break;
                }
                case 3: mc.view.scrollBeats = rng.nextDouble() * 2000.0; mc.view.changed(); break;
                default: mc.showStartWindow(); break;
            }
        }
        else
        {
            what = "freeze / settings";
            if (auto* t = trackOf (TrackKind::instrument); t != nullptr && rng.nextInt (4) == 0 && ! t->getClips().isEmpty())
                t->setFrozen (! t->isFrozen (te::Track::individualFreeze), te::Track::individualFreeze);
            else
                mc.openSettings (rng.nextInt (6));
        }
        counts[what]++;
        if (verbose) std::cout << "   done: " << what << std::endl;
        lastWhat = what;
        recent.add (what);
        if (recent.size() > 6) recent.remove (0);
    }
    // ---- the mouse: real down / drag / up sequences (and double-clicks, wheel, right-clicks) sent straight
    // into the editors, with every tool and modifier, the way a hand on a mouse would
    juce::Point<float> anyPoint (juce::Component& c)   { return { rng.nextFloat() * (float) c.getWidth(), rng.nextFloat() * (float) c.getHeight() }; }
    static bool modalUp()                             { return juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0; }

    void mouse (juce::Component& c)
    {
        if (! c.isShowing() || c.getWidth() < 8 || c.getHeight() < 8 || modalUp())
            return;
        auto src = juce::Desktop::getInstance().getMainMouseSource();
        const int kind = rng.nextInt (12);
        int flags = 0;
        if (rng.nextInt (4) == 0) flags |= juce::ModifierKeys::shiftModifier;
        if (rng.nextInt (6) == 0) flags |= juce::ModifierKeys::altModifier;
        if (rng.nextInt (10) == 0) flags |= juce::ModifierKeys::commandModifier;
        const bool right = kind == 0;
        const juce::ModifierKeys keys (flags), held (flags | (right ? juce::ModifierKeys::rightButtonModifier : juce::ModifierKeys::leftButtonModifier));
        const auto now = juce::Time::getCurrentTime();
        const auto a = anyPoint (c);
        auto ev = [&] (juce::Point<float> p, juce::ModifierKeys m, int clicks, bool dragged)
        {
            return juce::MouseEvent (src, p, m, juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f,
                                     &c, &c, now, a, now, clicks, dragged);
        };
        juce::Component::SafePointer<juce::Component> safe (&c);

        if (kind == 1)
        {
            juce::MouseWheelDetails w;
            w.deltaX = (rng.nextFloat() - 0.5f) * 0.3f; w.deltaY = (rng.nextFloat() - 0.5f) * 0.3f;
            w.isReversed = false; w.isSmooth = rng.nextBool(); w.isInertial = false;
            c.mouseWheelMove (ev (a, keys, 0, false), w);
            return;
        }
        if (kind == 2)
        {
            c.mouseMove (ev (a, keys, 0, false));
            return;
        }

        c.mouseDown (ev (a, held, 1, false));
        if (right || safe == nullptr || modalUp()) return;           // a menu or box opened: the user is in that now
        const auto b = rng.nextInt (3) == 0 ? a : anyPoint (c);
        const int n = b == a ? 0 : 1 + rng.nextInt (8);
        for (int i = 1; i <= n; ++i)
        {
            c.mouseDrag (ev (a + (b - a) * ((float) i / (float) n), held, 1, true));
            if (safe == nullptr || modalUp()) return;
        }
        c.mouseUp (ev (b, held, 1, n > 0));
        if (kind == 3 && safe != nullptr && ! modalUp())             // a double-click
        {
            c.mouseDown (ev (a, held, 2, false));
            if (safe == nullptr || modalUp()) return;
            c.mouseDoubleClick (ev (a, held, 2, false));
            if (safe == nullptr || modalUp()) return;
            c.mouseUp (ev (a, held, 2, false));
        }
    }

    juce::String mouseStep()
    {
        auto& v = view();
        if (rng.nextInt (4) == 0) { v.tool = (ViewState::Tool) rng.nextInt (4); v.snap = rng.nextInt (5) != 0; v.changed(); }
        const int where = rng.nextInt (100);
        if (where < 40)  { mouse (mc.arrange.lanes); return "mouse: timeline"; }
        if (where < 48)  { mouse (mc.arrange.ruler); return "mouse: ruler"; }
        if (where < 60)
        {
            juce::Array<juce::Component*> rows;
            for (auto* ch : mc.headers.getChildren()) if (ch->isVisible()) rows.add (ch);
            if (rng.nextInt (5) == 0 || rows.isEmpty()) mouse (mc.headers);
            else mouse (*rows[rng.nextInt (rows.size())]);
            return "mouse: track headers";
        }
        if (where < 78)
        {
            if (mc.roll.getClip() == nullptr || rng.nextInt (6) == 0)
            {
                juce::Array<te::Clip*> midi;
                for (auto* c : allClips()) if (dynamic_cast<te::MidiClip*> (c) != nullptr) midi.add (c);
                if (! midi.isEmpty()) mc.openClip (*midi[rng.nextInt (midi.size())]);
            }
            if (mc.popRoll() != nullptr && rng.nextBool())
            {
                // the popped-out piano roll, in its own window
                mc.popRoll()->tool = (PianoRoll::Tool) rng.nextInt (3);
                mouse (*mc.popRoll());
                return "mouse: popped-out piano roll";
            }
            if (! mc.showBottom || mc.bottomTab != 2) { mc.showBottom = true; mc.setBottomTab (2); mc.resized(); }
            mc.roll.tool = (PianoRoll::Tool) rng.nextInt (3);
            mouse (mc.roll);
            return "mouse: piano roll";
        }
        if (where < 92)
        {
            if (mc.editor.getClip() == nullptr || rng.nextInt (6) == 0)
            {
                juce::Array<te::Clip*> audio;
                for (auto* c : allClips()) if (dynamic_cast<te::WaveAudioClip*> (c) != nullptr) audio.add (c);
                if (! audio.isEmpty()) mc.openClip (*audio[rng.nextInt (audio.size())]);
            }
            if (! mc.showBottom || mc.bottomTab != 3) { mc.showBottom = true; mc.setBottomTab (3); mc.resized(); }
            mouse (mc.editor);
            return "mouse: audio editor";
        }
        if (! mc.showBottom || mc.bottomTab != 0) { mc.showBottom = true; mc.setBottomTab (0); mc.resized(); }
        juce::Array<juce::Component*> all;
        std::function<void (juce::Component&)> collect = [&] (juce::Component& c) { for (auto* ch : c.getChildren()) { if (ch->isShowing()) all.add (ch); collect (*ch); } };
        collect (mc.mixer);
        if (! all.isEmpty()) mouse (*all[rng.nextInt (all.size())]);
        return "mouse: mixer";
    }

public:
    juce::String lastWhat;
    juce::StringArray recent;                    // the last few steps, for a failure's message
    const bool keepDamaged = juce::SystemStats::getEnvironmentVariable ("OBSIDIAN_KEEP_DAMAGED", {}).isNotEmpty();
    bool verbose = false, stay = false, focusNew = false, damage = false;   // --damage: many damaged projects
    int mouseWeight = 0;                       // --mouse: how much of the run is mouse work (out of 100 + this)
};

void startStressTest (MainComponent& m, Session& s, const juce::String& commandLine)
{
    auto stepsArg = commandLine.fromFirstOccurrenceOf ("--stress=", false, false).upToFirstOccurrenceOf (" ", false, false).getIntValue();
    auto seedArg = commandLine.fromFirstOccurrenceOf ("--seed=", false, false).upToFirstOccurrenceOf (" ", false, false).getLargeIntValue();
    auto steps = stepsArg > 0 ? stepsArg : 3000;
    auto seed = seedArg != 0 ? seedArg : juce::Time::currentTimeMillis();
    std::cout << "STRESS: " << steps << " steps, seed " << seed << std::endl;
    auto* t = new StressTest (m, s, steps, seed);      // deletes itself when done
    t->verbose = commandLine.contains ("--verbose");
    t->focusNew = commandLine.contains ("--focus-new");
    t->damage = commandLine.contains ("--damage");
    t->stay = commandLine.contains ("--stay");
    t->mouseWeight = commandLine.contains ("--mouse") ? 100 : 0;
}
