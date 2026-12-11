// Reverb, Delay
#include "Plugins.h"
#include "../dsp/Reverb.h"
#include "../dsp/Delay.h"

namespace Stock
{
using namespace UI;

namespace
{
// notices when something is played (for the stages' animations)
struct Onsets
{
    float env = 0;
    std::vector<double> hits;
    double now = 0;
    void feed (float peak, double dt)
    {
        now += dt;
        const float db = obs::dsp::gainToDb (peak);
        if (db > -45.0f && peak > env * 1.6f + 1.0e-4f && (hits.empty() || now - hits.back() > 0.12)) hits.push_back (now);
        env = juce::jmax (peak, env * 0.85f);
        while (hits.size() > 4) hits.erase (hits.begin());
    }
};


//==============================================================================
class Reverb final : public Processor
{
public:
    static Params params()
    {
        Params p;
        p.choice ("mode", "Space", { "Room", "Hall", "Plate" }, 1);
        p.real ("size", "Size", 0, 1, 0.55f, Fmt::pct);
        p.real ("decay", "Decay", 0.2f, 20, 2.4f, Fmt::sec, 1);
        p.real ("pre", "Pre-delay", 0, 250, 12, Fmt::ms, 2);
        p.real ("damp", "Damping", 1000, 20000, 7500, Fmt::hz, 1);
        p.real ("mix", "Mix", 0, 1, 0.3f, Fmt::pct);
        p.real ("depth", "Depth", 0, 1, 0.25f, Fmt::pct);
        p.real ("rate", "Rate", 0.05f, 5, 0.6f, Fmt::rate, 1);
        p.real ("diff", "Diffusion", 0, 1, 0.8f, Fmt::pct);
        p.real ("early", "Early", 0, 1, 0.5f, Fmt::pct);
        p.real ("width", "Width", 0, 1, 1, Fmt::pct);
        p.real ("lowcut", "Low cut", 20, 1000, 120, Fmt::lowCut, 1);
        p.real ("highcut", "High cut", 1000, 20000, 16000, Fmt::highCut, 1);
        p.toggle ("freeze", "Freeze", false);
        return p;
    }
    Reverb() : Processor (reverbInfo, params()) {}
    obs::dsp::Reverb eng;
    obs::dsp::Reverb::Params cur() const
    {
        obs::dsp::Reverb::Params p;
        p.mode = getChoice ("mode"); p.size = get ("size"); p.decay = get ("decay"); p.preMs = get ("pre"); p.damp = get ("damp");
        p.mix = get ("mix"); p.depth = get ("depth"); p.rate = get ("rate"); p.diffusion = get ("diff"); p.early = get ("early");
        p.width = get ("width"); p.lowCut = get ("lowcut"); p.highCut = get ("highcut"); p.freeze = getBool ("freeze");
        return p;
    }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void resetState() override { eng.reset(); }
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); }
    double tailSeconds() const override { return getBool ("freeze") ? 60.0 : get ("decay") * 1.5 + get ("pre") * 0.001; }
    juce::AudioProcessorEditor* makeEditor() override;
};

// The space from above: its walls grow with Size and change shape with Room / Hall / Plate. Each time you play,
// the sound spreads from the source as a wave, bounces off the walls (the early reflections, also drawn as faint
// paths to the listener) and the room fills with a glow that fades with the decay; less Damping keeps it brighter.
class RoomStage : public Stage
{
public:
    explicit RoomStage (Reverb& r) : rv (r) {}
    Reverb& rv;
    Onsets on;
    void tick (double dt) override { on.feed (rv.inPeak.take(), dt); }

