// Compressor, Limiter, Gate
#include "Plugins.h"
#include "../dsp/Dynamics.h"
#include <deque>

namespace Stock
{
using namespace UI;

namespace
{
// The level flows back into the screen as a 3D wall; a glass plane marks the threshold (or ceiling).
class WallStage : public Stage
{
public:
    struct Sample { float in = -100, out = -100; };
    std::deque<Sample> hist;
    float lo = -60;                          // bottom of the scale (dB)
    float planeDb = -20;
    bool darkCut = false;                    // gate: what's taken away is shown dark, not blue
    float barDb = 0, barMax = 24;            // gain reduction bar on the right (barMax < 0: none)
    juce::String leftBig, leftLabel, rightBig, rightLabel;
    juce::Colour rightColour = C::blue;
    std::function<void (WallStage&)> pull;

    void tick (double) override
    {
        if (pull) pull (*this);
        while (hist.size() > 70) hist.pop_back();
    }

    void paintStage (juce::Graphics& g) override
    {
        Persp P;
        P.cx = 300; P.hw = 230; P.fy = 202; P.h = 150; P.vx = 470; P.vy = -30; P.d = 0.6f;
        P.floor (g, C::grid, -1.2f, 1.2f, 8, 6);
        auto Y = [this] (float db) { return juce::jlimit (0.0f, 1.0f, (db - lo) / -lo) * 0.95f; };
        const float yT = Y (planeDb), xw = -0.25f;
        juce::Path plane;
        plane.startNewSubPath (P (-0.95f, yT, 0)); plane.lineTo (P (0.6f, yT, 0)); plane.lineTo (P (0.6f, yT, 1)); plane.lineTo (P (-0.95f, yT, 1)); plane.closeSubPath();
        g.setColour (C::blue.withAlpha (0.06f)); g.fillPath (plane);
        g.setColour (C::blue.withAlpha (0.25f)); g.strokePath (plane, juce::PathStrokeType (1.0f));
        if (hist.size() > 1)
        {
            const auto n = hist.size();
            auto z = [] (size_t i) { return (float) i / 69.0f; };
            juce::Path wall, inEdge, outEdge, cut;
            wall.startNewSubPath (P (xw, 0, 0));
            for (size_t i = 0; i < n; ++i) wall.lineTo (P (xw, Y (hist[i].in), z (i)));
            wall.lineTo (P (xw, 0, z (n - 1)));
            wall.closeSubPath();
            for (size_t i = 0; i < n; ++i)
            {
                const auto a = P (xw, Y (hist[i].in), z (i)), b = P (xw, Y (hist[i].out), z (i));
                if (i == 0) { inEdge.startNewSubPath (a); outEdge.startNewSubPath (b); cut.startNewSubPath (a); }
                else { inEdge.lineTo (a); outEdge.lineTo (b); cut.lineTo (a); }
            }
            for (size_t i = n; i-- > 0;) cut.lineTo (P (xw, Y (hist[i].out), z (i)));
            cut.closeSubPath();
            g.setColour (juce::Colour (0xff2b2e32)); g.fillPath (wall);
            g.setColour (C::grey5); g.strokePath (inEdge, juce::PathStrokeType (1.2f));
            g.setColour (darkCut ? juce::Colour (0x8c0c0d0e) : C::blue.withAlpha (0.4f)); g.fillPath (cut);
            g.setColour (C::white); g.strokePath (outEdge, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setColour (C::blue);
        g.drawLine (juce::Line<float> (P (-0.95f, yT, 0), P (0.6f, yT, 0)), 1.6f);
        if (barMax > 0)
        {
            g.setColour (C::line2);
            g.drawLine (552, 64.5f, 596, 64.5f, 1.0f);
            g.setColour (C::blue);
            g.fillRect (juce::Rectangle<float> (552, 64, 44, juce::jmax (1.0f, juce::jlimit (0.0f, 1.0f, barDb / barMax) * 120.0f)));
        }
        auto r = getLocalBounds().toFloat();
        readout (g, r, leftBig, leftLabel, false);
        readout (g, r, rightBig, rightLabel, true, rightColour);
    }
};

juce::String dbText (float v)    { return juce::String (v, 1) + " dB"; }
juce::String grText (float gr)   { return (gr > 0.05f ? juce::String::fromUTF8 ("\xe2\x88\x92") + juce::String (gr, 1) : juce::String ("0.0")) + " dB"; }

//==============================================================================
class Compressor final : public Processor
{
public:
    static Params params()
    {
        Params p;
        p.real ("thr", "Threshold", -60, 0, -20, Fmt::db);
        p.real ("ratio", "Ratio", 1, 20, 4, Fmt::ratio, 1);
        p.real ("att", "Attack", 0.1f, 100, 10, Fmt::ms, 1);
        p.real ("rel", "Release", 10, 1000, 120, Fmt::ms, 1);
        p.real ("makeup", "Makeup", 0, 24, 0, Fmt::gain);
        p.real ("knee", "Knee", 0, 24, 6, Fmt::db);
        p.real ("mix", "Mix", 0, 1, 1, Fmt::pct);
        p.real ("sc", "SC filter", 20, 500, 20, Fmt::lowCut, 1);
        p.toggle ("auto", "Auto gain", false);
        return p;
    }
    Compressor() : Processor (compInfo, params()) {}
    obs::dsp::Compressor eng;
    obs::dsp::Compressor::Params cur() const
    {
        obs::dsp::Compressor::Params p;
        p.thr = get ("thr"); p.ratio = get ("ratio"); p.attMs = get ("att"); p.relMs = get ("rel"); p.makeup = get ("makeup");
        p.knee = get ("knee"); p.mix = get ("mix"); p.scHz = get ("sc"); p.autoGain = getBool ("auto");
        return p;
    }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void processStereo (float* l, float* r, int n) override
    {
        eng.set (cur());
        float* ch[2] = { l, r };
        eng.process (ch, 2, n);
        grPeak.push (eng.meterGr);
    }
    juce::AudioProcessorEditor* makeEditor() override;
};

class Limiter final : public Processor
{
public:
    static Params params()
    {
        Params p;
        p.real ("gain", "Gain", 0, 24, 0, Fmt::gain);
        p.real ("ceiling", "Ceiling", -12, 0, -1, Fmt::db);
        p.real ("rel", "Release", 1, 1000, 60, Fmt::ms, 1);
        p.toggle ("tp", "True peak", true);
        return p;
    }
    Limiter() : Processor (limiterInfo, params()) {}
    obs::dsp::Limiter eng;
    void prepare (double s, int) override { eng.prepare (s); setLatencySamples (eng.latencySamples()); apply(); }
    void apply() { eng.setGainDb (get ("gain")); eng.setCeilingDb (get ("ceiling")); eng.setRelease (get ("rel")); eng.setTruePeak (getBool ("tp")); }
    void processStereo (float* l, float* r, int n) override
    {
        apply();
        float* ch[2] = { l, r };
        eng.process (ch, 2, n);
        grPeak.push (eng.meterGr);
    }
    juce::AudioProcessorEditor* makeEditor() override;
};

class Gate final : public Processor
{
public:
    static Params params()
    {
        Params p;
        p.real ("thr", "Threshold", -80, 0, -45, Fmt::db);
        p.real ("range", "Range", -80, 0, -60, Fmt::range);
        p.real ("att", "Attack", 0.01f, 50, 0.5f, Fmt::ms, 1);
        p.real ("hold", "Hold", 0, 500, 30, Fmt::ms, 2);
        p.real ("rel", "Release", 5, 2000, 150, Fmt::ms, 1);
        return p;
    }
    Gate() : Processor (gateInfo, params()) {}
    obs::dsp::Gate eng;
    std::atomic<bool> isOpen { false };
    obs::dsp::Gate::Params cur() const
    {
        obs::dsp::Gate::Params p;
        p.thr = get ("thr"); p.range = get ("range"); p.attMs = get ("att"); p.holdMs = get ("hold"); p.relMs = get ("rel");
        return p;
    }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void processStereo (float* l, float* r, int n) override
    {
        eng.set (cur());
        float* ch[2] = { l, r };
        eng.process (ch, 2, n);
        isOpen.store (eng.meterOpen);
    }
    juce::AudioProcessorEditor* makeEditor() override;
};

//==============================================================================
juce::AudioProcessorEditor* Compressor::makeEditor()
{
    auto st = std::make_unique<WallStage>();
    auto* s = st.get();
    auto* ed = new Editor (*this, std::move (st), 662, 394, 224);
    s->pull = [this] (WallStage& w)
    {
        const float in = obs::dsp::gainToDb (inPeak.take()), gr = grPeak.take();
        w.hist.push_front ({ in, in - gr });
        w.planeDb = get ("thr");
        w.barDb = gr;
        w.leftBig = dbText (get ("thr")); w.leftLabel = "THRESHOLD";
        w.rightBig = grText (gr); w.rightLabel = "GAIN REDUCTION";
    };
    ed->pill ("auto", "Auto gain");
    ed->dial ("thr", "Threshold", false, 0, true);
    ed->dial ("ratio", "Ratio");
    ed->dial ("att", "Attack");
    ed->dial ("rel", "Release");
    auto& mk = ed->dial ("makeup", "Makeup");
    mk.textFn = [this] (float v) { return getBool ("auto") ? juce::String ("Auto") : formatValue (Fmt::gain, v); };
    ed->dial ("knee", "Knee", true);
    ed->dial ("mix", "Mix", true);
    ed->dial ("sc", "SC filter", true);
    ed->finish();
    return ed;
}

juce::AudioProcessorEditor* Limiter::makeEditor()
{
    auto st = std::make_unique<WallStage>();
    auto* s = st.get();
    s->lo = -36; s->barMax = 12;
    auto* ed = new Editor (*this, std::move (st), 662, 394, 224);
    s->pull = [this] (WallStage& w)
    {
        const float in = obs::dsp::gainToDb (inPeak.take()) + get ("gain"), gr = grPeak.take();
        w.hist.push_front ({ in, juce::jmin (in - gr, get ("ceiling")) });
        w.planeDb = get ("ceiling");
        w.barDb = gr;
        w.leftBig = dbText (get ("ceiling")); w.leftLabel = getBool ("tp") ? "CEILING (TRUE PEAK)" : "CEILING";
        w.rightBig = grText (gr); w.rightLabel = "GAIN REDUCTION";
    };
    ed->pill ("tp", "True peak");
    ed->dial ("gain", "Gain", false, 0, true);
    ed->dial ("ceiling", "Ceiling");
    ed->dial ("rel", "Release");
    ed->finish();
    return ed;
}

// OPEN / CLOSED, in the gate's header
class Lamp : public juce::Component, private juce::Timer
{
public:
    explicit Lamp (std::atomic<bool>& o) : open (o) { setSize (92, 26); startTimerHz (20); }
    void paint (juce::Graphics& g) override
    {
        const bool on = open.load();
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (on ? C::sel : C::field); g.fillRoundedRectangle (r, 6.0f);
        g.setColour (on ? C::selEdge : C::line); g.drawRoundedRectangle (r, 6.0f, 1.0f);
        g.setColour (on ? C::blue : C::line2); g.fillEllipse (12, 9, 8, 8);
        g.setColour (on ? C::blue : C::faint);
        g.setFont (mono (11.0f, 600));
        g.drawText (on ? "OPEN" : "CLOSED", getLocalBounds().withTrimmedLeft (26), juce::Justification::centredLeft, false);
    }
private:
    std::atomic<bool>& open;
    void timerCallback() override { repaint(); }
};

juce::AudioProcessorEditor* Gate::makeEditor()
{
    auto st = std::make_unique<WallStage>();
    auto* s = st.get();
    s->lo = -80; s->darkCut = true; s->barMax = -1; s->rightColour = C::text;
    auto* ed = new Editor (*this, std::move (st), 662, 394, 224);
    s->pull = [this] (WallStage& w)
    {
        const float in = obs::dsp::gainToDb (inPeak.take()), out = obs::dsp::gainToDb (outPeak.take());
        w.hist.push_front ({ in, out });
        w.planeDb = get ("thr");
        w.leftBig = dbText (get ("thr")); w.leftLabel = "THRESHOLD";
        w.rightBig = formatValue (Fmt::range, get ("range")); w.rightLabel = "RANGE";
    };
    ed->addHeader (ed->keep (std::make_unique<Lamp> (isOpen)));
    ed->dial ("thr", "Threshold", false, 0, true);
    ed->dial ("range", "Range");
    ed->dial ("att", "Attack");
    ed->dial ("hold", "Hold");
    ed->dial ("rel", "Release");
    ed->finish();
    return ed;
}
} // namespace

std::unique_ptr<Processor> makeCompressor() { return std::make_unique<Compressor>(); }
std::unique_ptr<Processor> makeLimiter()    { return std::make_unique<Limiter>(); }
std::unique_ptr<Processor> makeGate()       { return std::make_unique<Gate>(); }
} // namespace Stock
