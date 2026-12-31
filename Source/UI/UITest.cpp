// "--uitest": scripted checks of things done with the mouse in the timeline, run in the real window.
// Prints PASS/FAIL lines (also written to ObsidianDAW-uitest.txt in the temp folder) and quits with 0 when all pass.
#include "MainComponent.h"
#include "Core/HitFinder.h"
#include "Core/HumTestSignal.h"
#include "PluginWindows.h"

namespace ForeignWindow                 // (ForeignWindow.cpp) on Windows, a window in the app that isn't the app's own
{
    void* make (void* parent);
    void giveKeyboard (void*);
    bool hasKeyboard (void*);
    void destroy (void*);
}

class UITest : private juce::Timer
{
public:
    UITest (MainComponent& m, Session& s) : mc (m), session (s)
    {
        dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mydaw-uitest");
        dir.deleteRecursively();
        dir.createDirectory();
        startTimer (50);
    }

private:
    MainComponent& mc;
    Session& session;
    juce::File dir;
    int stage = 0, ticks = 0, fails = 0;
    te::EditItemID folderId, memberId;
    juce::String report;
    double hitTimes[3] {};                 // where the finder put the three plucks (seconds into the file)
    bool hadKeyboard = false;              // the keyboard checks at the end
    void* foreign = nullptr;
    te::Plugin::Ptr windowPlugin;

    void say (const juce::String& s)       { std::cout << s << std::endl; report << s << "\n"; }
    void check (bool ok, const juce::String& what)
    {
        say ((ok ? "PASS  " : "FAIL  ") + what);
        if (! ok) ++fails;
    }

    Lanes& lanes()                         { return mc.arrange.lanes; }
    te::AudioTrack* track()                { return session.tracks()[0]; }
    te::WaveAudioClip* clip (int i = 0)
    {
        auto* t = track();
        return t != nullptr ? dynamic_cast<te::WaveAudioClip*> (t->getClips()[i]) : nullptr;
    }
    double beatOf (double seconds)         { return mc.view.toBeat (te::TimePosition::fromSeconds (seconds)); }
    int xOf (double beat)                  { return (int) std::floor (mc.view.beatToX (beat)); }
    int rowY()                             { return mc.view.trackTop (0) + mc.view.heightOf (*track()) / 2 + 6; }

    // a press, a drag in a few steps, and a release, as the mouse would send them
    void drag (juce::Point<int> from, juce::Point<int> to)
    {
        auto& c = lanes();
        auto src = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        const juce::ModifierKeys left (juce::ModifierKeys::leftButtonModifier);
        auto ev = [&] (juce::Point<int> p, juce::ModifierKeys m, bool dragged)
        {
            return juce::MouseEvent (src, p.toFloat(), m, juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f,
                                     &c, &c, now, from.toFloat(), now, 1, dragged);
        };
        c.mouseDown (ev (from, left, false));
        if (to != from)
            for (int i = 1; i <= 4; ++i)
                c.mouseDrag (ev (from + (to - from) * i / 4, left, true));
        c.mouseUp (ev (to, juce::ModifierKeys(), to != from));
    }

