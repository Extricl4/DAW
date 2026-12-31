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
    void resetState() override { aa[0].reset(); aa[1].reset(); accN = 0; }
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
    obs::dsp::NoteTracker tr;
    float hz = 0, shown = 0;
    int midi = -1;
    juce::String noteName, octave;
    void tick (double) override
    {
        const int n = tn.fifo.pull (tmp.data(), nullptr, 2048);
        if (n > 0)
        {
            std::memmove (buf.data(), buf.data() + n, sizeof (float) * (size_t) (2048 - n));
            std::memcpy (buf.data() + (2048 - n), tmp.data(), sizeof (float) * (size_t) n);
        }
        const float f = obs::dsp::detectPitch (buf.data(), 2048, tn.sampleRateNow() / 4.0, 25.0f, 1400.0f);
        tr.update (f, tn.get ("a4"), tn.getChoice ("mode"));
        if (tr.midi >= 0) tn.refHz.store (tr.refHz);
        midi = tr.midi; hz = tr.hz; shown = tr.shown;
        static const char* names[] = { "C", "C\xe2\x99\xaf", "D", "D\xe2\x99\xaf", "E", "F", "F\xe2\x99\xaf", "G", "G\xe2\x99\xaf", "A", "A\xe2\x99\xaf", "B" };
        noteName = midi >= 0 ? juce::String::fromUTF8 (names[midi % 12]) : juce::String ("-");
        octave = midi >= 0 ? juce::String (midi / 12 - 1) : juce::String();
    }
    // simple on purpose: the note, one straight bar with a needle, and Hz / cents (the needle and cents turn blue in tune)
    void paintStage (juce::Graphics& g) override
    {
        const bool live = midi >= 0, inTune = live && std::abs (shown) < 3.0f;
        const float W = (float) getWidth(), cx = W * 0.5f;
        // the note and its octave
        const auto big = inter (76.0f, 600), small = inter (22.0f, 600);
        const juce::String name = live ? noteName : juce::String::fromUTF8 ("\xe2\x80\x93");
        const int nw = juce::GlyphArrangement::getStringWidthInt (big, name);
        const float left = cx - (nw + 4.0f + 18.0f) * 0.5f;
        g.setColour (live ? C::white : C::grey4);
        g.setFont (big);
        g.drawText (name, juce::Rectangle<float> (left, 22, (float) nw + 4, 80), juce::Justification::centredLeft, false);
        if (live)
        {
            g.setColour (C::mute); g.setFont (small);
            g.drawText (octave, juce::Rectangle<float> (left + nw + 4, 62, 30, 30), juce::Justification::centredLeft, false);
        }
        // the bar: -50 to +50 cents
        const float x0 = 44, x1 = W - 44, cy = 142;
        auto X = [&] (float c) { return x0 + (juce::jlimit (-50.0f, 50.0f, c) + 50.0f) / 100.0f * (x1 - x0); };
        g.setColour (C::line);
        g.fillRoundedRectangle (juce::Rectangle<float> (x0, cy - 1.5f, x1 - x0, 3.0f), 1.5f);
        g.setColour (C::grey4);
        for (int k : { -50, -25, 25, 50 })
        {
            const float hh = std::abs (k) == 50 ? 6.0f : 4.0f;
            g.fillRect (juce::Rectangle<float> (X ((float) k) - 0.75f, cy - hh, 1.5f, hh * 2.0f));
        }
        g.setColour (C::grey5);
        g.fillRect (juce::Rectangle<float> (X (0) - 1.0f, cy - 12.0f, 2.0f, 24.0f));
        g.setColour (C::faint); g.setFont (inter (13.0f));
        g.drawText (juce::String::fromUTF8 ("\xe2\x99\xad"), juce::Rectangle<float> (x0 - 32, cy - 10, 20, 20), juce::Justification::centred);
        g.drawText (juce::String::fromUTF8 ("\xe2\x99\xaf"), juce::Rectangle<float> (x1 + 12, cy - 10, 20, 20), juce::Justification::centred);
        const auto ink = ! live ? C::grey4 : inTune ? C::blue : C::white;
        const float x = live ? X (shown) : X (0);
        if (live)
        {
            g.setColour (ink.withAlpha (0.45f));
            g.fillRoundedRectangle (juce::Rectangle<float> (juce::jmin (x, X (0)), cy - 1.5f, std::abs (x - X (0)), 3.0f), 1.5f);
        }
        g.setColour (ink);
        g.fillRoundedRectangle (juce::Rectangle<float> (x - 2.0f, cy - 13.0f, 4.0f, 26.0f), 2.0f);
        // Hz and cents
        const auto f = mono (12.0f, 500);
        const juce::String hzText = live ? juce::String (hz, 2) + " Hz" : juce::String::fromUTF8 ("\xe2\x80\x93 Hz");
        const juce::String ctText = live ? (shown >= 0 ? "+" : juce::String::fromUTF8 ("\xe2\x88\x92")) + juce::String (std::abs (shown), 1) + " ct"
                                         : juce::String::fromUTF8 ("\xe2\x80\x93 ct");
        const float w1 = (float) juce::GlyphArrangement::getStringWidthInt (f, hzText), w2 = (float) juce::GlyphArrangement::getStringWidthInt (f, ctText);
        const float tx = cx - (w1 + 22.0f + w2) * 0.5f;
        g.setFont (f);
        g.setColour (C::dim);
        g.drawText (hzText, juce::Rectangle<float> (tx, 166, w1 + 2, 16), juce::Justification::centredLeft, false);
        g.setColour (inTune ? C::blue : C::soft);
        g.drawText (ctText, juce::Rectangle<float> (tx + w1 + 22.0f, 166, w2 + 2, 16), juce::Justification::centredLeft, false);
    }
};

juce::AudioProcessorEditor* Tuner::makeEditor()
{
    auto* ed = new Editor (*this, std::make_unique<TunerStage> (*this), 450, 366, 196);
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
