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

juce::Path circle (juce::Point<float> c, float r) { juce::Path p; p.addEllipse (c.x - r, c.y - r, 2 * r, 2 * r); return p; }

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
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); }
    double tailSeconds() const override { return getBool ("freeze") ? 60.0 : get ("decay") * 1.5 + get ("pre") * 0.001; }
    juce::AudioProcessorEditor* makeEditor() override;
};

// a 3D room: it grows with Size and changes shape with the space; ripples spread from the
// sound each time you play, bounce off the walls and fade with the decay
class RoomStage : public Stage
{
public:
    explicit RoomStage (Reverb& r) : rv (r) {}
    Reverb& rv;
    Onsets on;
    void tick (double dt) override { on.feed (rv.inPeak.take(), dt); }
    void paintStage (juce::Graphics& g) override
    {
        Persp P;      // the default camera
        P.floor (g);
        const int mode = rv.getChoice ("mode");
        const float s = rv.get ("size"), decay = rv.get ("decay"), pre = rv.get ("pre") / 1000.0f, mix = rv.get ("mix"), diff = rv.get ("diff");
        const bool freeze = rv.getBool ("freeze"), plate = mode == 2;
        const float hiRatio = juce::jlimit (0.12f, 1.0f, std::pow (rv.get ("damp") / 20000.0f, 0.55f));
        float w, h, d, z0 = 0.06f, y0 = 0;
        if (mode == 0) { w = 0.38f + 0.3f * s; h = 0.42f + 0.22f * s; d = 0.4f + 0.3f * s; }
        else if (mode == 1) { w = 0.55f + 0.4f * s; h = 0.62f + 0.3f * s; d = 0.6f + 0.34f * s; }
        else { w = 0.5f + 0.35f * s; h = 0.6f + 0.2f * s; d = 0.035f; z0 = 0.42f; y0 = 0.12f; }
        const float z1 = z0 + d;
        juce::Point<float> fr[4] = { P (-w, y0, z0), P (w, y0, z0), P (w, y0 + h, z0), P (-w, y0 + h, z0) };
        juce::Point<float> bk[4] = { P (-w, y0, z1), P (w, y0, z1), P (w, y0 + h, z1), P (-w, y0 + h, z1) };
        auto quad = [] (juce::Point<float>* q) { juce::Path p; p.startNewSubPath (q[0]); for (int i = 1; i < 4; ++i) p.lineTo (q[i]); p.closeSubPath(); return p; };
        juce::Path faces = quad (bk);
        faces.startNewSubPath (fr[0]); faces.lineTo (fr[1]); faces.lineTo (bk[1]); faces.lineTo (bk[0]); faces.closeSubPath();
        g.setColour (juce::Colours::white.withAlpha (0.025f)); g.fillPath (faces);
        juce::Path back = quad (bk);
        for (int i = 0; i < 4; ++i) { back.startNewSubPath (fr[i]); back.lineTo (bk[i]); }
        g.setColour (C::line2); g.strokePath (back, juce::PathStrokeType (1.2f));
        // ripples
        const float sp[3] = { plate ? 0.0f : -w * 0.45f, plate ? y0 + h * 0.5f : 0.0f, plate ? z0 : z0 + d * 0.35f };
        auto ring = [&] (float r)
        {
            juce::Path p;
            for (int i = 0; i <= 44; ++i)
            {
                const float th = (float) i / 44.0f * juce::MathConstants<float>::twoPi;
                juce::Point<float> q = plate
                    ? P (juce::jlimit (-w, w, sp[0] + r * std::cos (th)), juce::jlimit (y0, y0 + h, sp[1] + r * 0.9f * std::sin (th)), z0)
                    : P (juce::jlimit (-w, w, sp[0] + r * std::cos (th)), 0, juce::jlimit (z0, z1, sp[2] + r * 0.75f * std::sin (th)));
                if (i == 0) p.startNewSubPath (q); else p.lineTo (q);
            }
            return p;
        };
        const float gap = 0.045f + 0.09f * s + (1 - diff) * 0.05f, speed = 0.6f + w * 1.4f, wet = std::sin (mix * juce::MathConstants<float>::halfPi);
        juce::Path hi, mid, dim;
        for (auto t0 : on.hits)
            for (int k = 0; k < 14; ++k)
            {
                const float age = (float) (on.now - t0), a = age - k * gap - pre;
                if (a < 0) continue;
                const float r = 0.03f + a * speed;
                if (r > w * 2.6f) continue;
                const float op = freeze ? wet : wet * std::exp (-6.9f * (a + pre) / decay);
                if (op < 0.04f) continue;
                const float hop = freeze ? 1.0f : std::exp (-6.9f * (a + pre) / (decay * hiRatio));
                (hop > 0.35f && op > 0.12f ? hi : op > 0.18f ? mid : dim).addPath (ring (r));
            }
        g.setColour (C::faint.withAlpha (0.55f)); g.strokePath (dim, juce::PathStrokeType (1.2f));
        g.setColour (C::soft.withAlpha (0.6f)); g.strokePath (mid, juce::PathStrokeType (1.3f));
        g.setColour (C::blue.withAlpha (0.9f)); g.strokePath (hi, juce::PathStrokeType (1.5f));
        g.setColour (C::faint); g.strokePath (quad (fr), juce::PathStrokeType (1.4f));
        const auto sc = P (sp[0], plate ? sp[1] : 0.16f, sp[2]);
        const float pulse = on.hits.empty() ? 0.0f : 1.0f - juce::jmin (1.0f, (float) (on.now - on.hits.back()) / 0.25f);
        g.setColour (C::blue.withAlpha (0.18f)); g.fillPath (circle (sc, 10 + pulse * 8));
        g.setColour (C::blue); g.fillPath (circle (sc, 5));
        auto r = getLocalBounds().toFloat();
        readout (g, r, freeze ? juce::String::fromUTF8 ("\xe2\x88\x9e") : formatValue (Fmt::sec, decay), "DECAY", false);
        const float meters = mode == 0 ? 6 + 10 * s : mode == 1 ? 18 + 30 * s : 1 + 1.5f * s;
        readout (g, r, plate ? juce::String (meters, 1) + " m" : juce::String (juce::roundToInt (meters)) + " m", plate ? "PLATE" : (mode == 0 ? "ROOM SIZE" : "HALL SIZE"), true);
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
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); }
    double tailSeconds() const override
    {
        const double fb = juce::jmax (0.01, (double) get ("fb"));
        return juce::jmin (30.0, timeMs() / 1000.0 * (1.0 + std::log (0.001) / std::log (fb)));
    }
    juce::AudioProcessorEditor* makeEditor() override;
};

