// --bench: builds a big project (24 tracks, ~600 clips, automation), then measures how long the screen
// takes to draw: the whole window, the timeline, the headers, the playhead moving, scrolling, the mixer
// and the piano roll, at three zoom levels. Prints milliseconds per frame and quits.
// (Software drawing in a test machine: on Windows, JUCE draws with Direct2D, which is faster.)

#include "MainComponent.h"
#include "Core/HitFinder.h"
#include "Arrangement.h"

class Bench : private juce::Timer
{
public:
    Bench (MainComponent& m, Session& s) : mc (m), session (s)
    {
        dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mydaw-bench");
        dir.deleteRecursively();
        dir.createDirectory();
        startTimer (50);
    }

private:
    MainComponent& mc;
    Session& session;
    juce::File dir;
    int stage = 0, wait = 0;

    juce::File writePlucks()
    {
        auto f = dir.getChildFile ("plucks.wav");
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::OutputStream> out (f.createOutputStream().release());
        if (auto w = std::unique_ptr<juce::AudioFormatWriter> (fmt.createWriterFor (out.get(), 48000.0, 2, 24, {}, 0)))
        {
            out.release();
            juce::AudioBuffer<float> b (2, 48000 * 4);
            b.clear();
            for (int n = 0; n < 16; ++n)
                for (int i = 0; i < 20000 && n * 12000 + i < b.getNumSamples(); ++i)
                {
                    auto v = 0.5f * std::sin (i * 0.02f) * std::exp (-i / 5000.0f);
                    b.addSample (0, n * 12000 + i, v);
                    b.addSample (1, n * 12000 + i, v * 0.8f);
                }
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
        return f;
    }

    void build()
    {
        auto& s = session;
        auto wav = writePlucks();
        auto& um = s.edit().getUndoManager();
        for (int i = 0; i < 16; ++i)
        {
            auto* t = i == 0 ? s.tracks()[0] : s.addTrack (TrackKind::audio);
            for (int c = 0; c < 30; ++c)
                s.importFile (wav, *t, te::TimePosition::fromSeconds (c * 4.0));
            if (i < 8)
                for (auto* p : Session::automationParams (*t))
                {
                    for (int k = 0; k < 50; ++k)
                        p->getCurve().addPoint (te::TimePosition::fromSeconds (k * 2.4), p->getValueRange().getStart() + (k % 7) / 7.0f * p->getValueRange().getLength(),
                                                ViewState::curveFor ((ViewState::Shape) (i % 3)));   // straight, smooth and steps lanes
                    if (std::getenv ("BENCH_NOAUTO") == nullptr) mc.view.autoShown.insert (t->itemID);
                    break;
                }
        }
        for (int i = 0; i < 6; ++i)
        {
            auto* t = s.addTrack (TrackKind::instrument);
            for (int c = 0; c < 20; ++c)
                if (auto* mcl = s.createMidiClip (*t, { te::TimePosition::fromSeconds (c * 6.0), te::TimeDuration::fromSeconds (6.0) }))
                    for (int n = 0; n < 64; ++n)
                        mcl->getSequence().addNote (40 + (n * 7) % 36, te::BeatPosition::fromBeats (n * 0.25), te::BeatDuration::fromBeats (0.25), 100, 0, &um);
        }
        s.addTrack (TrackKind::fx);
        s.addTrack (TrackKind::fx);
        um.clearUndoHistory();
        mc.view.selectTrack (s.tracks()[0]);
    }

    static double timeIt (int times, const std::function<void()>& f)
    {
        f();                                                     // warm up
        auto t0 = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < times; ++i) f();
        return (juce::Time::getMillisecondCounterHiRes() - t0) / times;
    }

    static void snap (juce::Component& c, juce::Rectangle<int> area)
    {
        if (c.getWidth() > 0 && c.getHeight() > 0 && ! area.isEmpty())
            juce::ignoreUnused (c.createComponentSnapshot (area, true, 1.0f));
    }

