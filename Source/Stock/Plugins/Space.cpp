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
        p.choice ("mode", "Space", { "Room", "Hall", "Plate", "Chamber", "Cathedral" }, 1);   // (shown Room, Chamber, Hall, Cathedral, Plate)
        p.real ("size", "Size", 0, 1, 0.55f, Fmt::pct);
        p.real ("decay", "Decay", 0.2f, 20, 2.4f, Fmt::sec, 1);
        p.real ("pre", "Pre-delay", 0, 250, 12, Fmt::ms, 2);
        p.real ("damp", "Tone", 1000, 20000, 7500, Fmt::hz, 1);
        p.real ("mix", "Mix", 0, 1, 0.3f, Fmt::pct);
        p.real ("depth", "Depth", 0, 1, 0.25f, Fmt::pct);
        p.real ("rate", "Rate", 0.05f, 5, 0.6f, Fmt::rate, 1);
        p.real ("diff", "Diffusion", 0, 1, 0.8f, Fmt::pct);
        p.real ("early", "Early", 0, 1, 0.5f, Fmt::pct);
        p.real ("width", "Width", 0, 1, 1, Fmt::pct);
        p.real ("lowcut", "Low cut", 20, 1000, 120, Fmt::lowCut, 1);
        p.real ("highcut", "High cut", 1000, 20000, 16000, Fmt::highCut, 1);
        p.toggle ("freeze", "Freeze", false);
        p.real ("bass", "Bass", 0.3f, 3.0f, 1.0f, Fmt::times, 1);
        p.real ("duck", "Duck", 0, 1, 0, Fmt::pct);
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
        p.bass = get ("bass"); p.duck = get ("duck");
        return p;
    }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void resetState() override { eng.reset(); }
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); }
    double tailSeconds() const override { return getBool ("freeze") ? 60.0 : get ("decay") * 1.5 * juce::jmax (1.0f, get ("bass")) + get ("pre") * 0.001; }
    juce::AudioProcessorEditor* makeEditor() override;
};

// The space from above: its walls grow with Size and change shape with Room / Hall / Plate. Each time you play,
// the sound spreads from the source as a wave, bounces off the walls (the early reflections, also drawn as faint
// The space from above: its walls grow with Size and change shape with the space (a cathedral has its nave and
// transept, a plate is a metal sheet on four hangers). Each time you play, the sound spreads from the source as a
// wave, bounces off the walls (the early reflections, also drawn as faint paths to the listener) and the space
// fills with a glow that fades with the decay; less Tone keeps the glow darker.
class RoomStage : public Stage
{
public:
    explicit RoomStage (Reverb& r) : rv (r) {}
    Reverb& rv;
    Onsets on;
    void tick (double dt) override { on.feed (rv.inPeak.take(), dt); }

