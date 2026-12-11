// Compressor, Limiter, Gate
#include "Plugins.h"
#include "../dsp/Dynamics.h"

namespace Stock
{
using namespace UI;

namespace
{
// gain reduction, in the header: a bar growing from the right, and the number
class GrMeter : public juce::Component, private juce::Timer
{
public:
    GrMeter (Processor& p, float maxDb) : proc (p), range (maxDb) { setSize (164, 26); startTimerHz (30); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (C::field); g.fillRoundedRectangle (r, 6.0f);
        g.setColour (C::line); g.drawRoundedRectangle (r, 6.0f, 1.0f);
        auto in = r.reduced (8.0f, 0.0f);
        g.setFont (mono (10.0f, 600));
        g.setColour (C::faint);
        g.drawText ("GR", in.removeFromLeft (18.0f), juce::Justification::centredLeft, false);
        g.setColour (shown > 0.05f ? C::blue : C::faint);
        g.setFont (mono (11.0f, 500));
        g.drawText (shown > 0.05f ? juce::String::fromUTF8 ("\xe2\x88\x92") + juce::String (shown, 1) : juce::String ("0.0"), in.removeFromRight (36.0f), juce::Justification::centredRight, false);
        auto bar = in.reduced (6.0f, 0.0f).withSizeKeepingCentre (in.getWidth() - 12.0f, 6.0f);
        g.setColour (C::grey3); g.fillRoundedRectangle (bar, 3.0f);
        const float w = juce::jlimit (0.0f, 1.0f, shown / range) * bar.getWidth();
        g.setColour (C::blue); g.fillRoundedRectangle (bar.withLeft (bar.getRight() - w), 3.0f);
    }
private:
    Processor& proc;
    float range, shown = 0;
    void timerCallback() override
    {
        const float gr = proc.grPeak.take();
        shown = juce::jmax (gr, shown - 0.7f);
        repaint();
    }
};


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
    void resetState() override { eng.reset(); }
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
    void prepare (double s, int) override { apply(); eng.prepare (s); setLatencySamples (eng.latencySamples()); }
    void apply() { eng.setGainDb (get ("gain")); eng.setCeilingDb (get ("ceiling")); eng.setRelease (get ("rel")); eng.setTruePeak (getBool ("tp")); }
    void resetState() override { eng.reset(); }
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
    void resetState() override { eng.reset(); }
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
    auto* ed = new Editor (*this, nullptr, 662, Editor::compactHeight, 0);
    ed->addHeader (ed->keep (std::make_unique<GrMeter> (*this, 24.0f)));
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
    auto* ed = new Editor (*this, nullptr, 540, Editor::compactHeight, 0);
    ed->addHeader (ed->keep (std::make_unique<GrMeter> (*this, 12.0f)));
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
    auto* ed = new Editor (*this, nullptr, 600, Editor::compactHeight, 0);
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