    void measure (const juce::String& zoomName)
    {
        if (std::getenv ("BENCH_SHOT") != nullptr)   // a picture of the window, to check the drawing by eye
        {
            auto img = mc.createComponentSnapshot (mc.getLocalBounds(), true, 1.0f);
            juce::File ("/tmp/bench-" + zoomName.replaceCharacter (' ', '-') + ".png").replaceWithData (nullptr, 0);
            juce::FileOutputStream out (juce::File ("/tmp/bench-" + zoomName.replaceCharacter (' ', '-') + ".png"));
            juce::PNGImageFormat().writeImageToStream (img, out);
        }
        auto& lanes = mc.arrange.lanes;
        auto& v = mc.view;
        auto row = [] (const juce::String& what, double ms)
        {
            std::cout << "  " << what.paddedRight (' ', 44) << juce::String (ms, 2).paddedLeft (' ', 8) << " ms" << std::endl;
        };
        std::cout << zoomName << " (" << juce::String (v.pxPerBeat, 1) << " px per beat, window " << mc.getWidth() << "x" << mc.getHeight() << ")" << std::endl;
        row ("whole window", timeIt (10, [&] { snap (mc, mc.getLocalBounds()); }));
        row ("timeline (all clips in view)", timeIt (10, [&] { snap (lanes, lanes.getLocalBounds()); }));
        {
            juce::Image img (juce::Image::ARGB, juce::jmax (1, lanes.getWidth()), juce::jmax (1, lanes.getHeight()), true);
            row ("  of which: background, grid, automation", timeIt (10, [&] { juce::Graphics g (img); lanes.paint (g); }));
            auto clips = [&] (bool audio)
            {
                juce::Graphics g (img);
                for (auto* ch : lanes.getChildren())
                    if (auto* cv = dynamic_cast<ClipView*> (ch); cv != nullptr && cv->isVisible()
                            && (dynamic_cast<te::WaveAudioClip*> (cv->clip.get()) != nullptr) == audio)
                    {
                        auto area = cv->getBounds().getIntersection (lanes.getLocalBounds());
                        if (area.isEmpty()) continue;
                        g.saveState();
                        g.setOrigin (cv->getPosition());
                        g.reduceClipRegion (area - cv->getPosition());
                        cv->paint (g);
                        g.restoreState();
                    }
            };
            row ("  of which: audio clips", timeIt (10, [&] { clips (true); }));
            row ("  of which: MIDI clips", timeIt (10, [&] { clips (false); }));
        }
        row ("track headers", timeIt (10, [&] { snap (mc.headers, mc.headers.getLocalBounds()); }));
        row ("ruler", timeIt (20, [&] { snap (mc.arrange.ruler, mc.arrange.ruler.getLocalBounds()); }));
        int x = lanes.getWidth() / 3;
        row ("playhead moving (a 4 px strip of the timeline)", timeIt (100, [&] { x = (x + 3) % juce::jmax (1, lanes.getWidth() - 4); snap (lanes, { x, 0, 4, lanes.getHeight() }); }));
        double beats = v.scrollBeats;
        row ("scroll step + redraw the timeline", timeIt (10, [&] { v.scrollBeats = (beats += 0.5); lanes.repaint(); lanes.layoutClips(); snap (lanes, lanes.getLocalBounds()); }));
        if (std::getenv ("BENCH_PLACE_LOOP") != nullptr)
        {
            auto end = juce::Time::getMillisecondCounter() + 8000;
            while (juce::Time::getMillisecondCounter() < end) { v.scrollBeats = (beats += 0.5); lanes.repaint(); lanes.layoutClips(); }
        }
        row ("  of which: placing the clips", timeIt (10, [&] { v.scrollBeats = (beats += 0.5); lanes.repaint(); lanes.layoutClips(); }));
        row ("  redraw, nothing changed", timeIt (10, [&] { snap (lanes, lanes.getLocalBounds()); }));
        row ("header meters, one tick (all tracks)", timeIt (50, [&] { for (auto* h : mc.headers.getChildren()) if (auto* th = dynamic_cast<TrackHeader*> (h)) th->tickMeter(); }));
    }

    void timerCallback() override
    {
        if (wait > 0) { --wait; return; }
        switch (stage++)
        {
            case 0:
            {
                if (auto* top = mc.getTopLevelComponent()) top->setSize (1900, 1060);   // a big window, like full screen
                auto t0 = juce::Time::getMillisecondCounterHiRes();
                build();
                std::cout << "BENCH: built " << session.tracks().size() << " tracks in "
                          << juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 0) << " ms" << std::endl;
                wait = 80;                                       // let thumbnails and hits be made
                break;
            }
            case 1:
            {
                int clips = 0;
                for (auto* t : session.tracks()) clips += t->getClips().size();
                std::cout << "clips: " << clips << std::endl;
                mc.arrange.zoomToFit();
                mc.view.changed();
                wait = 10;
                break;
            }
            case 2: measure ("Whole song"); mc.view.zoomAround (mc.view.pxPerBeat < 20 ? 20.0 / mc.view.pxPerBeat : 1.0, 0); mc.view.changed(); wait = 10; break;
            case 3: measure ("Medium zoom"); mc.view.zoomAround (6.0, 0); mc.view.changed(); wait = 10; break;
            case 4:
            {
                measure ("Close zoom");
                mc.showBottom = true;
                mc.setBottomTab (0);
                mc.resized();
                wait = 10;
                break;
            }
            case 5:
            {
                std::cout << "Bottom panel" << std::endl;
                auto ms = timeIt (10, [&] { snap (mc.mixer, mc.mixer.getLocalBounds()); });
                std::cout << "  mixer                                       " << juce::String (ms, 2).paddedLeft (' ', 8) << " ms" << std::endl;
                for (auto* t : session.tracks())
                    for (auto* c : t->getClips())
                        if (dynamic_cast<te::MidiClip*> (c) != nullptr) { mc.openClip (*c); break; }
                mc.setBottomTab (2);
                mc.resized();
                wait = 10;
                break;
            }
            case 6:
            {
                auto ms = timeIt (10, [&] { snap (mc.roll, mc.roll.getLocalBounds()); });
                std::cout << "  piano roll (64 notes)                       " << juce::String (ms, 2).paddedLeft (' ', 8) << " ms" << std::endl;
                std::cout << "BENCH DONE" << std::endl;
                stopTimer();
                dir.deleteRecursively();
                juce::MessageManager::callAsync ([this] { delete this; });
                juce::JUCEApplication::quit();
                break;
            }
            default: break;
        }
    }
};

void startBench (MainComponent& m, Session& s)
{
    new Bench (m, s);      // deletes itself when done
}