    void paintStage (juce::Graphics& g) override
    {
        using M = obs::dsp::Reverb;
        auto bounds = getLocalBounds().toFloat();
        const int mode = rv.getChoice ("mode");
        const bool plate = mode == M::plate, freeze = rv.getBool ("freeze");
        const float size = rv.get ("size"), decay = rv.get ("decay"), pre = rv.get ("pre") * 0.001f;
        const float damp = rv.get ("damp"), early = rv.get ("early");
        const float bright = (float) M::hfRatioFor (damp, mode);
        // the walls: a short stage (the Advanced view) leaves the corners to the readouts
        const bool shortStage = bounds.getHeight() < 180;
        auto area = shortStage ? bounds.reduced (128.0f, 12.0f) : bounds.reduced (20.0f, 30.0f).withTrimmedTop (16.0f);
        float W = 0, aspect = 1;
        switch (mode)
        {
            case M::room:      W = 190 + 190 * size; aspect = 1.45f; break;
            case M::chamber:   W = 230 + 200 * size; aspect = 1.9f;  break;
            case M::hall:      W = 300 + 240 * size; aspect = 2.7f;  break;
            case M::cathedral: W = 360 + 230 * size; aspect = 2.3f;  break;
            default:           W = 250 + 220 * size; aspect = 3.4f;  break;
        }
        W = juce::jmin (W * (shortStage ? 0.8f : 1.0f), area.getWidth());
        float H = juce::jmin (W / aspect, area.getHeight());
        W = juce::jmin (W, H * aspect * 1.15f);
        const float cx = area.getCentreX(), cy = area.getCentreY();
        const juce::Rectangle<float> room (cx - W * 0.5f, cy - H * 0.5f, W, H);
        juce::Path floor;
        if (mode == M::cathedral)
        {
            // one outline: the nave, the transept crossing it, and the rounded apse at the end
            const auto nave = room.withSizeKeepingCentre (W * 0.86f, H * 0.5f).withX (room.getX());
            const float t0 = room.getX() + W * 0.58f, t1 = t0 + W * 0.16f;
            floor.startNewSubPath (nave.getX(), nave.getY());
            floor.lineTo (t0, nave.getY()); floor.lineTo (t0, room.getY()); floor.lineTo (t1, room.getY()); floor.lineTo (t1, nave.getY());
            floor.lineTo (nave.getRight(), nave.getY());
            floor.addCentredArc (nave.getRight(), cy, nave.getHeight() * 0.5f, nave.getHeight() * 0.5f, 0.0f, 0.0f, juce::MathConstants<float>::pi);
            floor.lineTo (t1, nave.getBottom()); floor.lineTo (t1, room.getBottom()); floor.lineTo (t0, room.getBottom()); floor.lineTo (t0, nave.getBottom());
            floor.lineTo (nave.getX(), nave.getBottom());
            floor.closeSubPath();
        }
        else floor.addRoundedRectangle (room, plate ? 4.0f : 3.0f);
        const auto walls = mode == M::cathedral ? room.withSizeKeepingCentre (W * 0.86f, H * 0.5f).withX (room.getX()) : room;
        const juce::Point<float> src (walls.getX() + walls.getWidth() * 0.22f, walls.getCentreY() - walls.getHeight() * 0.08f),
                                 ear (walls.getRight() - walls.getWidth() * 0.25f, walls.getCentreY() + walls.getHeight() * 0.14f);

        // faint floor grid around it
        g.setColour (C::grid);
        for (float x = std::fmod (cx, 32.0f); x < bounds.getWidth(); x += 32.0f) g.drawVerticalLine ((int) x, 0, bounds.getHeight());
        for (float y = std::fmod (cy, 32.0f); y < bounds.getHeight(); y += 32.0f) g.drawHorizontalLine ((int) y, 0, bounds.getWidth());
        {
            juce::Path pad (floor);
            g.setColour (C::stage);
            g.strokePath (pad, juce::PathStrokeType (16.0f, juce::PathStrokeType::mitered));
            g.fillPath (pad);
        }
        g.setColour (plate ? juce::Colour (0xff23262a) : C::field); g.fillPath (floor);

        // the space filling with sound after each note, fading with the decay
        float level = 0;
        if (! on.hits.empty())
        {
            const float t = (float) (on.now - on.hits.back()) - pre;
            if (t > 0) level = freeze ? 1.0f : std::exp (-6.9f * t / juce::jmax (0.2f, decay));
        }
        if (level > 0.002f)
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (floor);
            g.setGradientFill (juce::ColourGradient (C::blue.withAlpha (0.20f * level * (0.4f + 0.6f * bright)), src.x, src.y,
                                                     C::blue.withAlpha (0.05f * level), room.getRight(), room.getBottom(), true));
            g.fillRect (room);
        }

