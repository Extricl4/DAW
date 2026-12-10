// "--uitest": scripted checks of things done with the mouse in the timeline, run in the real window.
// Prints PASS/FAIL lines (also written to ObsidianDAW-uitest.txt in the temp folder) and quits with 0 when all pass.
#include "MainComponent.h"
#include "Core/HitFinder.h"
#include "PluginWindows.h"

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
    juce::String report;
    double hitTimes[3] {};                 // where the finder put the three plucks (seconds into the file)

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
        if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0) return;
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