    void paintStage (juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat();
        const int mode = rv.getChoice ("mode");
        const bool plate = mode == 2, freeze = rv.getBool ("freeze");
        const float size = rv.get ("size"), decay = rv.get ("decay"), pre = rv.get ("pre") * 0.001f;
        const float damp = rv.get ("damp"), early = rv.get ("early");
        const float bright = (float) obs::dsp::Reverb::hfRatioFor (damp, mode);
        // the walls
        const float cx = bounds.getCentreX(), cy = bounds.getCentreY() + 14.0f;
        float W = mode == 0 ? 190 + 190 * size : mode == 1 ? 300 + 240 * size : 250 + 220 * size;
        float H = W / (mode == 0 ? 1.45f : mode == 1 ? 2.7f : 3.4f);
        H = juce::jmin (H, bounds.getHeight() - 60.0f);
        const juce::Rectangle<float> room (cx - W * 0.5f, cy - H * 0.5f, W, H);
        const juce::Point<float> src (room.getX() + W * 0.27f, cy - H * 0.08f), ear (room.getRight() - W * 0.25f, cy + H * 0.14f);

        // faint floor grid around the room
        g.setColour (C::grid);
        for (float x = std::fmod (cx, 32.0f); x < bounds.getWidth(); x += 32.0f) g.drawVerticalLine ((int) x, 0, bounds.getHeight());
        for (float y = std::fmod (cy, 32.0f); y < bounds.getHeight(); y += 32.0f) g.drawHorizontalLine ((int) y, 0, bounds.getWidth());

        g.setColour (C::stage); g.fillRoundedRectangle (room.expanded (8.0f), 6.0f);
        g.setColour (plate ? juce::Colour (0xff23262a) : C::field); g.fillRoundedRectangle (room, plate ? 4.0f : 3.0f);

        // the room filling with sound after each note, fading with the decay
        float level = 0;
        if (! on.hits.empty())
        {
            const float t = (float) (on.now - on.hits.back()) - pre;
            if (t > 0) level = freeze ? 1.0f : std::exp (-6.9f * t / juce::jmax (0.2f, decay));
        }
        if (level > 0.002f)
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (room.toNearestInt());
            g.setGradientFill (juce::ColourGradient (C::blue.withAlpha (0.20f * level * (0.4f + 0.6f * bright)), src.x, src.y,
                                                     C::blue.withAlpha (0.05f * level), room.getRight(), room.getBottom(), true));
            g.fillRect (room);
        }

        // early reflections: source -> wall -> listener
        const juce::Point<float> images[4] = { { 2 * room.getX() - src.x, src.y }, { 2 * room.getRight() - src.x, src.y },
                                               { src.x, 2 * room.getY() - src.y }, { src.x, 2 * room.getBottom() - src.y } };
        if (! plate && early > 0.001f)
        {
            juce::Path rays;
            for (auto& im : images)
            {
                const juce::Line<float> l (im, ear);
                juce::Point<float> hit;
                for (auto wall : { juce::Line<float> (room.getTopLeft(), room.getTopRight()), juce::Line<float> (room.getBottomLeft(), room.getBottomRight()),
                                   juce::Line<float> (room.getTopLeft(), room.getBottomLeft()), juce::Line<float> (room.getTopRight(), room.getBottomRight()) })
                    if (l.intersects (wall, hit)) { rays.startNewSubPath (src); rays.lineTo (hit); rays.lineTo (ear); break; }
            }
            const float dash[] = { 2.0f, 4.0f };
            juce::Path d;
            juce::PathStrokeType (1.0f).createDashedStroke (d, rays, dash, 2);
            g.setColour (C::mute.withAlpha (0.25f + 0.5f * early)); g.fillPath (d);
        }

        // the waves: from the source, and from its mirror images (what the walls send back)
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (room.toNearestInt());
            const float speed = std::hypot (W, H) / 0.55f;        // px per second (slowed down to be seen)
            for (size_t h = 0; h < on.hits.size(); ++h)
            {
                const float t = (float) (on.now - on.hits[h]);
                const float fade = std::exp (-6.9f * t / juce::jmax (0.25f, freeze ? 8.0f : decay));
                if (fade < 0.02f) continue;
                const float rad = speed * t, stroke = 1.2f + 2.5f * (1.0f - bright);
                g.setColour (C::white.withAlpha (0.65f * fade));
                g.drawEllipse (src.x - rad, src.y - rad, rad * 2, rad * 2, 1.6f);
                if (! plate)
                    for (auto& im : images)
                    {
                        g.setColour (C::blue.withAlpha (0.55f * fade * (0.4f + 0.6f * bright) * (0.3f + 0.7f * early)));
                        g.drawEllipse (im.x - rad, im.y - rad, rad * 2, rad * 2, stroke);
                    }
                else
                    for (int k = 1; k <= 3; ++k)       // a plate rings in tight, dense waves
                    {
                        const float rk = rad - k * 9.0f;
                        if (rk <= 0) continue;
                        g.setColour (C::blue.withAlpha (0.45f * fade / k * (0.4f + 0.6f * bright)));
                        g.drawEllipse (src.x - rk, src.y - rk, rk * 2, rk * 2, stroke);
                    }
            }
        }
        g.setColour (plate ? C::soft.withAlpha (0.7f) : C::grey5);
        g.drawRoundedRectangle (room, plate ? 4.0f : 3.0f, plate ? 1.2f : 2.0f);
        if (plate)
        {
            g.setColour (C::grey5);
            for (auto c : { room.getTopLeft(), room.getTopRight(), room.getBottomLeft(), room.getBottomRight() })
                g.fillEllipse (c.x - 3, c.y - 3, 6, 6);
        }
        // the source and the listener
        g.setColour (C::white); g.fillEllipse (src.x - 5, src.y - 5, 10, 10);
        g.setColour (C::soft);
        g.drawEllipse (ear.x - 7, ear.y - 7, 14, 14, 1.6f);

        readout (g, bounds, freeze ? juce::String::fromUTF8 ("\xe2\x88\x9e") : formatValue (Fmt::sec, decay), "DECAY", false);
        const float meters = mode == 0 ? 6 + 10 * size : mode == 1 ? 18 + 30 * size : 1 + 1.5f * size;
        readout (g, bounds, plate ? juce::String (meters, 1) + " m" : juce::String (juce::roundToInt (meters)) + " m", plate ? "PLATE" : (mode == 0 ? "ROOM SIZE" : "HALL SIZE"), true);
    }
};