        // early reflections: source -> wall -> listener
        const juce::Point<float> images[4] = { { 2 * walls.getX() - src.x, src.y }, { 2 * walls.getRight() - src.x, src.y },
                                               { src.x, 2 * walls.getY() - src.y }, { src.x, 2 * walls.getBottom() - src.y } };
        if (! plate && early > 0.001f)
        {
            juce::Path rays;
            for (auto& im : images)
            {
                const juce::Line<float> l (im, ear);
                juce::Point<float> hit;
                for (auto wall : { juce::Line<float> (walls.getTopLeft(), walls.getTopRight()), juce::Line<float> (walls.getBottomLeft(), walls.getBottomRight()),
                                   juce::Line<float> (walls.getTopLeft(), walls.getBottomLeft()), juce::Line<float> (walls.getTopRight(), walls.getBottomRight()) })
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
            g.reduceClipRegion (floor);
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
                    for (int k2 = 1; k2 <= 3; ++k2)       // a plate rings in tight, dense waves
                    {
                        const float rk = rad - k2 * 9.0f;
                        if (rk <= 0) continue;
                        g.setColour (C::blue.withAlpha (0.45f * fade / k2 * (0.4f + 0.6f * bright)));
                        g.drawEllipse (src.x - rk, src.y - rk, rk * 2, rk * 2, stroke);
                    }
            }
        }
        g.setColour (plate ? C::soft.withAlpha (0.7f) : C::grey5);
        g.strokePath (floor, juce::PathStrokeType (plate ? 1.2f : 2.0f));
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
        float meters = 0;
        const char* name = "";
        switch (mode)
        {
            case M::room:      meters = 6 + 10 * size;   name = "ROOM"; break;
            case M::chamber:   meters = 8 + 14 * size;   name = "CHAMBER"; break;
            case M::hall:      meters = 18 + 30 * size;  name = "HALL"; break;
            case M::cathedral: meters = 30 + 50 * size;  name = "CATHEDRAL"; break;
            default:           meters = 1 + 1.5f * size; name = "PLATE"; break;
        }
        readout (g, bounds, plate ? juce::String (meters, 1) + " m" : juce::String (juce::roundToInt (meters)) + " m", name, true);
    }
};

juce::AudioProcessorEditor* Reverb::makeEditor()
{
    auto* ed = new Editor (*this, std::make_unique<RoomStage> (*this), 780, 394, 224);
    ed->seg ("mode").order ({ "Room", "Chamber", "Hall", "Cathedral", "Plate" }, { 0, 3, 1, 4, 2 });
    auto decayText = [this] (float v) { return getBool ("freeze") ? juce::String::fromUTF8 ("\xe2\x88\x9e") : formatValue (Fmt::sec, v); };
    // Simple: the five that shape most reverbs
    ed->dial ("size", "Size");
    ed->dial ("decay", "Decay").textFn = decayText;
    ed->dial ("pre", "Pre-delay");
    ed->dial ("damp", "Tone");
    ed->dial ("mix", "Mix", false, 0, true);
    // Advanced: everything, on two rows
    ed->dial ("size", "Size", true, 46);
    ed->dial ("decay", "Decay", true, 46).textFn = decayText;
    ed->dial ("pre", "Pre-delay", true, 46);
    ed->dial ("damp", "Tone", true, 46);
    ed->dial ("bass", "Bass", true, 46);
    ed->dial ("mix", "Mix", true, 46, true);
    ed->secondMoreRow (138);
    ed->dial ("early", "Early", true, 46);
    ed->dial ("diff", "Diffusion", true, 46);
    ed->dial ("depth", "Mod depth", true, 46);
    ed->dial ("rate", "Mod rate", true, 46);
    ed->dial ("width", "Width", true, 46);
    ed->dial ("lowcut", "Low cut", true, 46);
    ed->dial ("highcut", "High cut", true, 46);
    ed->dial ("duck", "Duck", true, 46);
    ed->pill ("freeze", "Freeze", true, true);
    ed->finish ("Advanced", "Simple");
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
        p.choice ("pingpong", "Stereo", { "Stereo", "Ping-pong", "Dual" }, 1);       // (was an on/off Ping-pong: off = Stereo, on = Ping-pong)
        p.real ("fb", "Feedback", 0, 0.95f, 0.38f, Fmt::pct);
        p.real ("tone", "Tone", 1000, 20000, 6500, Fmt::highCut, 1);
        p.real ("mix", "Mix", 0, 1, 0.25f, Fmt::pct);
        p.real ("lowcut", "Low cut", 20, 1000, 150, Fmt::lowCut, 1);
        p.real ("width", "Width", 0, 1, 1, Fmt::pct);
        p.real ("wobble", "Mod", 0, 1, 0, Fmt::pct);
        p.real ("duck", "Duck", 0, 1, 0, Fmt::pct);
        p.choice ("mode", "Mode", { "Digital", "Tape", "Analog", "Reverse" }, 0);
        p.real ("offset", "Offset", -0.5f, 0.5f, 0.25f, Fmt::offset);
        p.real ("drive", "Drive", 0, 1, 0, Fmt::pct);
        p.real ("diffuse", "Diffusion", 0, 1, 0, Fmt::pct);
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
        p.width = get ("width"); p.wobble = get ("wobble"); p.duck = get ("duck"); p.routing = getChoice ("pingpong");
        p.mode = getChoice ("mode"); p.offset = get ("offset"); p.drive = get ("drive"); p.diffuse = get ("diffuse");
        return p;
    }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void resetState() override { eng.reset(); }
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); }
    double tailSeconds() const override
    {
        const double fb = juce::jmax (0.01, (double) get ("fb"));
        const double longest = timeMs() / 1000.0 * (getChoice ("pingpong") == 2 ? 1.0 + juce::jmax (0.0f, get ("offset")) : 1.0) * (getChoice ("mode") == 3 ? 2.0 : 1.0);
        return juce::jmin (30.0, longest * (1.0 + std::log (0.001) / std::log (fb)) + (get ("diffuse") > 0.01f ? 0.2 : 0.0));
    }
    juce::AudioProcessorEditor* makeEditor() override;
};

