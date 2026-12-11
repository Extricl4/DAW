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
    obs::dsp::Utility::Params cur() const
    {
        obs::dsp::Utility::Params p;
        p.gainDb = get ("gain"); p.pan = get ("pan"); p.width = get ("width");
        p.mono = getBool ("mono"); p.swap = getBool ("swap"); p.phaseL = getBool ("phaseL"); p.phaseR = getBool ("phaseR");
        return p;
    }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); }
    juce::AudioProcessorEditor* makeEditor() override;
};

juce::AudioProcessorEditor* Utility::makeEditor()
{
    auto* ed = new Editor (*this, nullptr, 560, Editor::compactHeight, 0);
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
    int accN = 0;
    std::vector<float> dec = std::vector<float> (4096);
    obs::dsp::Svf aa[2];
    void prepare (double s, int) override
    {
        muteS.prepare (s, 15); refS.prepare (s, 30); muteS.reset (getBool ("mute") ? 0.0f : 1.0f); refS.reset (0);
        aa[0].set (obs::dsp::Svf::lowPass, s, s * 0.05, 0.5412); aa[1].set (obs::dsp::Svf::lowPass, s, s * 0.05, 1.3066);
        aa[0].reset(); aa[1].reset(); accN = 0;
    }
    void processStereo (float* l, float* r, int n) override
    {
        // a quarter of the sample rate is plenty for pitch: low-pass (so no overtone folds back), then keep every 4th sample
        int m = 0;
        for (int i = 0; i < n; ++i)
        {
            const float v = aa[1].process (aa[0].process (0.5f * (l[i] + r[i])));
            if (++accN == 4) { if (m < (int) dec.size()) dec[(size_t) m++] = v; accN = 0; }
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
    float cents = 0, hz = 0, shown = 0, candidate = 0;
    int midi = -1, quiet = 0, candidateCount = 0;
    juce::String noteName, octave, stringText;
    void tick (double) override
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
    }
    void paintStage (juce::Graphics& g) override
    {
        const bool live = midi >= 0, inTune = live && std::abs (shown) < 3.0f;
        const auto ink = inTune ? C::blue : C::white;
        const float W = (float) getWidth(), cx = W * 0.5f;
        const int mode = tn.getChoice ("mode");
        // the note
        const auto big = inter (96.0f, 600);
        g.setColour (live ? ink : C::grey4);
        g.setFont (big);
        const int nw = juce::GlyphArrangement::getStringWidthInt (big, noteName);
        g.drawText (noteName, juce::Rectangle<float> (cx - nw * 0.5f - 10, 28, (float) nw + 20, 104), juce::Justification::centred);
        g.setColour (live ? C::dim : C::grey4); g.setFont (inter (22.0f, 600));
        g.drawText (octave, juce::Rectangle<float> (cx + nw * 0.5f + 4, 84, 40, 30), juce::Justification::left);
        // the cents scale: one dot, blue in tune
        const float x0 = 44, x1 = W - 44, cy = mode == 0 ? 196 : 180;
        auto X = [&] (float c) { return x0 + (c + 50) / 100.0f * (x1 - x0); };
        g.setColour (C::line2);
        g.fillRoundedRectangle (juce::Rectangle<float> (x0, cy - 1.0f, x1 - x0, 2.0f), 1.0f);
        for (int k = -50; k <= 50; k += 25)
        {
            const float hh = k == 0 ? 14.0f : 7.0f;
            g.setColour (k == 0 ? (inTune ? C::blue : C::mute) : C::grey4);
            g.fillRoundedRectangle (juce::Rectangle<float> (X ((float) k) - 1.0f, cy - hh, 2.0f, hh * 2.0f), 1.0f);
        }
        g.setColour (C::faint); g.setFont (inter (14.0f));
        g.drawText (juce::String::fromUTF8 ("\xe2\x99\xad"), juce::Rectangle<float> (x0 - 30, cy - 10, 20, 20), juce::Justification::centred);
        g.drawText (juce::String::fromUTF8 ("\xe2\x99\xaf"), juce::Rectangle<float> (x1 + 10, cy - 10, 20, 20), juce::Justification::centred);
        if (live)
        {
            const float x = X (shown);
            g.setColour ((inTune ? C::blue : C::soft).withAlpha (0.35f));
            g.fillRoundedRectangle (juce::Rectangle<float> (juce::jmin (x, X (0)), cy - 2.0f, std::abs (x - X (0)), 4.0f), 2.0f);
            if (inTune) { g.setColour (C::blue.withAlpha (0.18f)); g.fillEllipse (x - 16, cy - 16, 32, 32); }
            g.setColour (ink);
            g.fillEllipse (x - 8, cy - 8, 16, 16);
        }
        // Hz and cents
        g.setFont (mono (12.0f));
        g.setColour (live ? C::dim : C::faint);
        const juce::String line = live ? juce::String (hz, 2) + " Hz   " + (shown >= 0 ? "+" : juce::String::fromUTF8 ("\xe2\x88\x92")) + juce::String (std::abs (shown), 1) + " ct"
                                       : juce::String ("play a note");
        g.drawText (line, juce::Rectangle<float> (0, cy + 22, W, 16), juce::Justification::centred);
        // the strings (guitar / bass)
        if (mode > 0)
        {
            static const char* gs[] = { "E", "A", "D", "G", "B", "E" };
            static const char* bs[] = { "E", "A", "D", "G" };
            static const int gm[] = { 40, 45, 50, 55, 59, 64 }, bm[] = { 28, 33, 38, 43 };
            const int count = mode == 1 ? 6 : 4;
            const float gap = 46.0f, y = 292.0f, startX = cx - gap * (count - 1) * 0.5f;
            for (int i = 0; i < count; ++i)
            {
                const int m = mode == 1 ? gm[i] : bm[i];
                const bool on = live && midi == m;
                const juce::Point<float> c (startX + gap * i, y);
                g.setColour (on ? (inTune ? C::blue : C::white) : C::grey3);
                g.drawEllipse (c.x - 15, c.y - 15, 30, 30, on ? 2.0f : 1.2f);
                g.setColour (on ? (inTune ? C::blue : C::white) : C::faint);
                g.setFont (inter (13.0f, 600));
                g.drawText (mode == 1 ? gs[i] : bs[i], juce::Rectangle<float> (c.x - 15, c.y - 15, 30, 30), juce::Justification::centred);
            }
        }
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