// echoes as rings going back into the distance (left / right in ping-pong); they light up as they play
class EchoStage : public Stage
{
public:
    explicit EchoStage (Delay& d) : dl (d) {}
    Delay& dl;
    Onsets on;
    void tick (double dt) override { on.feed (dl.inPeak.take(), dt); }
    void paintStage (juce::Graphics& g) override
    {
        Persp P; P.fy = 200; P.h = 160; P.vy = 14; P.d = 0.62f;
        P.floor (g, C::grid, -1.2f, 1.2f, 8, 6);
        const float time = dl.timeMs() / 1000.0f, fb = dl.get ("fb"), mix = dl.get ("mix"), wd = dl.get ("width");
        const bool pp = dl.getBool ("pingpong");
        const float loss = -6.0f * (1.0f - std::pow (juce::jmin (1.0f, dl.get ("tone") / 20000.0f), 0.4f)) - 2.0f * (dl.get ("lowcut") / 1000.0f);
        struct E { int k; float t, lv; };
        std::vector<E> ech;
        float lv = obs::dsp::gainToDb (std::sin (mix * juce::MathConstants<float>::halfPi));
        for (int k = 1; k <= 16; ++k)
        {
            const float t = k * time;
            if (t > 8 || lv < -48) break;
            ech.push_back ({ k, t, lv });
            if (fb <= 0.001f) break;
            lv += obs::dsp::gainToDb (fb) + loss;
        }
        const float lastT = ech.empty() ? time : ech.back().t;
        const float T = juce::jmin (8.5f, juce::jmax (time * 1.4f, lastT + time * 0.5f, 0.05f));
        const double since = on.hits.empty() ? 1.0e9 : on.now - on.hits.back();
        juce::Path shadows, stems, hi, mid, lo, lit;
        for (auto it = ech.rbegin(); it != ech.rend(); ++it)
        {
            const auto& e = *it;
            const float z = 0.08f + 0.88f * (e.t / T), x = pp ? (e.k % 2 ? -0.5f : 0.5f) * wd : 0.0f;
            const float nl = (juce::jmax (-48.0f, e.lv) + 48.0f) / 48.0f;
            const float R = (0.05f + 0.17f * nl) * 250.0f * (1.0f - 0.62f * z);
            const auto c = P (x, 0.42f, z), gnd = P (x, 0, z);
            shadows.addEllipse (gnd.x - R * 0.9f, gnd.y - R * 0.2f, R * 1.8f, R * 0.4f);
            stems.startNewSubPath (gnd); stems.lineTo (c.x, c.y + R);
            const bool on = since >= e.t && since - e.t < 0.15;
            (on ? lit : e.lv > -14 ? hi : e.lv > -30 ? mid : lo).addEllipse (c.x - R, c.y - R, 2 * R, 2 * R);
        }
        g.setColour (juce::Colours::black.withAlpha (0.35f)); g.fillPath (shadows);
        g.setColour (C::grey3); g.strokePath (stems, juce::PathStrokeType (1.5f));
        auto ringSet = [&] (juce::Path& p, juce::Colour c, float wdt) { g.setColour (c.withAlpha (0.08f)); g.fillPath (p); g.setColour (c); g.strokePath (p, juce::PathStrokeType (wdt)); };
        ringSet (lo, C::grey5, 2.0f); ringSet (mid, C::dim, 2.2f); ringSet (hi, C::text, 2.5f); ringSet (lit, C::blue, 3.0f);
        g.setColour (C::mute);
        g.fillPath (circle (P (0, 0.42f, 0.02f), since < 0.12 ? 8.0f : 6.0f));
        auto r = getLocalBounds().toFloat();
        const bool sync = dl.getBool ("sync");
        readout (g, r, sync ? juce::String (noteNames[juce::jlimit (0, 12, dl.getChoice ("note"))]) : formatValue (Fmt::ms, dl.timeMs()),
                 sync ? juce::String (juce::roundToInt (dl.timeMs())) + " MS AT " + juce::String (juce::roundToInt (dl.bpm.load())) + " BPM" : juce::String ("TIME"), false);
        readout (g, r, juce::String ((int) ech.size()), "ECHOES", true);
        if (pp)
        {
            g.setColour (C::faint); g.setFont (mono (10.0f, 600));
            g.drawText ("L", juce::Rectangle<float> (14, r.getBottom() - 24, 20, 14), juce::Justification::left);
            g.drawText ("R", juce::Rectangle<float> (r.getRight() - 34, r.getBottom() - 24, 20, 14), juce::Justification::right);
        }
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