// The echoes on a timeline: the sound at 0, then each repeat (left channel up, right down, so ping-pong
// The echoes on a timeline: the sound at 0, then each repeat as a bar, left side up and right side down,
// shrinking with the feedback and darkening with the tone (Tape and Analog darken faster). Ping-pong alternates
// sides, Dual draws the right side on its own times, Reverse shows each repeat swelling in backwards, Mod
// smears the bars, Diffusion blurs them into a wash. Each repeat lights up as it plays.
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
        using E = obs::dsp::Delay;
        auto bounds = getLocalBounds().toFloat();
        const float T = juce::jmax (0.001f, dl.timeMs() * 0.001f), fb = dl.get ("fb"), tone = dl.get ("tone"), lowCut = dl.get ("lowcut");
        const float wobble = dl.get ("wobble"), width = dl.get ("width"), diffuse = dl.get ("diffuse");
        const int routing = dl.getChoice ("pingpong"), mode = dl.getChoice ("mode");
        const bool pp = routing == E::pingPong, dual = routing == E::dual, rev = mode == E::reverse;
        const float TR = dual ? T * (1.0f + dl.get ("offset")) : T;
        // repeats until they are 48 dB down
        int n = 1;
        while (n < 24 && std::pow (juce::jmax (fb, 1.0e-3f), (float) n) > 0.004f) ++n;
        echoes = fb < 0.01f ? 1 : n;
        const float view = juce::jmax (T, TR) * ((float) echoes + 0.6f);

        juce::String time = dl.getBool ("sync") ? juce::String (noteNames[juce::jlimit (0, 12, dl.getChoice ("note"))]) : formatValue (Fmt::ms, dl.timeMs());
        if (dual) time = dl.getBool ("sync") ? time + " / " + juce::String (TR * 1000.0f, 0) + " ms"
                                             : juce::String (juce::roundToInt (T * 1000.0f)) + " / " + formatValue (Fmt::ms, TR * 1000.0f);
        // a short stage (the Advanced view) leaves the corners to the readouts
        const bool shortStage = bounds.getHeight() < 180;
        auto r = bounds.reduced (16.0f, shortStage ? 10.0f : 14.0f);
        if (shortStage)
        {
            const float readW = (float) juce::GlyphArrangement::getStringWidthInt (mono (18.0f, 500), time);
            r.removeFromLeft (juce::jmax (112.0f, readW + 46.0f));
            r.removeFromRight (100.0f);
        }
        else { r.removeFromTop (38.0f); r.removeFromRight (18.0f); }
        const auto axis = r.removeFromBottom (14.0f);
        const float cy = r.getCentreY(), half = r.getHeight() * 0.5f - 2.0f;
        auto X = [&] (float t) { return r.getX() + 4.0f + t / view * (r.getWidth() - 4.0f); };
        auto H = [&] (float a) { return juce::jlimit (0.0f, 1.0f, (20.0f * std::log10 (juce::jmax (a, 1.0e-5f)) + 48.0f) / 48.0f) * half; };

        g.setColour (C::line);
        g.drawHorizontalLine ((int) cy, r.getX(), r.getRight());
        g.setFont (mono (9.5f));
        const int labelEvery = echoes <= (shortStage ? 8 : 12) ? 1 : echoes <= 16 ? 2 : 3;
        for (int k = 0; k <= echoes; k += labelEvery)
        {
            const float x = X (k * T);
            g.setColour (C::grey5);
            const float ms = k * T * 1000.0f;
            g.drawText (k == 0 ? juce::String ("0") : ms < 1000 ? juce::String (juce::roundToInt (ms)) : juce::String (ms / 1000.0f, 2) + " s",
                        juce::Rectangle<float> (k == 0 ? x - 2 : x - 30, axis.getY() + 1, 60, 12), k == 0 ? juce::Justification::centredLeft : juce::Justification::centred, false);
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
        const float charDark = mode == E::tape ? 0.9f : mode == E::analog ? 0.72f : 1.0f;
        const float toneDark = std::pow (juce::jlimit (0.05f, 1.0f, tone / 20000.0f), 0.45f) * charDark;
        const float lowThin = 1.0f - 0.35f * juce::jlimit (0.0f, 1.0f, std::log (juce::jmax (20.0f, lowCut) / 20.0f) / std::log (50.0f));
        const float spread = pp ? 1.0f : 0.55f + 0.45f * width;
        const float smear = wobble + (mode == E::tape ? 0.3f : mode == E::analog ? 0.15f : 0.0f);
        const float barW = 4.0f + 7.0f * juce::jmin (1.0f, smear) + 10.0f * diffuse;

        // each side's repeats: when they come and how loud they are
        struct Echo { float t, a; int k; };
        auto side = [&] (bool left)
        {
            std::vector<Echo> v;
            for (int k = 1; k <= echoes; ++k)
            {
                if (pp && (k % 2 == 1) != left) continue;
                v.push_back ({ k * (left ? T : TR), std::pow (fb, (float) (k - 1)) * lowThin, k });
            }
            return v;
        };
        const auto echoL = side (true), echoR = side (false);

        // how the repeats fade: a faint line over their tops (filled in as a wash with Diffusion)
        for (int s = 0; s < 2; ++s)
        {
            const auto& es = s == 0 ? echoL : echoR;
            if (es.empty()) continue;
            juce::Path env, wash;
            wash.startNewSubPath (X (es.front().t), cy);
            for (size_t q = 0; q < es.size(); ++q)
            {
                const float h = H (es[q].a) * spread;
                const juce::Point<float> pt (X (es[q].t), s == 0 ? cy - h : cy + h);
                if (q == 0) env.startNewSubPath (pt); else env.lineTo (pt);
                wash.lineTo (pt);
            }
            wash.lineTo (X (es.back().t), cy);
            wash.closeSubPath();
            if (diffuse > 0.01f) { g.setColour (C::blue.withAlpha (0.10f * diffuse)); g.fillPath (wash); }
            const float dash[] = { 2.0f, 4.0f };
            juce::Path d;
            juce::PathStrokeType (1.0f).createDashedStroke (d, env, dash, 2);
            g.setColour (C::grey4);
            g.fillPath (d);
        }
        // the repeats
        for (int s = 0; s < 2; ++s)
            for (auto& e : s == 0 ? echoL : echoR)
            {
                const float bright = std::pow (toneDark, (float) e.k);
                const auto col = C::grey4.interpolatedWith (C::soft, bright).interpolatedWith (C::blue, glow (e.t));
                const float x = X (e.t), h = H (e.a) * spread;
                const float y0 = s == 0 ? cy - h : cy;
                if (rev)
                {
                    // a reversed repeat swells in and stops dead
                    const float x0 = X (e.t - 0.85f * (s == 0 ? T : TR));
                    juce::Path w;
                    w.startNewSubPath (x0, cy);
                    w.lineTo (x, s == 0 ? cy - h : cy + h);
                    w.lineTo (x + barW * 0.5f, s == 0 ? cy - h : cy + h);
                    w.lineTo (x + barW * 0.5f, cy);
                    w.closeSubPath();
                    g.setGradientFill (juce::ColourGradient (col.withAlpha (0.0f), x0, cy, col, x, cy, false));
                    g.fillPath (w);
                    continue;
                }
                const int ghosts = smear > 0.02f ? 3 : 1;
                for (int gh = 0; gh < ghosts; ++gh)
                {
                    const float off = ghosts > 1 ? (gh - 1) * barW * 0.35f : 0.0f;
                    g.setColour (col.withAlpha ((gh == 1 || ghosts == 1 ? 1.0f : 0.35f) * (1.0f - 0.45f * diffuse)));
                    g.fillRoundedRectangle (x - barW * 0.5f + off, y0, barW, h, barW * 0.5f);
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
        const float lx = shortStage ? r.getX() - 22 : r.getRight() + 4;
        g.drawText ("L", juce::Rectangle<float> (lx, cy - half * 0.5f - 7, 14, 14), juce::Justification::centredRight);
        g.drawText ("R", juce::Rectangle<float> (lx, cy + half * 0.5f - 7, 14, 14), juce::Justification::centredRight);

        readout (g, bounds, time, dual ? "TIME L / R" : "TIME", false);
        readout (g, bounds, juce::String (fb < 0.01f ? 1 : echoes), "ECHOES", true);
    }
};

// the Time dial: milliseconds, or a note length when Sync is on (then it picks the note)
class TimeDial : public Dial
{
public:
    TimeDial (Delay& d, int size) : Dial (d.param ("time"), "Time", size), dl (d)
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
    auto* ed = new Editor (*this, std::make_unique<EchoStage> (*this), 780, 394, 224);
    ed->seg ("pingpong");
    ed->pill ("sync", "Sync");
    auto timeDial = [this, ed] (int size, bool more)
    {
        auto& td = ed->keep (std::make_unique<TimeDial> (*this, size));
        ed->addRow (td, more);
        td.refresh();
        ed->ticks.push_back ([&td] { td.refresh(); });
    };
    // Simple: the character and the four that matter most
    ed->rowSeg ("mode", "Mode");
    timeDial (58, false);
    ed->dial ("fb", "Feedback");
    ed->dial ("tone", "Tone");
    ed->dial ("mix", "Mix", false, 0, true);
    // Advanced: the same, and everything else on a second row
    ed->rowSeg ("mode", "Mode", {}, false, true);
    timeDial (46, true);
    ed->dial ("fb", "Feedback", true, 46);
    ed->dial ("tone", "Tone", true, 46);
    ed->dial ("mix", "Mix", true, 46, true);
    ed->secondMoreRow (138);
    auto& offset = ed->dial ("offset", "Offset", true, 46, false, true);
    ed->ticks.push_back ([this, &offset]
    {
        // the right side's own time only matters in Dual
        const bool on = getChoice ("pingpong") == obs::dsp::Delay::dual;
        if (offset.isEnabled() != on) { offset.setEnabled (on); offset.setAlpha (on ? 1.0f : 0.35f); }
    });
    ed->dial ("width", "Width", true, 46);
    ed->dial ("lowcut", "Low cut", true, 46);
    ed->dial ("wobble", "Mod", true, 46);
    ed->dial ("drive", "Drive", true, 46);
    ed->dial ("diffuse", "Diffusion", true, 46);
    ed->dial ("duck", "Duck", true, 46);
    ed->finish ("Advanced", "Simple");
    return ed;
}
} // namespace

std::unique_ptr<Processor> makeReverb() { return std::make_unique<Reverb>(); }
std::unique_ptr<Processor> makeDelay()  { return std::make_unique<Delay>(); }
} // namespace Stock
