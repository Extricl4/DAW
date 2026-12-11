// Utility, Tuner
#include "Plugins.h"
#include "../dsp/Tone.h"

namespace Stock
{
using namespace UI;

namespace
{
class Utility final : public Processor
{
public:
    static Params params()
    {
        Params p;
        p.real ("gain", "Gain", -24, 24, 0, Fmt::gain);
        p.real ("pan", "Pan", -1, 1, 0, Fmt::pan);
        p.real ("width", "Width", 0, 2, 1, Fmt::pct);
        p.toggle ("mono", "Mono", false);
        p.toggle ("swap", "Swap", false);
        p.toggle ("phaseL", "Phase L", false);
        p.toggle ("phaseR", "Phase R", false);
        return p;
    }
    Utility() : Processor (utilityInfo, params()) {}
    obs::dsp::Utility eng;
    SampleFifo fifo { 8192 };
    obs::dsp::Utility::Params cur() const
    {
        obs::dsp::Utility::Params p;
        p.gainDb = get ("gain"); p.pan = get ("pan"); p.width = get ("width");
        p.mono = getBool ("mono"); p.swap = getBool ("swap"); p.phaseL = getBool ("phaseL"); p.phaseR = getBool ("phaseR");
        return p;
    }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); fifo.push (l, r, n); }
    juce::AudioProcessorEditor* makeEditor() override;
};

// the stereo field on a 3D floor, the level of each side as a column, and the correlation
class FieldStage : public Stage
{
public:
    explicit FieldStage (Utility& u) : ut (u) {}
    Utility& ut;
    std::vector<float> l = std::vector<float> (2048), r = std::vector<float> (2048);
    std::vector<juce::Point<float>> dots;
    float corr = 0, dbL = -60, dbR = -60, pkL = -60, pkR = -60;
    void tick (double) override
    {
        const int n = ut.fifo.pull (l.data(), r.data(), 2048);
        if (n <= 0) { dbL = juce::jmax (-60.0f, dbL - 2); dbR = juce::jmax (-60.0f, dbR - 2); return; }
        double sLL = 0, sRR = 0, sLR = 0;
        dots.clear();
        const int step = juce::jmax (1, n / 240);
        for (int i = 0; i < n; ++i)
        {
            sLL += (double) l[(size_t) i] * l[(size_t) i]; sRR += (double) r[(size_t) i] * r[(size_t) i]; sLR += (double) l[(size_t) i] * r[(size_t) i];
            if (i % step == 0) dots.push_back ({ (r[(size_t) i] - l[(size_t) i]) * 0.7071f, (l[(size_t) i] + r[(size_t) i]) * 0.7071f });
        }
        corr = sLL > 1e-12 && sRR > 1e-12 ? (float) (sLR / std::sqrt (sLL * sRR)) : 0.0f;
        dbL = obs::dsp::gainToDb ((float) std::sqrt (sLL / n)) + 3; dbR = obs::dsp::gainToDb ((float) std::sqrt (sRR / n)) + 3;
        pkL = juce::jmax (dbL, pkL - 0.6f); pkR = juce::jmax (dbR, pkR - 0.6f);
    }
    void paintStage (juce::Graphics& g) override
    {
        Persp P; P.hw = 260; P.h = 140;
        P.floor (g);
        juce::Path guide;
        guide.startNewSubPath (P (0, 0, 0.05f)); guide.lineTo (P (0, 0, 0.95f)); guide.startNewSubPath (P (-0.9f, 0, 0.5f)); guide.lineTo (P (0.9f, 0, 0.5f));
        juce::Path dashed; const float dl[] = { 3, 4 };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, guide, dl, 2);
        g.setColour (C::grey3); g.fillPath (dashed);
        const float pan = ut.get ("pan"), w = ut.getBool ("mono") ? 0.0f : ut.get ("width");
        const float cx = pan * 0.7f, spread = juce::jmin (0.85f, 0.05f + w * 0.4f);
        juce::Path arc;
        for (int i = 0; i <= 40; ++i)
        {
            const float th = juce::MathConstants<float>::pi * i / 40.0f;
            const auto q = P (cx + spread * std::cos (juce::MathConstants<float>::pi - th), 0.01f, 0.5f - 0.3f * std::sin (th));
            if (i == 0) arc.startNewSubPath (q); else arc.lineTo (q);
        }
        arc.closeSubPath();
        g.setColour (C::blue.withAlpha (0.05f)); g.fillPath (arc);
        g.setColour (C::blue.withAlpha (0.5f)); g.strokePath (arc, juce::PathStrokeType (1.5f));
        g.setColour (C::soft.withAlpha (0.6f));
        for (auto d : dots)
        {
            const auto q = P (juce::jlimit (-0.9f, 0.9f, d.x * 1.6f), 0.02f, juce::jlimit (0.05f, 0.95f, 0.5f - d.y * 0.6f));
            g.fillRect (q.x, q.y, 2.0f, 2.0f);
        }
        auto H = [] (float db) { return (juce::jlimit (-48.0f, 0.0f, db) + 48.0f) / 48.0f * 0.95f; };
        auto column = [&] (float x, float db, float pk, bool left)
        {
            const float h = juce::jmax (0.01f, H (db)), w0 = 0.1f, z = 0.12f, dz = 0.08f, sx = left ? x + w0 : x;
            juce::Path side, front, top;
            side.startNewSubPath (P (sx, 0, z)); side.lineTo (P (sx, 0, z + dz)); side.lineTo (P (sx, h, z + dz)); side.lineTo (P (sx, h, z)); side.closeSubPath();
            front.startNewSubPath (P (x, 0, z)); front.lineTo (P (x + w0, 0, z)); front.lineTo (P (x + w0, h, z)); front.lineTo (P (x, h, z)); front.closeSubPath();
            top.startNewSubPath (P (x, h, z)); top.lineTo (P (x + w0, h, z)); top.lineTo (P (x + w0, h, z + dz)); top.lineTo (P (x, h, z + dz)); top.closeSubPath();
            g.setColour (C::grey4); g.fillPath (side);
            g.setColour (C::soft); g.fillPath (front);
            g.setColour (C::white); g.fillPath (top);
            g.setColour (C::blue); g.drawLine (juce::Line<float> (P (x, H (pk), z), P (x + w0, H (pk), z)), 2.0f);
        };
        column (-1.12f, dbL, pkL, true);
        column (1.02f, dbR, pkR, false);
        g.setColour (C::faint); g.setFont (mono (10.0f, 600));
        g.drawText ("L", juce::Rectangle<float> (22, 200, 20, 14), juce::Justification::left);
        g.drawText ("R", juce::Rectangle<float> ((float) getWidth() - 42, 200, 20, 14), juce::Justification::right);
        readout (g, getLocalBounds().toFloat(), (corr >= 0 ? "+" : juce::String::fromUTF8 ("\xe2\x88\x92")) + juce::String (std::abs (corr), 2), "CORRELATION", true, C::blue);
    }
};