juce::AudioProcessorEditor* Reverb::makeEditor()
{
    auto* ed = new Editor (*this, std::make_unique<RoomStage> (*this), 662, 394, 224);
    ed->seg ("mode");
    ed->dial ("size", "Size");
    ed->dial ("decay", "Decay").textFn = [this] (float v) { return getBool ("freeze") ? juce::String::fromUTF8 ("\xe2\x88\x9e") : formatValue (Fmt::sec, v); };
    ed->dial ("pre", "Pre-delay");
    ed->dial ("damp", "Damping");
    ed->dial ("mix", "Mix", false, 0, true);
    for (auto* id : { "depth", "rate", "diff", "early", "width", "lowcut", "highcut" }) ed->dial (id, {}, true);
    ed->pill ("freeze", "Freeze", true, true);
    ed->finish();
    return ed;
}

//==============================================================================
const char* noteNames[] = { "1/32", "1/16T", "1/16", "1/16D", "1/8T", "1/8", "1/8D", "1/4T", "1/4", "1/4D", "1/2", "1/2D", "1/1" };
const float noteBeats[] = { 0.125f, 1.0f / 6, 0.25f, 0.375f, 1.0f / 3, 0.5f, 0.75f, 2.0f / 3, 1, 1.5f, 2, 3, 4 };

class Delay final : public Processor
{
public:
    static Params params()
    {
        Params p;
        p.real ("time", "Time", 1, 2000, 375, Fmt::ms, 1);
        p.choice ("note", "Note", juce::StringArray (noteNames, 13), 6);
        p.toggle ("sync", "Sync", false);
        p.toggle ("pingpong", "Ping-pong", true);
        p.real ("fb", "Feedback", 0, 0.95f, 0.38f, Fmt::pct);
        p.real ("tone", "Tone", 1000, 20000, 6500, Fmt::highCut, 1);
        p.real ("mix", "Mix", 0, 1, 0.25f, Fmt::pct);
        p.real ("lowcut", "Low cut", 20, 1000, 150, Fmt::lowCut, 1);
        p.real ("width", "Width", 0, 1, 1, Fmt::pct);
        p.real ("wobble", "Wobble", 0, 1, 0, Fmt::pct);
        p.real ("duck", "Duck", 0, 1, 0, Fmt::pct);
        return p;
    }
    Delay() : Processor (delayInfo, params()) {}
    obs::dsp::Delay eng;
    float timeMs() const
    {
        if (! getBool ("sync")) return get ("time");
        return noteBeats[juce::jlimit (0, 12, getChoice ("note"))] * (float) (60000.0 / juce::jlimit (20.0, 400.0, bpm.load()));
    }
    obs::dsp::Delay::Params cur() const
    {
        obs::dsp::Delay::Params p;
        p.timeMs = timeMs(); p.feedback = get ("fb"); p.toneHz = get ("tone"); p.lowCutHz = get ("lowcut"); p.mix = get ("mix");
        p.width = get ("width"); p.wobble = get ("wobble"); p.duck = get ("duck"); p.pingPong = getBool ("pingpong");
        return p;
    }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void resetState() override { eng.reset(); }
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); }
    double tailSeconds() const override
    {
        const double fb = juce::jmax (0.01, (double) get ("fb"));
        return juce::jmin (30.0, timeMs() / 1000.0 * (1.0 + std::log (0.001) / std::log (fb)));
    }
    juce::AudioProcessorEditor* makeEditor() override;
};

