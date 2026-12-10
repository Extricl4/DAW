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

    // A guitar-like take (plucked strings: palm-muted chugs, a ringing chord, a few lead notes, one strum that clips),
    // for looking at the waveform drawing.
    juce::File writeGuitar()
    {
        auto f = dir.getChildFile ("guitar.wav");
        const double sr = 48000.0;
        const int len = (int) (sr * 8);
        std::vector<float> y ((size_t) len, 0.0f);
        juce::Random rng (7);
        auto pluck = [&] (double at, double freq, float amp, double decaySec)
        {
            const int n0 = (int) (at * sr), period = std::max (2, (int) std::round (sr / freq));
            std::vector<float> line ((size_t) period);
            float prev = 0.0f;
            for (auto& v : line) { v = 0.65f * (rng.nextFloat() * 2.0f - 1.0f) + 0.35f * prev; prev = v; }
            const float loss = (float) std::pow (0.001, 1.0 / (decaySec * freq));
            const int n = (int) std::min ((double) (len - n0), decaySec * sr * 1.3);
            for (int i = 0, idx = 0; i < n; ++i, idx = (idx + 1) % period)
            {
                const float cur = line[(size_t) idx], next = line[(size_t) ((idx + 1) % period)];
                line[(size_t) idx] = loss * 0.5f * (cur + next);
                y[(size_t) (n0 + i)] += amp * cur;
            }
        };
        for (int k = 0; k < 8; ++k) pluck (0.1 + k * 0.23, 82.41, 0.55f, 0.13);                 // chugs
        for (double fr : { 82.41, 123.47, 164.81, 207.65, 246.94, 329.63 })                     // E major, strummed
            pluck (2.0 + (fr - 82.41) / 2500.0, fr, 0.22f, 2.6);
        double t = 4.0;
        for (double fr : { 329.63, 392.0, 440.0, 493.88, 440.0 }) { pluck (t, fr, 0.45f, 1.1); t += 0.32; }
        for (double fr : { 82.41, 123.47, 164.81, 207.65, 246.94, 329.63 })                     // a strum that's too loud
            pluck (6.2 + (fr - 82.41) / 3000.0, fr, 0.75f, 1.6);
        juce::AudioBuffer<float> b (1, len);
        for (int i = 0; i < len; ++i) b.setSample (0, i, juce::jlimit (-1.0f, 1.0f, y[(size_t) i]));
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::OutputStream> out (f.createOutputStream().release());
        if (auto w = std::unique_ptr<juce::AudioFormatWriter> (fmt.createWriterFor (out.get(), sr, 1, 24, {}, 0)))
        {
            out.release();
            w->writeFromAudioSampleBuffer (b, 0, len);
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
            const bool guitar = i == 0 && std::getenv ("BENCH_SHOT") != nullptr;
            if (guitar)
            {
                s.importFile (writeGuitar(), *t, te::TimePosition());
                mc.view.setHeight (*t, 150);
            }
            for (int c = guitar ? 2 : 0; c < 30; ++c)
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
            if (std::getenv ("BENCH_CLIP_LOOP") != nullptr)
            {
                auto end = juce::Time::getMillisecondCounter() + 8000;
                while (juce::Time::getMillisecondCounter() < end) clips (true);
            }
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
        row ("after any edit: update the timeline's clips", timeIt (10, [&] { lanes.rebuild(); }));
        if (auto* t = session.tracks()[0])
            if (auto* p = mc.view.autoParamOf (*t))
            {
                auto& curve = p->getCurve();
                float v = curve.getPointValue (1);
                row ("drag an automation point: update + redraw", timeIt (10, [&] {
                    v = v > 0.5f ? 0.2f : 0.8f;
                    curve.movePoint (1, curve.getPointTime (1), v, false);
                    mc.arrange.handleUpdateNowIfNeeded();
                    snap (lanes, lanes.getLocalBounds()); }));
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
            case 20: case 21: case 22: case 23: case 24: case 25:
            {
                // pictures of the guitar take at several zooms, and in the editor below
                struct Shot { const char* name; double pxPerBeat, atSec; };
                static const Shot shots[] = { { "1-take", 60.0, 0.0 }, { "2-chord", 400.0, 1.9 }, { "3-attack", 4000.0, 3.98 },
                                              { "4-samples", 60000.0, 4.0 }, { "5-dots", 200000.0, 4.0005 } };
                const int k = stage - 21;            // stage was already advanced
                if (auto* w = dynamic_cast<te::WaveAudioClip*> (session.tracks()[0]->getClips()[0]))
                {
                    auto h = session.hits->hitsFor (w->getPlaybackFile().getFile());
                    std::cout << "shot " << k << ": hits " << (h ? (int) h->size() : -1) << ", selected track ok "
                              << (int) (session.tracks()[0]->itemID == mc.view.selectedTrack) << std::endl;
                }
                if (k > 0)
                {
                    auto img = mc.createComponentSnapshot (mc.getLocalBounds(), true, 1.0f);
                    juce::File out ("/tmp/wave-" + juce::String (shots[k - 1].name) + ".png");
                    out.deleteFile();
                    juce::FileOutputStream os (out);
                    juce::PNGImageFormat().writeImageToStream (img, os);
                }
                if (k < 5)
                {
                    mc.view.pxPerBeat = shots[k].pxPerBeat;
                    mc.view.scrollBeats = juce::jmax (0.0, mc.view.toBeat (te::TimePosition::fromSeconds (shots[k].atSec)));
                    mc.view.changed();
                    wait = 25;
                }
                else
                {
                    if (auto* c = session.tracks()[0]->getClips()[0]) mc.openClip (*c);
                    mc.showBottom = true;
                    mc.setBottomTab (3);
                    mc.resized();
                    stage = 26;
                    wait = 25;
                }
                break;
            }
            case 26:
            {
                auto img = mc.createComponentSnapshot (mc.getLocalBounds(), true, 1.0f);
                juce::File out ("/tmp/wave-6-editor.png");
                out.deleteFile();
                juce::FileOutputStream os (out);
                juce::PNGImageFormat().writeImageToStream (img, os);
                stage = 5;
                mc.setBottomTab (0);
                mc.resized();
                wait = 10;
                break;
            }
            case 4:
            {
                measure ("Close zoom");
                if (std::getenv ("BENCH_SHOT") != nullptr) { stage = 20; wait = 1; break; }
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
                if (auto* clip = mc.roll.clip.get())
                {
                    // a long, dense part (a drum track at 16ths for 4 minutes), all selected
                    auto& seq = clip->getSequence();
                    for (int n = 0; n < 4000; ++n)
                        seq.addNote (36 + (n * 5) % 24, te::BeatPosition::fromBeats (n * 0.25), te::BeatDuration::fromBeats (0.2), 90, 0, nullptr);
                    mc.roll.keyPressed (juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0));
                    std::cout << "  piano roll, " << seq.getNumNotes() << " notes all selected:" << std::endl;
                    ms = timeIt (10, [&] { snap (mc.roll, mc.roll.getLocalBounds()); });
                    std::cout << "    redraw                                    " << juce::String (ms, 2).paddedLeft (' ', 8) << " ms" << std::endl;
                    bool edge = false;
                    auto p = mc.roll.gridArea().getCentre();
                    ms = timeIt (10, [&] { juce::ignoreUnused (mc.roll.noteAt (p, edge)); });
                    std::cout << "    note under the mouse                      " << juce::String (ms, 2).paddedLeft (' ', 8) << " ms" << std::endl;
                    ms = timeIt (10, [&] { juce::ignoreUnused (mc.roll.selectedNotes()); });
                    std::cout << "    list the selected notes                   " << juce::String (ms, 2).paddedLeft (' ', 8) << " ms" << std::endl;
                    ms = timeIt (4, [&] { mc.roll.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)); });
                    std::cout << "    move them all one step (arrow key)        " << juce::String (ms, 2).paddedLeft (' ', 8) << " ms" << std::endl;
                    ms = timeIt (4, [&] { mc.roll.keyPressed (juce::KeyPress (juce::KeyPress::upKey)); });
                    std::cout << "    transpose them all (arrow key)            " << juce::String (ms, 2).paddedLeft (' ', 8) << " ms" << std::endl;
                    ms = timeIt (2, [&] { session.undo(); });
                    std::cout << "    undo one of those                         " << juce::String (ms, 2).paddedLeft (' ', 8) << " ms" << std::endl;
                }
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