juce::AudioProcessorEditor* Utility::makeEditor()
{
    auto* ed = new Editor (*this, std::make_unique<FieldStage> (*this), 662, 394, 224);
    ed->pill ("mono", "Mono");
    ed->pill ("swap", "Swap");
    ed->pill ("phaseL", juce::String::fromUTF8 ("\xc3\x98 L"));
    ed->pill ("phaseR", juce::String::fromUTF8 ("\xc3\x98 R"));
    ed->dial ("gain", "Gain", false, 0, true, true);
    ed->dial ("pan", "Pan", false, 0, false, true);
    ed->dial ("width", "Width");
    ed->finish();
    return ed;
}

//==============================================================================
class Tuner final : public Processor
{
public:
    static Params params()
    {
        Params p;
        p.choice ("mode", "Mode", { "Chromatic", "Guitar", "Bass" }, 1);
        p.real ("a4", "A4", 430, 450, 440, Fmt::a4);
        p.toggle ("mute", "Mute", true);
        p.toggle ("ref", "Ref tone", false);
        return p;
    }
    Tuner() : Processor (tunerInfo, params()) {}
    SampleFifo fifo { 8192 };
    std::atomic<float> refHz { 110.0f };
    obs::dsp::Smoothed muteS, refS;
    double refPhase = 0;
    float acc = 0;
    int accN = 0;
    std::vector<float> dec = std::vector<float> (4096);
    void prepare (double s, int) override { muteS.prepare (s, 15); refS.prepare (s, 30); muteS.reset (getBool ("mute") ? 0.0f : 1.0f); refS.reset (0); }
    void processStereo (float* l, float* r, int n) override
    {
        // a quarter of the sample rate is plenty for pitch: average groups of 4 samples
        int m = 0;
        for (int i = 0; i < n; ++i)
        {
            acc += 0.5f * (l[i] + r[i]);
            if (++accN == 4) { if (m < (int) dec.size()) dec[(size_t) m++] = acc * 0.25f; acc = 0; accN = 0; }
        }
        if (m > 0) fifo.push (dec.data(), nullptr, m);
        muteS.set (getBool ("mute") ? 0.0f : 1.0f);
        refS.set (getBool ("ref") ? 0.125f : 0.0f);
        const double inc = refHz.load() / sr;
        for (int i = 0; i < n; ++i)
        {
            const float g = muteS.next(), rg = refS.next();
            float t = 0;
            if (rg > 1e-5f) { t = rg * (float) std::sin (juce::MathConstants<double>::twoPi * refPhase); refPhase += inc; if (refPhase >= 1) refPhase -= 1; }
            l[i] = l[i] * g + t;
            r[i] = r[i] * g + t;
        }
    }
    juce::AudioProcessorEditor* makeEditor() override;
};