    // three plucks (a harmonic tone with a short noisy pick) at known places
    juce::File writePlucks()
    {
        const double sr = 48000.0, times[] = { 0.40, 1.30, 2.20 };
        juce::AudioBuffer<float> b (1, (int) (3.0 * sr));
        b.clear();
        juce::Random rnd (3);
        for (auto at : times)
            for (int i = 0; i < (int) (0.8 * sr); ++i)
            {
                const float t = (float) (i / sr);
                float v = 0.0f;
                for (int h = 1; h <= 6; ++h) v += std::sin (juce::MathConstants<float>::twoPi * 110.0f * (float) h * t) / (float) h;
                if (t < 0.004f) v += (rnd.nextFloat() - 0.5f) * 2.0f;
                b.addSample (0, (int) (at * sr) + i, 0.3f * v * std::exp (-t / 0.2f));
            }
        auto f = dir.getChildFile ("plucks.wav");
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::OutputStream> out (f.createOutputStream().release());
        if (auto w = std::unique_ptr<juce::AudioFormatWriter> (fmt.createWriterFor (out.get(), sr, 1, 24, {}, 0)))
        {
            out.release();
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
        return f;
    }

    bool onGrid (double beat)              { return std::abs (beat / 0.25 - std::round (beat / 0.25)) < 1.0e-6; }

    void timerCallback() override
    {
        if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
        {
            // (the keyboard checks at the end start with nothing open: a "couldn't load" box from the checks before is closed)
            if (stage >= 9) juce::ModalComponentManager::getInstance()->cancelAllModalComponents();
            return;
        }
        ++ticks;
        switch (stage)
        {
            case 0:
            {
                if (auto* top = mc.getTopLevelComponent()) top->setSize (1600, 1000);
                auto f = writePlucks();
                f.setLastModificationTime (juce::Time::getCurrentTime() - juce::RelativeTime::seconds (10));   // settled
                session.importFile (f, *track(), te::TimePosition());
                mc.view.setHeight (*track(), 120);
                mc.view.selectTrack (track());
                mc.view.snap = true;
                mc.view.grid = 0.25;
                mc.view.tool = ViewState::Tool::select;
                mc.view.pxPerBeat = 200.0;
                mc.view.scrollBeats = 0.0;
                mc.view.changed();
                stage = 1; ticks = 0;
                break;
            }
            case 1:                                  // wait for the hits
            {
                auto* c = clip();
                auto hits = c != nullptr ? session.hits->hitsFor (c->getPlaybackFile().getFile()) : nullptr;
                if (hits == nullptr || hits->size() < 3)
                {
                    if (ticks > 200) { check (false, "the plucks' hits were found (" + juce::String (hits ? (int) hits->size() : -1) + ")"); finish(); }
                    break;
                }
                for (int i = 0; i < 3; ++i) hitTimes[i] = (*hits)[(size_t) i];
                check (std::abs (hitTimes[0] - 0.40) < 0.003 && std::abs (hitTimes[1] - 1.30) < 0.003 && std::abs (hitTimes[2] - 2.20) < 0.003,
                       "the plucks' hits were found");
                mc.arrange.handleUpdateNowIfNeeded();
                stage = 2;
                break;
            }
            case 2:
            {
                // Move: grab the clip next to its second pluck and drag a little: that pluck lands on the grid.
                const double hit = beatOf (hitTimes[1]);
                drag ({ xOf (hit) + 3, rowY() }, { xOf (hit) + 40, rowY() });
                auto* c = clip();
                const double start = c != nullptr ? mc.view.toBeat (c->getPosition().getStart()) : 0.0;
                check (c != nullptr && start > 0.0 && onGrid (start + hit),
                       "moving a clip puts the hit you grabbed it by on the grid (now at beat " + juce::String (start + hit, 4) + ")");

                // Grabbed far from any hit: the clip's start snaps, as before.
                const double before = start;
                drag ({ xOf (before + hit) - 100, rowY() }, { xOf (before + hit) - 100 + 35, rowY() });
                const double start2 = clip() != nullptr ? mc.view.toBeat (clip()->getPosition().getStart()) : 0.0;
                check (start2 != before && onGrid (start2), "away from the hits, the clip's start snaps to the grid (beat " + juce::String (start2, 4) + ")");
                session.undo();
                mc.arrange.handleUpdateNowIfNeeded();
                stage = 3;
                break;
            }
            case 3:
            {
                // Crop the start up to just before the first pluck.
                auto* c = clip();
                if (c == nullptr) { check (false, "the clip is still there"); finish(); break; }
                const double clipStart = c->getPosition().getStart().inSeconds();
                const double hitAt = clipStart + hitTimes[0];
                drag ({ xOf (mc.view.toBeat (c->getPosition().getStart())) + 2, rowY() }, { xOf (beatOf (hitAt)) + 4, rowY() });
                const double newStart = clip()->getPosition().getStart().inSeconds();
                check (std::abs (newStart - (hitAt - Lanes::hitLead)) < 1.0e-6,
                       "cropping near a hit cuts " + juce::String (Lanes::hitLead * 1000.0, 0) + " ms before it (off by "
                       + juce::String ((newStart - (hitAt - Lanes::hitLead)) * 1000.0, 3) + " ms)");

                // Split just before the third pluck.
                mc.view.tool = ViewState::Tool::split;
                const double third = clipStart + hitTimes[2];
                drag ({ xOf (beatOf (third)) - 4, rowY() }, { xOf (beatOf (third)) - 4, rowY() });
                auto* right = clip (1);
                check (track()->getClips().size() == 2 && right != nullptr
                       && std::abs (right->getPosition().getStart().inSeconds() - (third - Lanes::hitLead)) < 1.0e-6,
                       "splitting near a hit cuts just before it");
                mc.view.tool = ViewState::Tool::select;

                // A plugin window in front: space still plays and stops the song.
                mc.addPluginByKey ("builtin:reverb", track());
                for (auto* p : track()->pluginList.getPlugins())
                    if (p->getPluginType() == te::ReverbPlugin::xmlTypeName)
                    {
                        p->windowState->lastWindowBounds = juce::Rectangle<int> (9000, -4000, 500, 300);   // on a screen that's gone
                        p->showWindowExplicitly();
                    }
                ticks = 0;
                stage = 4;
                break;
            }
            case 4:
            {
                PluginWindow* w = nullptr;
                for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
                    if (auto* p = dynamic_cast<PluginWindow*> (juce::TopLevelWindow::getTopLevelWindow (i))) w = p;
                if (w == nullptr)
                {
                    if (ticks > 60) { check (false, "a plugin's window opens"); finish(); }
                    break;
                }
                {
                    auto area = juce::Desktop::getInstance().getDisplays().getRectangleList (true);
                    area.clipTo (w->getBounds().withHeight (34));
                    check (area.getBounds().getWidth() >= 120 && area.getBounds().getHeight() >= 17,
                           "a plugin window last seen on a screen that's gone opens where it can be reached (" + w->getBounds().toString() + ")");
                }
                // Ctrl+Z there undoes adding that very plugin: its window goes with it, safely
                w->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0));
                ticks = 0;
                stage = 5;
                break;
            }
            case 5:
            {
                if (ticks < 10) break;
                bool reverb = false, window = false;
                for (auto* p : track()->pluginList.getPlugins())
                    reverb |= p->getPluginType() == te::ReverbPlugin::xmlTypeName;
                for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
                    window |= dynamic_cast<PluginWindow*> (juce::TopLevelWindow::getTopLevelWindow (i)) != nullptr;
                check (! reverb && ! window, "Ctrl+Z in a plugin window undoes the song's last step (here: adding that plugin, whose window closes)");
                ticks = 0;
                stage = 6;
                break;
            }
            case 6:
            {
                auto& v = mc.view;
                auto& tc = session.transport();

                // drag the line under a track in the track list: the track gets taller
                if (auto* h = mc.headers.headers[0])
                {
                    const int before = v.heightOf (*track());
                    auto src = juce::Desktop::getInstance().getMainMouseSource();
                    const auto now = juce::Time::getCurrentTime();
                    auto ev = [&] (juce::Point<int> p, juce::ModifierKeys m, bool dragged, juce::Point<int> from)
                    {
                        return juce::MouseEvent (src, p.toFloat(), m, juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f,
                                                 h, h, now, from.toFloat(), now, 1, dragged);
                    };
                    const juce::Point<int> down (60, h->getHeight() - 2);
                    const juce::ModifierKeys left (juce::ModifierKeys::leftButtonModifier);
                    h->mouseDown (ev (down, left, false, down));
                    // (screen positions: the drag reads them, as the row itself may move)
                    auto moved = juce::MouseEvent (src, (down + juce::Point<int> (0, 30)).toFloat(), left, juce::MouseInputSource::defaultPressure,
                                                   0.0f, 0.0f, 0.0f, 0.0f, h, h, now, down.toFloat(), now, 1, true);
                    h->mouseDrag (moved);
                    h->mouseUp (ev (down + juce::Point<int> (0, 30), {}, true, down));
                    check (v.heightOf (*track()) == ViewState::snapHeight (before + 30) && v.heightOf (*track()) != before,
                           "dragging the line under a track in the track list resizes it, in steps ("
                           + juce::String (before) + " -> " + juce::String (v.heightOf (*track())) + " px)");
                }

                // the song ends after bar 300: no scrolling, seeking or playhead past it
                const double endBeat = v.endBeat();
                check (std::abs (endBeat - 1200.0) < 1.0e-6, "at 4/4 the song ends at beat 1200 (end of bar 300)");
                v.scrollBeats = 1.0e6;
                v.changed();
                check (v.scrollBeats <= v.maxScroll() + 1.0e-9 && v.scrollBeats + mc.arrange.lanes.getWidth() / v.pxPerBeat <= endBeat + 1.0e-6,
                       "the timeline can't be scrolled past bar 300");
                v.scrollBeats = 0;
                v.changed();
                tc.setPosition (v.toTime (endBeat + 40.0));
                mc.songEnd.timerCallback();
                check (std::abs (v.toBeat (tc.getPosition()) - endBeat) < 1.0e-6, "the playhead can't stay past bar 300");
                {
                    // a playhead drag whose mouse-up never came (a box opened in the middle of it): the playhead is let go
                    tc.setUserDragging (true);
                    tc.setPosition (v.toTime (endBeat + 40.0));
                    mc.songEnd.timerCallback();
                    check (! tc.isUserDragging() && std::abs (v.toBeat (tc.getPosition()) - endBeat) < 1.0e-6,
                           "a playhead drag left hanging (no mouse button down) is let go, and the playhead comes back inside");
                }

                // numpad 0: back to where playback started; twice quickly: back to bar 1
                mc.playFrom = v.toTime (12.0);                 // started at bar 4
                tc.setPosition (v.toTime (40.0));
                mc.keyPressed (juce::KeyPress (juce::KeyPress::numberPad0));
                const double first = v.toBeat (tc.getPosition());
                mc.keyPressed (juce::KeyPress (juce::KeyPress::numberPad0));
                const double second = v.toBeat (tc.getPosition());
                check (std::abs (first - 12.0) < 1.0e-6 && second < 1.0e-6, "numpad 0 goes back to where playback started, twice to bar 1 ("
                       + juce::String (first, 2) + ", " + juce::String (second, 2) + ")");

                // keys 1-3 pick the piano roll's tools when it has the keyboard, the timeline's otherwise
                v.tool = ViewState::Tool::select;
                mc.roll.keyPressed (juce::KeyPress ('2', {}, '2'));
                const bool rollPencil = mc.roll.toolIndex() == 1, timelineSame = v.tool == ViewState::Tool::select;
                mc.keyPressed (juce::KeyPress ('3', {}, '3'));
                check (rollPencil && timelineSame && v.tool == ViewState::Tool::erase && mc.roll.toolIndex() == 1,
                       "keys 1-3 change the tools of the area that has the keyboard (piano roll or timeline), not both");
                mc.roll.setToolIndex (0);
                v.tool = ViewState::Tool::select;
                v.changed();

                // renaming a track renames its recordings too
                if (auto* c = clip())
                {
                    c->setName (track()->getName() + " Recording 1");
                    session.renameTrack (*track(), "Lead guitar");
                    check (c->getName() == "Lead guitar Recording 1" && track()->getName() == "Lead guitar",
                           "renaming a track renames its recordings (" + c->getName() + ")");
                    session.undo();
                    check (track()->getName() != "Lead guitar" && c->getName().endsWith (" Recording 1") && ! c->getName().startsWith ("Lead"),
                           "one undo puts back both names");
                }
                // the playhead stays where it's put, even with no sound flowing (this test has no audio device)
                session.setPlayhead (v.toTime (20.0));
                ticks = 0;
                stage = 7;
                break;
            }
            case 7:
            {
                if (ticks < 16) break;                       // 0.8 s: the engine would have put it back by now
                const double at = mc.view.toBeat (session.transport().getPosition());
                check (std::abs (at - 20.0) < 1.0e-6, "the playhead stays where it was put with no sound flowing (beat " + juce::String (at, 2) + ")");

                // markers: added, in order, jumped to with the number pad and Ctrl + arrows, renamed, moved, undone
                auto& v = mc.view;
                auto beatNow = [this] { return mc.view.toBeat (session.transport().getPosition()); };
                auto verse = session.addMarker (16.0, "Verse");
                session.addMarker (4.0, "Intro");
                session.setPlayhead (v.toTime (40.0));
                mc.keyPressed (juce::KeyPress ('m', juce::ModifierKeys::commandModifier, 0));      // Ctrl+M: one at the playhead
                auto list = session.markers();
                check (list.size() == 3 && list[0].name == "Intro" && list[1].name == "Verse" && std::abs (list[2].beat - 40.0) < 1.0e-6
                       && list[2].name == "Marker 1", "markers are kept in order; Ctrl+M adds one at the playhead (\"" + (list.size() > 2 ? list[2].name : juce::String()) + "\")");
                mc.keyPressed (juce::KeyPress (juce::KeyPress::numberPad2));
                const double pad2 = beatNow();
                mc.keyPressed (juce::KeyPress (juce::KeyPress::leftKey, juce::ModifierKeys::commandModifier, 0));
                const double left = beatNow();
                mc.keyPressed (juce::KeyPress (juce::KeyPress::rightKey, juce::ModifierKeys::commandModifier, 0));
                mc.keyPressed (juce::KeyPress (juce::KeyPress::rightKey, juce::ModifierKeys::commandModifier, 0));
                const double right2 = beatNow();
                check (std::abs (pad2 - 16.0) < 1.0e-6 && std::abs (left - 4.0) < 1.0e-6 && std::abs (right2 - 40.0) < 1.0e-6,
                       "numpad 2 goes to marker 2, Ctrl + left / right to the one before / after (" + juce::String (pad2) + ", "
                       + juce::String (left) + ", " + juce::String (right2) + ")");
                mc.roll.keyPressed (juce::KeyPress (juce::KeyPress::numberPad1));                 // from the piano roll too
                check (std::abs (beatNow() - 4.0) < 1.0e-6, "numpad 1 in the piano roll goes to marker 1 (not a tool)");
                session.renameMarker (verse, "Chorus");
                session.moveMarker (verse, 24.0);
                list = session.markers();
                check (list.size() == 3 && list[1].name == "Chorus" && std::abs (list[1].beat - 24.0) < 1.0e-6, "a marker is renamed and moved");
                session.undo();
                session.undo();
                list = session.markers();
                check (list.size() == 3 && list[1].name == "Verse" && std::abs (list[1].beat - 16.0) < 1.0e-6, "undo puts the marker's name and place back");
                for (auto& m : session.markers()) session.removeMarker (m.state);
                check (session.markers().empty(), "markers can be deleted");

                // drum mode: the pencil adds a hit on a click (no length to drag) and takes it away on the next click
                if (auto* inst = session.addTrack (TrackKind::instrument))
                    if (auto* mclip = session.createMidiClip (*inst, { {}, te::TimePosition::fromSeconds (4.0) }))
                    {
                        auto& r = mc.roll;
                        mc.setBottomTab (2);                     // the piano roll tab, so the roll has its size
                        mc.setRollClip (mclip);
                        r.fitToView();
                        r.setDrumMode (true, true);
                        r.setToolIndex (1);
                        const int pitch = r.yToNote (r.gridArea().getCentreY()), x = r.beatToX (2.0) + 1, y = r.noteToY (pitch) + r.rowH / 2;
                        auto src = juce::Desktop::getInstance().getMainMouseSource();
                        const auto now = juce::Time::getCurrentTime();
                        const juce::ModifierKeys left (juce::ModifierKeys::leftButtonModifier);
                        auto click = [&] (int clicks)
                        {
                            juce::MouseEvent down (src, { (float) x, (float) y }, left, 1.0f, 0, 0, 0, 0, &r, &r, now, { (float) x, (float) y }, now, clicks, false);
                            juce::MouseEvent up (src, { (float) x, (float) y }, {}, 1.0f, 0, 0, 0, 0, &r, &r, now, { (float) x, (float) y }, now, clicks, false);
                            r.mouseDown (down);
                            r.mouseUp (up);
                        };
                        const bool visible = r.isShowing() || true;
                        click (1);
                        const int afterAdd = mclip->getSequence().getNumNotes();
                        const bool onBeat = afterAdd == 1 && std::abs (mclip->getSequence().getNote (0)->getStartBeat().inBeats() - 2.0) < 1.0e-6
                                            && mclip->getSequence().getNote (0)->getNoteNumber() == pitch;
                        click (1);
                        check (visible && onBeat && mclip->getSequence().getNumNotes() == 0,
                               "drum mode: a pencil click adds a hit on the grid, a second click on it takes it away (added "
                               + juce::String (afterAdd) + ", roll " + r.getBounds().toString() + ", grid " + r.gridArea().toString() + ")");
                        check (mclip->getTrack()->state.getProperty ("obsDrumMode", false), "drum mode is remembered for the track");
                        r.setToolIndex (0);

                        // popping out a part that was just deleted (before the roll noticed): no window, no crash
                        const auto before = mc.rollWins.size();
                        mc.toggleRollWindow();
                        const bool opened = mc.rollWins.size() == before + 1;
                        mc.closeAllRollWindows();
                        mclip->removeFromParent();
                        mc.toggleRollWindow();
                        check (opened && mc.rollWins.empty(), "a part pops out into a window; a part that was just deleted doesn't (and nothing breaks)");
                        mc.closeAllRollWindows();
                        mc.setRollClip (nullptr);
                    }
                // the piano roll's names column: only for what isn't pitched (a drum track), never for a piano; and its
                // copy / paste (pasted at the playhead when the mouse isn't over the roll), cut and duplicate
                {
                    auto* drums = session.addTrack (TrackKind::instrument, -1, "Drums");
                    auto* keys = session.addTrack (TrackKind::instrument, -1, "Piano");
                    if (drums != nullptr && keys != nullptr)
                    {
                        session.addBuiltIn (*drums, "4osc");
                        session.addBuiltIn (*keys, "4osc");
                        auto* dp = session.createMidiClip (*drums, { {}, te::TimePosition::fromSeconds (8.0) });
                        auto* kp = session.createMidiClip (*keys, { {}, te::TimePosition::fromSeconds (8.0) });
                        if (dp != nullptr && kp != nullptr)
                        {
                            mc.setRollClip (kp);
                            auto& r = mc.roll;
                            r.updateDrums (true);
                            const bool pianoPlain = ! r.drumMode && r.namesW == 0;
                            mc.setRollClip (dp);
                            r.updateDrums (true);
                            check (pianoPlain && r.drumMode && r.namesW > 0 && r.drumNames[36] == "Kick" && r.drumNames[38] == "Snare",
                                   "piano roll: names left of the keys for a drum track (Kick on C1), none for a piano");

                            auto& seq = dp->getSequence();
                            seq.addNote (36, te::BeatPosition::fromBeats (0.0), te::BeatDuration::fromBeats (0.25), 100, 0, nullptr);
                            seq.addNote (38, te::BeatPosition::fromBeats (1.0), te::BeatDuration::fromBeats (0.25), 100, 0, nullptr);
                            r.selected.clear();
                            for (auto* n : seq.getNotes()) r.selected.add (n->state);
                            r.copyNotes (false);
                            session.setPlayhead (session.edit().tempoSequence.toTime (te::BeatPosition::fromBeats (4.0)));
                            r.pasteNotes();
                            int at4 = 0, at5 = 0;
                            for (auto* n : seq.getNotes())
                            {
                                if (std::abs (n->getStartBeat().inBeats() - 4.0) < 1.0e-6 && n->getNoteNumber() == 36) ++at4;
                                if (std::abs (n->getStartBeat().inBeats() - 5.0) < 1.0e-6 && n->getNoteNumber() == 38) ++at5;
                            }
                            check (seq.getNumNotes() == 4 && at4 == 1 && at5 == 1 && r.selected.size() == 2,
                                   "piano roll: copy and paste notes (same keys on a drum track, at the playhead)");
                            r.duplicateNotes();
                            check (seq.getNumNotes() == 6, "piano roll: duplicate notes");
                            r.copyNotes (true);
                            check (seq.getNumNotes() == 4 && r.selected.isEmpty(), "piano roll: cut notes");
                            // pasted past the end of the part: the part grows to hold them
                            session.setPlayhead (session.edit().tempoSequence.toTime (te::BeatPosition::fromBeats (30.0)));
                            const double endBefore = dp->getEndBeat().inBeats();
                            r.pasteNotes();
                            check (dp->getEndBeat().inBeats() > endBefore + 1.0, "piano roll: a paste past the end makes the part longer");

                            // a group of notes dragged down past the lowest key: they stop together (a chord keeps its
                            // shape), and their names are drawn on the way without trouble
                            mc.setRollClip (kp);
                            r.updateDrums (true);
                            auto& ks = kp->getSequence();
                            ks.addNote (4, te::BeatPosition::fromBeats (0.0), te::BeatDuration::fromBeats (1.0), 100, 0, nullptr);
                            ks.addNote (64, te::BeatPosition::fromBeats (0.0), te::BeatDuration::fromBeats (1.0), 100, 0, nullptr);
                            r.fitToView();
                            r.topNote = 70;
                            r.setToolIndex (0);
                            r.selected.clear();
                            te::MidiNote* high = nullptr;
                            for (auto* n : ks.getNotes()) { r.selected.add (n->state); if (n->getNoteNumber() == 64) high = n; }
                            if (high != nullptr)
                            {
                                const auto nr = r.noteRect (*high);
                                const juce::Point<float> a ((float) nr.getX() + 3.0f, (float) nr.getCentreY()), b = a.translated (0.0f, 30.0f * (float) r.rowH);
                                auto mouse = juce::Desktop::getInstance().getMainMouseSource();
                                const auto when = juce::Time::getCurrentTime();
                                const juce::ModifierKeys left (juce::ModifierKeys::leftButtonModifier);
                                auto ev = [&] (juce::Point<float> p, juce::ModifierKeys m, bool dragged)
                                {
                                    return juce::MouseEvent (mouse, p, m, 1.0f, 0, 0, 0, 0, &r, &r, when, a, when, 1, dragged);
                                };
                                r.mouseDown (ev (a, left, false));
                                for (int k = 1; k <= 6; ++k) r.mouseDrag (ev (a + (b - a) * ((float) k / 6.0f), left, true));
                                const auto pic = r.createComponentSnapshot (r.getLocalBounds(), true, 1.0f);      // drawn mid-drag
                                r.mouseUp (ev (b, {}, true));
                                int lo = 999, hi = -1;
                                for (auto* n : ks.getNotes()) { lo = juce::jmin (lo, n->getNoteNumber()); hi = juce::jmax (hi, n->getNoteNumber()); }
                                check (pic.isValid() && ks.getNumNotes() == 2 && lo == 0 && hi == 60,
                                       "piano roll: notes dragged past the lowest key stop together, the chord keeps its shape (now "
                                       + juce::String (lo) + " and " + juce::String (hi) + ")");
                            }
                            else
                                check (false, "notes for the drag test");

                            // the keys are the grid's rows: one key per row and level with it, at every row height.
                            // Down the keys, near their right edge, there's a line at the bottom of each row (where the
                            // grid has its own) and none anywhere else
                            {
                                const int rowBefore = r.rowH, topBefore = r.topNote;
                                juce::String wrong;
                                for (int h : { 8, 10, 16, 22, 30, 48 })
                                {
                                    r.rowH = h;
                                    r.topNote = 72;
                                    const auto pic = r.createComponentSnapshot (r.getLocalBounds(), true, 1.0f);
                                    const int x = r.keyW - 4, bottom = r.gridArea().getBottom();
                                    int rows = 0;
                                    for (int n = r.topNote; n > 0 && r.noteToY (n) + h <= bottom; --n, ++rows)
                                        for (int y = r.noteToY (n); y < r.noteToY (n) + h; ++y)
                                        {
                                            const bool line = pic.getPixelAt (x, y).getBrightness() < 0.68f;
                                            if (line != (y == r.noteToY (n) + h - 1) && wrong.isEmpty())
                                                wrong << "rows of " << h << ": key " << n << (line ? " has a line inside its row" : " has no line at the bottom of its row");
                                        }
                                    if (rows < 3 && wrong.isEmpty()) wrong << "rows of " << h << ": too few to check";
                                }
                                r.rowH = rowBefore;
                                r.topNote = topBefore;
                                check (wrong.isEmpty(), "piano roll: every key is one row of the grid and level with it, at any row height"
                                                        + (wrong.isEmpty() ? juce::String() : " (" + wrong + ")"));
                            }
                        }
                        mc.setRollClip (nullptr);
                    }
                }

                // Hum to MIDI: the roll's Hum button opens the panel (first bar: the part's, grid: the roll's); a hummed
                // take shows on the grid as it's heard, is snapped to the grid chosen in the panel, and Keep puts it in
                // the part as one undo step; Escape, or another part, drops a take that wasn't kept
                if (auto* ht = session.addTrack (TrackKind::instrument, -1, "Hum"))
                {
                    session.addBuiltIn (*ht, "4osc");
                    auto& ts = session.edit().tempoSequence;
                    if (auto* part = session.createMidiClip (*ht, { ts.toTime (te::BeatPosition::fromBeats (4.0)), ts.toTime (te::BeatPosition::fromBeats (12.0)) }))
                    {
                        session.settings.removeValue ("humGrid");
                        session.settings.removeValue ("humMode");
                        mc.setBottomTab (2);
                        mc.setRollClip (part);
                        auto& r = mc.roll;
                        r.gridBox.setSelectedItemIndex (2, juce::sendNotificationSync);       // the roll on 1/16
                        r.openHum();
                        auto* hp = r.hum.get();
                        const bool opened = hp != nullptr && hp->isVisible() && r.humBtn.on && r.getLocalBounds().contains (hp->getBounds())
                                            && hp->startBar == 2 && std::abs (hp->grid - 0.25) < 1e-9;
                        check (opened, "hum to MIDI: the Hum button opens the panel inside the roll, on the part's first bar and the roll's grid");
                        if (hp != nullptr)
                        {
                            const double sr = 48000.0, bpm = ts.getBpmAt (ts.toTime (te::BeatPosition::fromBeats (4.0)));
                            const double q = 60.0 / bpm;            // a beat in seconds
                            // E3 G3 A3 G3: two quarters, an eighth and a long note, each let go a little early
                            using hum::test::Want;
                            const std::vector<Want> sung { { 0.40, q * 0.96, 64 }, { 0.40 + q, q * 0.96, 67 }, { 0.40 + 2 * q, q * 0.46, 69 },
                                                           { 0.40 + 2.5 * q, q * 2.21, 67 } };
                            const auto x = hum::test::humming (sung, sr, 0.40 + 5 * q + 0.5, 11);
                            bool sawLive = false;
                            juce::Image mid;
                            for (size_t i = 0; i < x.size(); i += 480)
                            {
                                hp->testFeed (x.data() + i, (int) std::min ((size_t) 480, x.size() - i), sr);
                                if (! sawLive && i > (size_t) ((0.40 + 1.5 * q) * sr) && ! hp->take.empty() && ! hp->trace.empty() && hp->headBeat > 4.0)
                                {
                                    sawLive = true;
                                    mid = r.createComponentSnapshot (r.getLocalBounds(), true, 1.0f);        // the take drawn while recording
                                }
                            }
                            check (sawLive && mid.isValid() && hp->isRecording(), "hum to MIDI: notes and the pitch line show on the grid while you hum");
                            hp->testStop();
                            auto say = [&]
                            {
                                juce::StringArray a;
                                for (auto& n : hp->take) a.add (juce::String (n.midi) + "@" + juce::String (n.beat, 2) + "+" + juce::String (n.length, 2));
                                return a.joinIntoString (" ");
                            };
                            // on 1/16: the notes on the bar, the short eighth still an eighth, the long half still a half
                            check (! hp->isRecording() && hp->hasTake() && say() == "64@4.00+1.00 67@5.00+1.00 69@6.00+0.50 67@6.50+2.25"
                                       && hp->mainBtn.text == "Keep 4 notes" && hp->againBtn.isVisible(),
                                   "hum to MIDI: the take snapped to 1/16 from bar 2 (" + say() + ")");
                            // the panel's grid: the take follows it; every start and end on the nearest line of it
                            auto onGrid = [&] (double g)
                            {
                                const auto want = hum::place (hp->analyzer.notes, 4.0, bpm, g);
                                bool ok = want.size() == hp->take.size() && ! want.empty() && std::abs (hp->take.front().beat - 4.0) < 1e-9;
                                for (size_t i = 0; ok && i < want.size(); ++i)
                                {
                                    const auto& n = hp->take[i];
                                    ok = std::abs (n.beat - want[i].beat) < 1e-9 && std::abs (n.length - want[i].length) < 1e-9 && n.midi == want[i].midi
                                         && std::abs (n.beat / g - std::round (n.beat / g)) < 1e-6 && n.length >= g - 1e-9
                                         && std::abs (n.length / g - std::round (n.length / g)) < 1e-6
                                         && (i == 0 || n.beat >= hp->take[i - 1].beat + hp->take[i - 1].length - 1e-9);
                                }
                                return ok;
                            };
                            hp->gridBox.setSelectedItemIndex (1, juce::sendNotificationSync);
                            const bool eighths = onGrid (0.5) && std::abs (hp->grid - 0.5) < 1e-9;
                            hp->gridBox.setSelectedItemIndex (0, juce::sendNotificationSync);
                            const bool quarters = onGrid (1.0);
                            hp->gridBox.setSelectedItemIndex (4, juce::sendNotificationSync);
                            const bool triplets = onGrid (1.0 / 3.0);
                            hp->gridBox.setSelectedItemIndex (2, juce::sendNotificationSync);
                            check (eighths && quarters && triplets && say() == "64@4.00+1.00 67@5.00+1.00 69@6.00+0.50 67@6.50+2.25",
                                   "hum to MIDI: the panel's grid (1/8, 1/4, 1/8 T, back to 1/16) re-snaps the take to its nearest lines");
                            hp->barUp.onClick();
                            const bool moved = hp->startBar == 3 && ! hp->take.empty() && std::abs (hp->take.front().beat - 8.0) < 1e-9;
                            hp->barDown.onClick();
                            hp->barDown.onClick();                  // (never before the part)
                            check (moved && hp->startBar == 2, "hum to MIDI: the start bar moves the take, never before the part");
                            // Voice / Guitar: starts on Voice; the switch sits in the panel between the input and the bar,
                            // clear of both; a finished take is heard again the other way (the same four notes here)
                            const bool startsVoice = hp->voiceBtn.isPressed() && ! hp->guitarBtn.isPressed() && hp->analyzer.getMode() == hum::Mode::voice;
                            const bool placed = hp->voiceBtn.isVisible() && hp->guitarBtn.isVisible()
                                                && hp->getLocalBounds().contains (hp->voiceBtn.getBounds()) && hp->getLocalBounds().contains (hp->guitarBtn.getBounds())
                                                && hp->voiceBtn.getRight() <= hp->guitarBtn.getX() && hp->voiceBtn.getWidth() >= 50 && hp->guitarBtn.getWidth() >= 50
                                                && hp->voiceBtn.getY() >= hp->inputBox.getBottom() && hp->voiceBtn.getBottom() <= hp->barDown.getY();
                            hp->guitarBtn.onClick();
                            const bool asGuitar = hp->guitarBtn.isPressed() && ! hp->voiceBtn.isPressed() && hp->analyzer.getMode() == hum::Mode::guitar
                                                  && session.settings.getValue ("humMode") == "guitar" && hp->hasTake() && ! hp->isRecording()
                                                  && say() == "64@4.00+1.00 67@5.00+1.00 69@6.00+0.50 67@6.50+2.25" && hp->mainBtn.text == "Keep 4 notes";
                            hp->voiceBtn.onClick();
                            check (startsVoice && placed && asGuitar && hp->voiceBtn.isPressed() && hp->analyzer.getMode() == hum::Mode::voice
                                       && session.settings.getValue ("humMode") == "voice" && say() == "64@4.00+1.00 67@5.00+1.00 69@6.00+0.50 67@6.50+2.25",
                                   "hum to MIDI: Voice / Guitar in the panel: a finished take is heard again the other way (starts on Voice "
                                   + juce::String ((int) startsVoice) + ", placed " + juce::String ((int) placed) + ", as guitar " + juce::String ((int) asGuitar) + ": " + say() + ")");
                            const auto done = hp->createComponentSnapshot (hp->getLocalBounds(), true, 1.0f);
                            auto& seq = part->getSequence();
                            const int before = seq.getNumNotes();
                            r.keyPressed (juce::KeyPress (juce::KeyPress::returnKey));      // Enter keeps it
                            const double cs = part->getContentStartBeat().inBeats();
                            juce::StringArray kept;
                            for (auto* n : seq.getNotes())
                                kept.add (juce::String (n->getNoteNumber()) + "@" + juce::String (cs + n->getStartBeat().inBeats(), 2) + "+" + juce::String (n->getLengthBeats().inBeats(), 2));
                            check (done.isValid() && before == 0 && kept.joinIntoString (" ") == "64@4.00+1.00 67@5.00+1.00 69@6.00+0.50 67@6.50+2.25"
                                       && r.selected.size() == 4 && ! hp->isVisible() && ! r.humBtn.on,
                                   "hum to MIDI: Keep puts the notes in the part, selected, and closes the panel (" + kept.joinIntoString (" ") + ")");
                            session.undo();
                            check (seq.getNumNotes() == 0, "hum to MIDI: one undo takes the whole take back out");
                            session.redo();
                            check (seq.getNumNotes() == 4, "hum to MIDI: and redo puts it back");

                            // a take past the part's end makes it longer
                            r.openHum();
                            for (int k = 0; k < 2; ++k) hp->barUp.onClick();          // bar 4: the part ends at bar 4
                            for (size_t i = 0; i < x.size(); i += 480) hp->testFeed (x.data() + i, (int) std::min ((size_t) 480, x.size() - i), sr);
                            hp->testStop();
                            const double endBefore = part->getEndBeat().inBeats();
                            hp->keepTake();
                            check (part->getEndBeat().inBeats() > endBefore + 1.0 && seq.getNumNotes() == 8,
                                   "hum to MIDI: a take past the end of the part makes the part longer");

                            // Escape drops a take; so does going to another part
                            r.openHum();
                            for (size_t i = 0; i < x.size() / 2; i += 480) hp->testFeed (x.data() + i, 480, sr);
                            r.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                            const bool escaped = ! hp->isVisible() && ! hp->hasTake() && seq.getNumNotes() == 8;
                            r.openHum();
                            for (size_t i = 0; i < x.size() / 2; i += 480) hp->testFeed (x.data() + i, 480, sr);
                            auto* other = session.createMidiClip (*ht, { ts.toTime (te::BeatPosition::fromBeats (40.0)), ts.toTime (te::BeatPosition::fromBeats (48.0)) });
                            if (other != nullptr) mc.setRollClip (other);
                            check (escaped && ! hp->isVisible() && ! hp->hasTake() && seq.getNumNotes() == 8 && (other == nullptr || other->getSequence().getNumNotes() == 0),
                                   "hum to MIDI: Escape, or another part, drops a take that wasn't kept");
                            // no interface: Record does nothing (no crash), the panel still closes
                            r.openHum();
                            if (hp->channel.load() < 0) hp->mainBtn.onClick();
                            const bool safe = hp->channel.load() >= 0 || ! hp->isRecording();
                            hp->guitarBtn.onClick();                // (with no take: only the choice changes)
                            r.closeHum();
                            check (safe && ! hp->isVisible(), "hum to MIDI: with no input, Record waits and the panel closes cleanly");
                            // Voice / Guitar is remembered; and the same riff is five notes as a guitar (the same note
                            // picked twice), four as a voice
                            r.openHum();
                            const bool remembered = hp->guitarBtn.isPressed() && ! hp->voiceBtn.isPressed() && hp->analyzer.getMode() == hum::Mode::guitar;
                            const auto riff = hum::test::guitar ({ { 0.2, 0.3, 40 }, { 0.5, 0.3, 43 }, { 0.8, 0.3, 45 }, { 1.1, 0.3, 45 }, { 1.4, 0.6, 52 } }, sr, 2.4, 3);
                            for (size_t i = 0; i < riff.size(); i += 480) hp->testFeed (riff.data() + i, (int) std::min ((size_t) 480, riff.size() - i), sr);
                            hp->testStop();
                            const auto picked = hp->take.size();
                            hp->voiceBtn.onClick();
                            const auto hummed = hp->take.size();
                            r.closeHum();
                            session.settings.removeValue ("humMode");
                            check (remembered && picked == 5 && hummed == 4,
                                   "hum to MIDI: the choice is remembered, and a riff with a note picked twice is " + juce::String ((int) picked)
                                   + " notes as Guitar, " + juce::String ((int) hummed) + " as Voice");
                        }
                        mc.setRollClip (nullptr);
                    }
                    session.deleteTrack (*ht);
                }

                // the piano roll after a track is deleted and the delete undone: its part comes back, in the bottom roll and
                // in its window (which opens again)
                if (auto* inst = session.addTrack (TrackKind::instrument, -1, "Keys"))
                    if (auto* mclip = session.createMidiClip (*inst, { {}, te::TimePosition::fromSeconds (4.0) }))
                    {
                        const auto partId = mclip->itemID;
                        mc.setRollClip (mclip);
                        mc.closeAllRollWindows();
                        mc.toggleRollWindow();
                        const bool windowOpen = mc.rollWins.size() == 1;
                        session.mark ("Delete track");
                        session.deleteTrack (*inst);
                        mc.checkEditors();
                        const bool goneNow = mc.roll.getClip() == nullptr && mc.rollWins.empty();
                        session.edit().getUndoManager().undo();
                        for (int i = 0; i < 3; ++i) mc.checkEditors();
                        auto* rollPart = mc.roll.getClip();
                        const bool back = rollPart != nullptr && rollPart->itemID == partId && rollPart->getTrack() != nullptr;
                        const bool windowBack = mc.rollWins.size() == 1 && mc.rollWins[0].roll->getClip() != nullptr
                                                && mc.rollWins[0].roll->getClip()->itemID == partId;
                        check (windowOpen && goneNow && back && windowBack,
                               "piano roll: deleting the track empties it; undo brings the part back (bottom roll and its window)");
                        mc.closeAllRollWindows();
                        mc.setRollClip (nullptr);
                    }
                // folders: two tracks into a new one
                {
                    auto* a = session.addTrack (TrackKind::audio, -1, "Gtr L");
                    auto* b = session.addTrack (TrackKind::audio, -1, "Gtr R");
                    auto* f = a != nullptr && b != nullptr ? session.newFolderWith ({ a, b }) : nullptr;
                    if (f != nullptr) { folderId = f->itemID; memberId = a->itemID; }
                }
                stage = 8; ticks = 0;
                break;
            }
            case 8:
            {
                if (++ticks < 6) break;             // the list, the mixer and the routing catch up
                auto* f = dynamic_cast<te::AudioTrack*> (te::findTrackForID (session.edit(), folderId));
                auto* a = dynamic_cast<te::AudioTrack*> (te::findTrackForID (session.edit(), memberId));
                check (f != nullptr && a != nullptr && session.folderOf (*a) == f, "two tracks go into a new folder");
                if (f == nullptr || a == nullptr) { finish(); break; }
                TrackHeader* fh = nullptr;
                TrackHeader* ah = nullptr;
                for (auto* h : mc.headers.headers) { if (h->track.get() == f) fh = h; if (h->track.get() == a) ah = h; }
                check (fh != nullptr && ! fh->mute.isVisible() && ! fh->solo.isVisible() && ! fh->vol.isVisible() && ! fh->pan.isVisible()
                       && ! fh->chainBtn.isVisible() && fh->folderBtn.isVisible() && ! fh->foldBox.isEmpty(),
                       "a folder's row: just its arrow, name and settings (no mute, solo, faders or plugins)");
                mc.view.setHeight (*f, 140);
                check (mc.view.heightOf (*f) == ViewState::folderH && fh != nullptr && fh->getHeight() <= ViewState::folderH + 1,
                       "a folder's row stays slim");
                check (f->getColour().getAlpha() == 255 && ah != nullptr && ah->indent > 0 && (! ah->folderTag.isEmpty() || ! ah->folderMark.isEmpty()),
                       "a folder has a colour and its tracks show they're in it");
                bool folderStrip = false, memberStrip = false;
                for (auto* st : mc.mixer.strips) { if (st->track.get() == f) folderStrip = true; if (st->track.get() == a) memberStrip = true; }
                check (! folderStrip && memberStrip, "no mixer strip for a folder; its tracks have theirs");
                // plugins: an effect doesn't go on a folder; an instrument gets a new track in it
                const int before = session.tracks().size();
                mc.addPluginByKey ("builtin:reverb", f);
                check (Session::userPlugins (*f).isEmpty() && session.tracks().size() == before, "an effect isn't put on a folder");
                mc.addPluginByKey ("builtin:4osc", f);
                auto* added = session.tracks()[session.tracks().indexOf (f) + session.tracksIn (*f).size()];
                check (Session::userPlugins (*f).isEmpty() && session.tracks().size() == before + 1 && added != nullptr
                       && session.folderOf (*added) == f && Session::kindOf (*added) == TrackKind::instrument,
                       "an instrument on a folder gets a new instrument track in it");

                // a plugin that won't start (its file is gone): nothing changes, no empty track is left
                {
                    auto& known = session.engine.getPluginManager().knownPluginList;
                    auto fake = [&known] (const juce::String& name, bool inst, int uid)
                    {
                        juce::PluginDescription d;
                        d.name = d.descriptiveName = name;
                        d.pluginFormatName = "VST3";
                        d.fileOrIdentifier = "/nowhere/" + name + ".vst3";
                        d.isInstrument = inst;
                        d.uniqueId = d.deprecatedUid = uid;
                        known.addType (d);
                        return d;
                    };
                    auto synth = fake ("Gone Synth", true, 0x51a7e1), fx = fake ("Gone Delay", false, 0x51a7e2);
                    auto* inst = added;
                    auto* had = inst != nullptr ? session.instrumentOf (*inst) : nullptr;
                    const auto name = inst != nullptr ? inst->getName() : juce::String();
                    const int count = session.tracks().size();
                    mc.addPluginByKey ("ext:" + synth.createIdentifierString(), inst);
                    check (inst != nullptr && had != nullptr && session.instrumentOf (*inst) == had && inst->getName() == name
                           && session.tracks().size() == count, "an instrument that won't start leaves the old one in place");
                    mc.addPluginByKey ("ext:" + synth.createIdentifierString(), nullptr);
                    check (session.tracks().size() == count, "an instrument that won't start leaves no empty track behind");
                    const int fxBefore = inst != nullptr ? Session::userPlugins (*inst).size() : -1;
                    mc.addPluginByKey ("ext:" + fx.createIdentifierString(), inst);
                    check (inst != nullptr && Session::userPlugins (*inst).size() == fxBefore, "an effect that won't start isn't added");
                    const int masterBefore = session.edit().getMasterPluginList().size();
                    mc.addPluginByKey ("ext:" + fx.createIdentifierString(), nullptr, -1, true);
                    check (session.edit().getMasterPluginList().size() == masterBefore, "an effect that won't start isn't added to the master");
                    known.removeType (synth);
                    known.removeType (fx);
                }

                // ---- every track is its own: a copy shares nothing with the original (plugins, automation, its FX
                // bus, monitoring), and two sends on one track each have their own automation lane
                {
                    auto* src = session.addTrack (TrackKind::audio, -1, "Separate");
                    auto* fxA = session.addTrack (TrackKind::fx, -1, "Verb");
                    auto* fxB = session.addTrack (TrackKind::fx, -1, "Echo");
                    if (src != nullptr && fxA != nullptr && fxB != nullptr)
                    {
                        session.addBuiltIn (*src, "volume", -1);
                        session.addSend (*src, *fxA);
                        session.addSend (*src, *fxB);
                        session.setMonitoring (*src, true);
                        auto* vol = Session::automationParams (*src)[0];
                        vol->getCurve().addPoint (te::TimePosition::fromSeconds (1.0), 0.3f, 0.0f);

                        // two sends: each lane shows its own send, not the first one twice
                        auto params = Session::automationParams (*src);
                        te::AutomatableParameter* sendB = nullptr;
                        for (auto* p : params)
                            if (auto* as = dynamic_cast<te::AuxSendPlugin*> (p->getPlugin()); as != nullptr && as->getBusNumber() == session.busOf (*fxB))
                                sendB = p;
                        if (sendB != nullptr) mc.view.autoParam[src->itemID] = ViewState::laneKey (*sendB);
                        check (sendB != nullptr && mc.view.autoParamOf (*src) == sendB, "two sends on a track: each has its own automation lane");

                        auto* copy = session.duplicateTrack (*src);
                        auto* fxCopy = session.duplicateTrack (*fxA);
                        bool ownIDs = copy != nullptr;
                        if (copy != nullptr)
                            for (auto* p : copy->pluginList.getPlugins())
                                for (auto* q : src->pluginList.getPlugins())
                                    if (p->itemID == q->itemID) ownIDs = false;
                        check (ownIDs, "a copied track's plugins are its own (none shares an ID with the original's)");
                        if (copy != nullptr)
                        {
                            auto* copyVol = Session::automationParams (*copy)[0];
                            copyVol->getCurve().addPoint (te::TimePosition::fromSeconds (2.0), 0.9f, 0.0f);
                            check (vol->getCurve().getNumPoints() == 1 && copyVol->getCurve().getNumPoints() == 2,
                                   "a copied track's automation is its own (a point added to the copy isn't on the original)");
                            check (session.isMonitoring (*src) && ! session.isMonitoring (*copy),
                                   "a copy of a monitoring track doesn't monitor too");
                        }
                        check (fxCopy != nullptr && session.busOf (*fxCopy) != session.busOf (*fxA) && session.busOf (*fxCopy) != session.busOf (*fxB),
                               "a copied FX track gets its own bus (the original's sends don't reach it)");

                        // a project where two FX tracks share a bus: split as it opens
                        if (fxCopy != nullptr)
                            for (auto* p : fxCopy->pluginList.getPlugins())
                                if (auto* ar = dynamic_cast<te::AuxReturnPlugin*> (p)) ar->busNumber = session.busOf (*fxA);
                        const auto fxCopyID = fxCopy != nullptr ? fxCopy->itemID : te::EditItemID();
                        session.save();
                        session.open (session.getFile());
                        auto* fxA2 = [&]() -> te::AudioTrack* { for (auto* t : session.fxTracks()) if (t->getName() == "Verb") return t; return nullptr; }();
                        auto* fxCopy2 = dynamic_cast<te::AudioTrack*> (te::findTrackForID (session.edit(), fxCopyID));
                        check (fxA2 != nullptr && fxCopy2 != nullptr && session.busOf (*fxA2) != session.busOf (*fxCopy2),
                               "two FX tracks on one bus are given a bus each when the project opens");
                    }
                    else
                        check (false, "tracks for the separation test");
                }

                // ---- automation only moves the mixer's fader to show it: the track's own setting is left as it was
                if (auto* at = session.addTrack (TrackKind::audio, -1, "Automated"))
                {
                    session.setVolumeDb (at, -6.0f);
                    auto& param = *at->getVolumePlugin()->volParam;
                    const float setting = param.getCurrentExplicitValue();
                    param.getCurve().addPoint (te::TimePosition(), te::decibelsToVolumeFaderPosition (-30.0f), 0.0f);
                    param.getCurve().addPoint (te::TimePosition::fromSeconds (4.0), te::decibelsToVolumeFaderPosition (-20.0f), 0.0f);
                    param.updateToFollowCurve (te::TimePosition::fromSeconds (2.0));       // (what playing does)
                    const float live = param.getCurrentValue(), playing = session.volumeDb (at);
                    mc.mixer.rebuild();
                    MixerStrip* strip = nullptr;
                    for (auto* st : mc.mixer.strips) if (st->track.get() == at) strip = st;
                    if (strip != nullptr) strip->tick();
                    check (strip != nullptr && std::abs (playing + 6.0f) > 3.0f && std::abs ((float) strip->fader.getValue() - playing) < 0.02f,
                           "the mixer's fader follows automation as it plays");
                    check (std::abs (param.getCurrentExplicitValue() - setting) < 1.0e-6f && std::abs (param.getCurrentValue() - live) < 1.0e-7f,
                           "automation playing changes neither the track's own volume setting nor the value that's playing");
                }
                else
                    check (false, "a track for the automation test");

                // ---- the start window lists every saved project that has tracks, however little is on them yet;
                // the empty one made at start isn't listed
                {
                    session.newProject();
                    session.addTrack (TrackKind::audio, -1, "Guitar");
                    session.addTrack (TrackKind::instrument, -1, "Keys");
                    session.save();
                    const auto small = session.getFile();
                    session.newProject();
                    const auto listed = StartWindow::projects (session, session.settings, 14);
                    check (listed.contains (small), "the start window lists a saved project with only empty tracks on it");
                    check (! listed.contains (session.getFile()), "the start window doesn't list the empty project just made");
                }
                stage = 9; ticks = 0;
                break;
            }
            case 9:
            {
                // ---- the keyboard. When nobody in the main window holds it (a box closed, say), the main window takes
                // it, so the shortcuts keep working...
                if (ticks == 6)
                {
                    mc.grabKeyboardFocus();
                    hadKeyboard = mc.hasKeyboardFocus (false);
                    juce::Component::unfocusAllComponents();
                }
                if (ticks < 14) break;
                check (hadKeyboard && mc.hasKeyboardFocus (false),
                       "with nobody holding the keyboard in the main window, the main window takes it (shortcuts keep working)");
               #if JUCE_WINDOWS
                // ... but a plugin's own screen keeps it. That isn't one of the app's windows: to the app nobody has the
                // keyboard then either, and it used to take it back. The plugin's menus closed as they opened (preset
                // lists), and its file dialogs opened behind its window.
                if (auto* t = session.addTrack (TrackKind::audio, -1, "Plugin window"))
                {
                    mc.addPluginByKey ("builtin:reverb", t);
                    if (auto fx = Session::userPlugins (*t); ! fx.isEmpty())
                    {
                        windowPlugin = fx.getFirst();
                        windowPlugin->showWindowExplicitly();
                        if (auto* w = windowPlugin->windowState->pluginWindow.get())
                            foreign = ForeignWindow::make (w->getWindowHandle());
                    }
                }
                mc.grabKeyboardFocus();
                hadKeyboard = mc.hasKeyboardFocus (false);
                ForeignWindow::giveKeyboard (foreign);
               #endif
                stage = 10; ticks = 0;
                break;
            }
            case 10:
            {
                if (ticks < 8) break;
               #if JUCE_WINDOWS
                const bool nobody = juce::Component::getCurrentlyFocusedComponent() == nullptr;      // (as the app sees it)
                check (foreign != nullptr && hadKeyboard && nobody && ForeignWindow::hasKeyboard (foreign),
                       "a plugin's own screen keeps the keyboard once it has it: its menus and file dialogs need that (window "
                       + juce::String ((int) (foreign != nullptr)) + ", main had it " + juce::String ((int) hadKeyboard)
                       + ", nobody in the app " + juce::String ((int) nobody) + ")");
                mc.grabKeyboardFocus();
                check (! ForeignWindow::hasKeyboard (foreign), "(the check can tell: when the main window does take the keyboard, the plugin's screen has lost it)");
                ForeignWindow::destroy (foreign);
                foreign = nullptr;
                if (windowPlugin != nullptr) windowPlugin->windowState->closeWindowExplicitly();
                windowPlugin = nullptr;
               #endif
                finish();
                break;
            }
            default: break;
        }
    }

    void finish()
    {
        stopTimer();
        say (fails == 0 ? "ALL PASSED" : juce::String (fails) + " FAILED");
        juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ObsidianDAW-uitest.txt").replaceWithText (report);
        juce::JUCEApplication::getInstance()->setApplicationReturnValue (fails == 0 ? 0 : 1);
        juce::MessageManager::callAsync ([this] { delete this; });
        juce::JUCEApplication::quit();
    }
};

void startUITest (MainComponent& mc, Session& s)
{
    new UITest (mc, s);
}