// The echoes on a timeline: the sound at 0, then each repeat (left channel up, right down, so ping-pong
// zig-zags), quieter with each pass and darker with the Tone; a repeat lights up as it plays.
class EchoStage : public Stage
{
public:
    explicit EchoStage (Delay& d) : dl (d) {}
    Delay& dl;
    Onsets on;
    void tick (double dt) override { on.feed (dl.inPeak.take(), dt); }
    int echoes = 0;

    void paintStage (juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat();
        const float T = juce::jmax (0.001f, dl.timeMs() * 0.001f), fb = dl.get ("fb"), tone = dl.get ("tone"), lowCut = dl.get ("lowcut");
        const float wobble = dl.get ("wobble"), width = dl.get ("width");
        const bool pp = dl.getBool ("pingpong");
        // repeats until they are 48 dB down
        int n = 1;
        while (n < 24 && std::pow (juce::jmax (fb, 1.0e-3f), (float) n) > 0.004f) ++n;
        echoes = fb < 0.01f ? 1 : n;
        const float view = T * ((float) echoes + 0.6f);

        auto r = bounds.reduced (16.0f, 14.0f);
        r.removeFromTop (38.0f);
        r.removeFromRight (18.0f);
        const auto axis = r.removeFromBottom (14.0f);
        const float cy = r.getCentreY(), half = r.getHeight() * 0.5f - 2.0f;
        auto X = [&] (float t) { return r.getX() + 4.0f + t / view * (r.getWidth() - 4.0f); };
        auto H = [&] (float a) { return juce::jlimit (0.0f, 1.0f, (20.0f * std::log10 (juce::jmax (a, 1.0e-5f)) + 48.0f) / 48.0f) * half; };

        g.setColour (C::line);
        g.drawHorizontalLine ((int) cy, r.getX(), r.getRight());
        g.setFont (mono (9.5f));
        for (int k = 0; k <= echoes; ++k)
        {
            const float x = X (k * T);
            if (echoes <= 12 || k % 2 == 0)
            {
                g.setColour (C::grey5);
                const float ms = k * T * 1000.0f;
                g.drawText (k == 0 ? juce::String ("0") : ms < 1000 ? juce::String (juce::roundToInt (ms)) : juce::String (ms / 1000.0f, 2) + " s",
                            juce::Rectangle<float> (x - 30, axis.getY() + 1, 60, 12), k == 0 ? juce::Justification::centredLeft : juce::Justification::centred, false);
            }
        }
        // the sound itself
        g.setColour (C::white);
        g.fillRect (X (0) - 0.5f, cy - half, 2.0f, half * 2.0f);

        // how recently each repeat played (for lighting it up)
        auto glow = [&] (float t)
        {
            float best = 0;
            for (auto h : on.hits)
            {
                const float since = (float) (on.now - h) - t;
                if (since >= 0 && since < 0.35f) best = juce::jmax (best, 1.0f - since / 0.35f);
            }
            return best;
        };
        const float toneDark = std::pow (juce::jlimit (0.05f, 1.0f, tone / 20000.0f), 0.45f);
        const float lowThin = 1.0f - 0.35f * juce::jlimit (0.0f, 1.0f, std::log (juce::jmax (20.0f, lowCut) / 20.0f) / std::log (50.0f));
        const float barW = 4.0f + 7.0f * wobble;
        // how the repeats fade: a faint line over their tops
        {
            juce::Path up, down;
            for (int k = 1; k <= echoes; ++k)
            {
                const float h = H (std::pow (fb, (float) (k - 1)) * lowThin) * (pp ? 1.0f : 0.55f + 0.45f * width);
                const juce::Point<float> a (X (k * T), cy - h), b (X (k * T), cy + h);
                if (k == 1) { up.startNewSubPath (a); down.startNewSubPath (b); } else { up.lineTo (a); down.lineTo (b); }
            }
            const float dash[] = { 2.0f, 4.0f };
            juce::Path du, dd;
            juce::PathStrokeType st (1.0f);
            st.createDashedStroke (du, up, dash, 2);
            st.createDashedStroke (dd, down, dash, 2);
            g.setColour (C::grey4);
            g.fillPath (du); g.fillPath (dd);
        }
        for (int k = 1; k <= echoes; ++k)
        {
            const float t = k * T, a = std::pow (fb, (float) (k - 1)) * lowThin;
            const float bright = std::pow (toneDark, (float) k);
            const auto base = C::grey4.interpolatedWith (C::soft, bright);
            const float lit = glow (t);
            const auto col = base.interpolatedWith (C::blue, lit);
            const float x = X (t);
            // left / right share: ping-pong alternates, otherwise both (narrower with less Width)
            const bool left = ! pp || (k % 2 == 1), right = ! pp || (k % 2 == 0);
            const float hL = H (a) * (left ? 1.0f : 0.0f), hR = H (a) * (right ? 1.0f : 0.0f) * (pp ? 1.0f : 1.0f);
            const float spread = pp ? 1.0f : 0.55f + 0.45f * width;
            for (int s = 0; s < (wobble > 0.02f ? 3 : 1); ++s)
            {
                const float off = (s - 1) * barW * 0.35f * (wobble > 0.02f ? 1.0f : 0.0f);
                g.setColour (col.withAlpha (s == 1 || wobble <= 0.02f ? 1.0f : 0.35f));
                if (hL > 0) g.fillRoundedRectangle (x - barW * 0.5f + off, cy - hL * spread, barW, hL * spread, barW * 0.5f);
                if (hR > 0) g.fillRoundedRectangle (x - barW * 0.5f + off, cy, barW, hR * spread, barW * 0.5f);
            }
        }
        // the light running along
        if (! on.hits.empty())
        {
            const float t = (float) (on.now - on.hits.back());
            if (t <= view)
            {
                g.setColour (C::white.withAlpha (0.45f * (1.0f - t / view)));
                g.drawVerticalLine ((int) X (t), r.getY(), r.getBottom());
            }
        }
        g.setColour (C::faint); g.setFont (mono (10.0f, 600));
        g.drawText ("L", juce::Rectangle<float> (r.getRight() + 4, cy - half * 0.5f - 7, 14, 14), juce::Justification::centredRight);
        g.drawText ("R", juce::Rectangle<float> (r.getRight() + 4, cy + half * 0.5f - 7, 14, 14), juce::Justification::centredRight);

        readout (g, bounds, dl.getBool ("sync") ? juce::String (noteNames[juce::jlimit (0, 12, dl.getChoice ("note"))]) : formatValue (Fmt::ms, dl.timeMs()), "TIME", false);
        readout (g, bounds, juce::String (fb < 0.01f ? 1 : echoes), "ECHOES", true);
    }
};