class TunerStage : public Stage
{
public:
    explicit TunerStage (Tuner& t) : tn (t) {}
    Tuner& tn;
    std::vector<float> buf = std::vector<float> (2048, 0.0f), tmp = std::vector<float> (4096);
    float cents = 0, hz = 0, shown = 0, rot = 0, candidate = 0;
    int midi = -1, quiet = 0, candidateCount = 0;
    juce::String noteName, octave, stringText;
    void tick (double dt) override
    {
        const int n = tn.fifo.pull (tmp.data(), nullptr, 2048);
        if (n > 0)
        {
            std::memmove (buf.data(), buf.data() + n, sizeof (float) * (size_t) (2048 - n));
            std::memcpy (buf.data() + (2048 - n), tmp.data(), sizeof (float) * (size_t) n);
        }
        const float f = obs::dsp::detectPitch (buf.data(), 2048, tn.sampleRateNow() / 4.0, 25.0f, 1400.0f);
        const float a4 = tn.get ("a4");
        const int mode = tn.getChoice ("mode");
        // a new note must hold for a few readings (a pick attack can fool any detector for a moment)
        bool accept = false;
        if (f > 0)
        {
            quiet = 0;
            if (hz > 0 && std::abs (1200.0f * std::log2 (f / hz)) < 60) { accept = true; candidateCount = 0; }
            else
            {
                candidateCount = candidate > 0 && std::abs (1200.0f * std::log2 (f / candidate)) < 40 ? candidateCount + 1 : 1;
                candidate = f;
                if (candidateCount >= 3 || hz <= 0) { accept = candidateCount >= 3 || hz <= 0; hz = 0; }
            }
        }
        if (accept)
        {
            hz = hz > 0 ? hz + 0.4f * (f - hz) : f;
            const float m = 69.0f + 12.0f * std::log2 (hz / a4);
            int target = juce::roundToInt (m);
            static const int guitar[] = { 40, 45, 50, 55, 59, 64 }, bass[] = { 28, 33, 38, 43 };
            stringText = mode == 0 ? "chromatic" : "";
            if (mode > 0)
            {
                const int* s = mode == 1 ? guitar : bass;
                const int count = mode == 1 ? 6 : 4;
                int best = 0;
                for (int i = 1; i < count; ++i) if (std::abs (m - s[i]) < std::abs (m - s[best])) best = i;
                target = s[best];
                stringText = "string " + juce::String (count - best);
            }
            midi = target;
            cents = juce::jlimit (-50.0f, 50.0f, (m - target) * 100.0f);
            tn.refHz.store (a4 * std::pow (2.0f, (target - 69) / 12.0f));
        }
        else if (f <= 0 && ++quiet > 20) { midi = -1; hz = 0; }
        static const char* names[] = { "C", "C\xe2\x99\xaf", "D", "D\xe2\x99\xaf", "E", "F", "F\xe2\x99\xaf", "G", "G\xe2\x99\xaf", "A", "A\xe2\x99\xaf", "B" };
        noteName = midi >= 0 ? juce::String::fromUTF8 (names[midi % 12]) : juce::String ("-");
        octave = midi >= 0 ? juce::String (midi / 12 - 1) : juce::String();
        shown += (cents - shown) * 0.35f;
        rot += (midi >= 0 ? shown : 0.0f) * (float) dt * 0.12f;
    }
    void paintStage (juce::Graphics& g) override
    {
        const bool live = midi >= 0, inTune = live && std::abs (shown) < 3.0f;
        const auto ink = inTune ? C::blue : C::white;
        const float W = (float) getWidth(), cx = W * 0.5f;
        g.setColour (live ? ink : C::grey4);
        g.setFont (inter (76.0f, 600));
        const int nw = juce::GlyphArrangement::getStringWidthInt (inter (76.0f, 600), noteName);
        g.drawText (noteName, juce::Rectangle<float> (cx - nw * 0.5f - 10, 14, (float) nw + 20, 84), juce::Justification::centred);
        g.setColour (C::dim); g.setFont (inter (22.0f, 600));
        g.drawText (octave, juce::Rectangle<float> (cx + nw * 0.5f + 6, 52, 40, 30), juce::Justification::left);
        g.setFont (mono (12.0f));
        const juce::String line = live ? juce::String (hz, 2) + " Hz   " + (shown >= 0 ? "+" : juce::String::fromUTF8 ("\xe2\x88\x92")) + juce::String (std::abs (shown), 1) + " ct   " + stringText : juce::String ("play a note");
        g.setColour (live ? C::dim : C::faint);
        g.drawText (line, juce::Rectangle<float> (0, 104, W, 16), juce::Justification::centred);
        // two strobe drums: they stand still when you're in tune
        const float R = W * 0.4f, e = 10.0f;
        auto drum = [&] (float top, float h, int N, float speed)
        {
            juce::Path stripes;
            const float half = juce::MathConstants<float>::pi / N * 0.55f;
            for (int i = 0; i < N; ++i)
            {
                const float th = (float) i / N * juce::MathConstants<float>::twoPi + rot * speed;
                float a = std::atan2 (std::sin (th - half), std::cos (th - half)), b = std::atan2 (std::sin (th + half), std::cos (th + half));
                if (std::cos (a) <= 0 && std::cos (b) <= 0) continue;
                a = juce::jlimit (-juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, a);
                b = juce::jlimit (-juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, b);
                if (b <= a) continue;
                const float x1 = cx + R * std::sin (a), x2 = cx + R * std::sin (b), y1 = top - e * std::cos (a), y2 = top - e * std::cos (b);
                stripes.startNewSubPath (x1, y1); stripes.lineTo (x2, y2); stripes.lineTo (x2, y2 + h); stripes.lineTo (x1, y1 + h); stripes.closeSubPath();
            }
            g.setColour (live ? (inTune ? C::blue : C::soft) : C::grey4);
            g.fillPath (stripes);
            juce::Path edge;
            for (float y : { top, top + h })
                for (int i = 0; i <= 40; ++i)
                {
                    const float th = -juce::MathConstants<float>::halfPi + juce::MathConstants<float>::pi * i / 40.0f;
                    const juce::Point<float> q (cx + R * std::sin (th), y - e * std::cos (th));
                    if (i == 0) edge.startNewSubPath (q); else edge.lineTo (q);
                }
            g.setColour (C::grey4); g.strokePath (edge, juce::PathStrokeType (1.2f));
        };
        juce::Path back;
        back.addRectangle (cx - R, 140, 2 * R, 112);
        g.setColour (juce::Colour (0xff1d1e20)); g.fillPath (back);
        drum (150, 40, 36, 2.0f);
        drum (196, 52, 18, 1.0f);
        juce::ColourGradient shade (juce::Colours::black.withAlpha (0.55f), cx - R, 0, juce::Colours::transparentBlack, cx - R * 0.55f, 0, false);
        g.setGradientFill (shade); g.fillRect (cx - R, 136.0f, R * 0.45f, 120.0f);
        juce::ColourGradient shade2 (juce::Colours::black.withAlpha (0.55f), cx + R, 0, juce::Colours::transparentBlack, cx + R * 0.55f, 0, false);
        g.setGradientFill (shade2); g.fillRect (cx + R * 0.55f, 136.0f, R * 0.45f, 120.0f);
        // the cents scale
        const float x0 = 40, x1 = W - 40, cy = 312;
        auto X = [&] (float c) { return x0 + (c + 50) / 100.0f * (x1 - x0); };
        g.setColour (C::blue.withAlpha (inTune ? 0.25f : 0.08f));
        g.fillRect (juce::Rectangle<float> (X (-3), cy - 16, X (3) - X (-3), 32));
        for (int k = -50; k <= 50; k += 5)
        {
            const bool big = k % 25 == 0;
            const float hh = big ? 12.0f : k % 10 == 0 ? 8.0f : 5.0f;
            g.setColour (big ? C::mute : juce::Colour (0xff4a4d52));
            g.drawLine (X ((float) k), cy - hh, X ((float) k), cy + hh, big ? 1.6f : 1.2f);
        }
        if (live)
        {
            g.setColour (ink);
            g.drawLine (X (shown), cy - 18, X (shown), cy + 18, 3.0f);
        }
        g.setColour (C::faint); g.setFont (inter (15.0f));
        g.drawText (juce::String::fromUTF8 ("\xe2\x99\xad"), juce::Rectangle<float> (14, cy - 10, 20, 20), juce::Justification::centred);
        g.drawText (juce::String::fromUTF8 ("\xe2\x99\xaf"), juce::Rectangle<float> (W - 34, cy - 10, 20, 20), juce::Justification::centred);
    }
};

juce::AudioProcessorEditor* Tuner::makeEditor()
{
    auto* ed = new Editor (*this, std::make_unique<TunerStage> (*this), 450, 514, 344);
    ed->seg ("mode");
    ed->dial ("a4", "A4", false, 0, true);
    ed->pill ("mute", "Mute", true);
    ed->pill ("ref", "Ref tone", true);
    ed->finish();
    return ed;
}
} // namespace

std::unique_ptr<Processor> makeUtility() { return std::make_unique<Utility>(); }
std::unique_ptr<Processor> makeTuner()   { return std::make_unique<Tuner>(); }
} // namespace Stock