// the Time dial: milliseconds, or a note length when Sync is on (then it picks the note)
class TimeDial : public Dial
{
public:
    TimeDial (Delay& d) : Dial (d.param ("time"), "Time", 58), dl (d)
    {
        textFn = [this] (float v) { return dl.getBool ("sync") ? juce::String (noteNames[juce::jlimit (0, 12, dl.getChoice ("note"))]) : formatValue (Fmt::ms, v); };
    }
    Delay& dl;
    void refresh()
    {
        const bool s = dl.getBool ("sync");
        if (s != synced) { synced = s; setParameter (dl.param (s ? "note" : "time"), "Time"); }
        repaint();
    }
private:
    bool synced = false;
};

juce::AudioProcessorEditor* Delay::makeEditor()
{
    auto* ed = new Editor (*this, std::make_unique<EchoStage> (*this), 662, 394, 224);
    ed->pill ("sync", "Sync");
    ed->pill ("pingpong", "Ping-pong");
    auto& td = ed->keep (std::make_unique<TimeDial> (*this));
    ed->addRow (td);
    td.refresh();
    ed->ticks.push_back ([&td] { td.refresh(); });
    ed->dial ("fb", "Feedback");
    ed->dial ("tone", "Tone");
    ed->dial ("mix", "Mix", false, 0, true);
    for (auto* id : { "lowcut", "width", "wobble", "duck" }) ed->dial (id, {}, true);
    ed->finish();
    return ed;
}
} // namespace

std::unique_ptr<Processor> makeReverb() { return std::make_unique<Reverb>(); }
std::unique_ptr<Processor> makeDelay()  { return std::make_unique<Delay>(); }
} // namespace Stock
