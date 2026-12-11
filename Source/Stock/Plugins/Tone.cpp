// EQ, Filter, Saturation
#include "Plugins.h"
#include "../dsp/Eq.h"
#include "../dsp/Tone.h"
#include <deque>

namespace Stock
{
using namespace UI;

namespace
{
juce::String bandId (int b, const char* what) { return "b" + juce::String (b + 1) + what; }

//==============================================================================
class Eq final : public Processor
{
public:
    static Params params()
    {
        Params p;
        const int types[9] = { 0, 1, 2, 2, 2, 2, 2, 4, 5 };
        const float freqs[9] = { 30, 100, 200, 500, 1000, 2500, 5000, 10000, 18000 };
        for (int b = 0; b < 9; ++b)
        {
            const auto id = [b] (const char* w) { return bandId (b, w); };
            const juce::String name = "Band " + juce::String (b + 1) + " ";
            p.layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id ("type"), 1 }, name + "type",
                          juce::StringArray { "Low cut", "Low shelf", "Bell", "Notch", "High shelf", "High cut" }, types[b]));
            p.layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id ("freq"), 1 }, name + "freq", rangeFor (20, 20000, 1), freqs[b],
                          juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return formatValue (Fmt::hz, v); })));
            p.layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id ("gain"), 1 }, name + "gain", juce::NormalisableRange<float> (-18, 18), 0.0f,
                          juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return formatValue (Fmt::gain, v); })));
            p.layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id ("q"), 1 }, name + "Q", rangeFor (0.1f, 18, 1), 0.71f,
                          juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2); })));
            p.layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id ("slope"), 1 }, name + "slope", juce::StringArray { "12", "24", "48" }, 1));
            p.layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id ("on"), 1 }, name + "on", b != 0 && b != 8));
        }
        p.real ("out", "Output", -18, 18, 0, Fmt::gain);
        return p;
    }
    Eq() : Processor (eqInfo, params()) {}
    obs::dsp::Eq eng;
    SampleFifo fifo;
    std::atomic<bool> analyzer { true };
    float raw (const juce::String& id) const { return state.getRawParameterValue (id)->load(); }
    obs::dsp::Eq::Band band (int b) const
    {
        obs::dsp::Eq::Band x;
        x.type = juce::roundToInt (raw (bandId (b, "type"))); x.freq = raw (bandId (b, "freq")); x.gain = raw (bandId (b, "gain"));
        x.q = raw (bandId (b, "q")); x.slope = 12 << juce::roundToInt (raw (bandId (b, "slope"))); x.on = raw (bandId (b, "on")) >= 0.5f;
        return x;
    }
    void apply() { for (int b = 0; b < 9; ++b) eng.setBand (b, band (b)); eng.setOutputDb (get ("out")); }
    void prepare (double s, int) override { apply(); eng.prepare (s); }
    void resetState() override { eng.reset(); }
    void processStereo (float* l, float* r, int n) override
    {
        apply();
        float* ch[2] = { l, r };
        eng.process (ch, 2, n);
        if (analyzer.load()) fifo.push (l, r, n);
    }
    void stateRestored() override { analyzer.store ((bool) state.state.getProperty ("analyzer", true)); }
    juce::AudioProcessorEditor* makeEditor() override;
};

// the curve, its draggable bands (mouse wheel over a band: its Q) and, behind them, the spectrum
class EqStage : public Stage
{
public:
    explicit EqStage (Eq& e) : eq (e)
    {
        for (int i = 0; i < 240; ++i) freqs.push_back (20.0f * std::pow (1000.0f, (float) i / 239.0f));
        for (int i = 0; i < 120; ++i) wf.push_back (20.0f * std::pow (1000.0f, (float) i / 119.0f));
        smooth.assign (wf.size(), -90.0f);
        fftIn.resize (4096 * 2);
    }
    Eq& eq;
    int sel = 5;
    std::function<void()> onSelect;
    std::vector<float> freqs, wf, smooth, fftIn, spec, peak;
    juce::dsp::FFT fft { 12 };
    std::vector<float> l = std::vector<float> (4096), r = std::vector<float> (4096), hist = std::vector<float> (4096, 0.0f);
    const float x0 = 24, x1 = 800, yTop = 46, yBot = 318, yMid = 182, range = 18;
    int dragging = -1;

    float X (float f) const { return x0 + std::log (f / 20.0f) / std::log (1000.0f) * (x1 - x0); }
    float Y (float g) const { return yMid - juce::jlimit (-range * 1.5f, range * 1.5f, g) / range * (yMid - yTop); }

    obs::dsp::Eq display()
    {
        obs::dsp::Eq d;
        d.prepare (eq.sampleRateNow());
        for (int b = 0; b < 9; ++b) d.setBand (b, eq.band (b));
        d.setOutputDb (eq.get ("out"));
        return d;
    }

    void tick (double) override
    {
        if (! eq.analyzer.load()) { spec.clear(); peak.clear(); return; }
        const int got = eq.fifo.pull (l.data(), r.data(), 4096);
        if (got <= 0) return;
        // keep the newest 4096 samples
        std::memmove (hist.data(), hist.data() + got, sizeof (float) * (size_t) (4096 - got));
        for (int i = 0; i < got; ++i) hist[(size_t) (4096 - got + i)] = 0.5f * (l[(size_t) i] + r[(size_t) i]);
        std::fill (fftIn.begin(), fftIn.end(), 0.0f);
        for (int i = 0; i < 4096; ++i) fftIn[(size_t) i] = hist[(size_t) i] * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / 4095.0f));
        fft.performFrequencyOnlyForwardTransform (fftIn.data(), true);
        const double sr = eq.sampleRateNow();
        std::vector<float> ys;
        for (size_t k = 0; k < wf.size(); ++k)
        {
            // average over a band about 1/12 octave wide, so the picture is a smooth landscape
            const int lo = juce::jlimit (1, 2046, (int) (wf[k] / 1.03f / (float) sr * 4096.0f));
            const int hi = juce::jlimit (lo + 1, 2047, (int) (wf[k] * 1.03f / (float) sr * 4096.0f) + 1);
            double e = 0;
            for (int bin = lo; bin < hi; ++bin) e += (double) fftIn[(size_t) bin] * fftIn[(size_t) bin];
            const float m = (float) std::sqrt (e / (hi - lo)) / 1024.0f;
            const float db = obs::dsp::gainToDb (m) + 3.0f * std::log2 (wf[k] / 1000.0f);     // tilted like pink noise sounds even
            smooth[k] = db > smooth[k] ? db : smooth[k] * 0.8f + db * 0.2f;
            ys.push_back (yBot - (juce::jlimit (-96.0f, -12.0f, smooth[k]) + 96.0f) / 84.0f * (yBot - yTop) * 0.9f);
        }
        spec = std::move (ys);
        // a slow-falling outline of the loudest recent levels
        if (peak.size() != spec.size()) peak = spec;
        for (size_t k = 0; k < spec.size(); ++k) peak[k] = juce::jmin (spec[k], peak[k] + 0.9f);
    }

    void paintStage (juce::Graphics& g) override
    {
        auto d = display();
        // the spectrum: filled, with the recent peaks as a faint line over it
        if (! spec.empty())
        {
            juce::Path area, top, pk;
            area.startNewSubPath (x0, yBot);
            for (size_t i = 0; i < wf.size(); ++i)
            {
                area.lineTo (X (wf[i]), spec[i]);
                if (i == 0) { top.startNewSubPath (X (wf[i]), spec[i]); pk.startNewSubPath (X (wf[i]), peak[i]); }
                else { top.lineTo (X (wf[i]), spec[i]); pk.lineTo (X (wf[i]), peak[i]); }
            }
            area.lineTo (x1, yBot); area.closeSubPath();
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff33363b), 0, yTop, juce::Colour (0xff1d1e21), 0, yBot, false));
            g.fillPath (area);
            g.setColour (juce::Colour (0xff43464c)); g.strokePath (top, juce::PathStrokeType (1.0f));
            g.setColour (juce::Colour (0xff2c2f33)); g.strokePath (pk, juce::PathStrokeType (1.0f));
        }
        // grid
        juce::Path minor, major;
        for (int dec : { 10, 100, 1000, 10000 })
            for (int m = 1; m <= 9; ++m)
            {
                const float f = (float) (dec * m);
                if (f < 20 || f > 20000) continue;
                (m == 1 ? major : minor).startNewSubPath (X (f), yTop);
                (m == 1 ? major : minor).lineTo (X (f), yBot);
            }
        for (float gdb : { -12.0f, -6.0f, 6.0f, 12.0f }) { major.startNewSubPath (x0, Y (gdb)); major.lineTo (x1, Y (gdb)); }
        g.setColour (juce::Colour (0xff202225)); g.strokePath (minor, juce::PathStrokeType (1.0f));
        g.setColour (juce::Colour (0xff2c2e32)); g.strokePath (major, juce::PathStrokeType (1.0f));
        g.setColour (C::grey4); g.drawHorizontalLine ((int) Y (0), x0, x1);
        // the curves (inside the graph, however steep a cut is)
        {
        juce::Graphics::ScopedSaveState clipCurves (g);
        g.reduceClipRegion (juce::Rectangle<float> (x0 - 2, yTop - 40, x1 - x0 + 4, yBot - yTop + 40).toNearestInt());
        // the selected band's own shape
        if (eq.band (sel).on)
        {
            juce::Path a;
            a.startNewSubPath (X (20), Y (0));
            for (auto f : freqs) a.lineTo (X (f), Y ((float) d.bandDb (sel, f)));
            a.lineTo (X (20000), Y (0)); a.closeSubPath();
            g.setColour (C::blue.withAlpha (0.14f)); g.fillPath (a);
            g.setColour (C::blue.withAlpha (0.55f)); g.strokePath (a, juce::PathStrokeType (1.0f));
        }
        juce::Path tot;
        for (size_t i = 0; i < freqs.size(); ++i)
        {
            const float y = Y ((float) d.totalDb (freqs[i]));
            if (i == 0) tot.startNewSubPath (X (freqs[i]), y); else tot.lineTo (X (freqs[i]), y);
        }
        g.setColour (C::white); g.strokePath (tot, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        // labels
        g.setFont (mono (10.0f)); g.setColour (C::faint);
        for (auto [f, t] : { std::pair<float, const char*> { 50, "50" }, { 100, "100" }, { 200, "200" }, { 500, "500" }, { 1000, "1k" }, { 2000, "2k" }, { 5000, "5k" }, { 10000, "10k" } })
            g.drawText (t, juce::Rectangle<float> (X (f) - 20, 324, 40, 12), juce::Justification::centred);
        for (int gdb : { 12, 6, 0, -6, -12 })
            g.drawText ((gdb > 0 ? "+" : "") + juce::String (gdb), juce::Rectangle<float> (808, Y ((float) gdb) - 7, 40, 14), juce::Justification::left);
        // the band dots
        for (int b = 0; b < 9; ++b)
        {
            const auto c = nodePos (d, b);
            const bool on = eq.band (b).on, isSel = b == sel;
            g.setColour (juce::Colours::black.withAlpha (0.5f)); g.fillEllipse (c.x - 11, c.y - 8, 22, 22);
            g.setColour (isSel ? C::blue : juce::Colour (0xff2c2d30)); g.fillEllipse (c.x - 11, c.y - 11, 22, 22);
            g.setColour (isSel ? C::blue : on ? C::soft : juce::Colour (0xff6a6e74));
            if (on || isSel) g.drawEllipse (c.x - 10.25f, c.y - 10.25f, 20.5f, 20.5f, 1.5f);
            else
            {
                juce::Path ring; ring.addEllipse (c.x - 10.25f, c.y - 10.25f, 20.5f, 20.5f);
                juce::Path dashed; const float dl[] = { 3, 3 };
                juce::PathStrokeType (1.5f).createDashedStroke (dashed, ring, dl, 2);
                g.fillPath (dashed);
            }
            g.setColour (isSel ? juce::Colour (0xff17181a) : on ? C::white : C::faint);
            g.setFont (mono (10.0f, 600));
            g.drawText (juce::String (b + 1), juce::Rectangle<float> (c.x - 11, c.y - 11, 22, 22), juce::Justification::centred);
        }
    }

    bool isCut (int b) { const int t = eq.band (b).type; return t == 0 || t == 3 || t == 5; }
    juce::Point<float> nodePos (obs::dsp::Eq& d, int b)
    {
        const auto x = eq.band (b);
        const float y = isCut (b) ? Y ((float) d.bandDb (b, x.freq)) : Y (x.gain);
        return { X (x.freq), juce::jlimit (yTop - 6, yBot - 8, y) };
    }
    int hit (juce::Point<float> p)
    {
        auto d = display();
        int best = -1; float bd = 14.0f;
        for (int b = 0; b < 9; ++b) { const float dist = nodePos (d, b).getDistanceFrom (p); if (dist < bd) { bd = dist; best = b; } }
        return best;
    }
    void setParam (const juce::String& id, float v, bool begin, bool end)
    {
        auto* p = eq.state.getParameter (id);
        if (begin) p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (v));
        if (end) p->endChangeGesture();
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = hit (e.position);
        if (dragging < 0) return;
        if (sel != dragging) { sel = dragging; if (onSelect) onSelect(); }
        eq.state.getParameter (bandId (dragging, "freq"))->beginChangeGesture();
        if (! isCut (dragging)) eq.state.getParameter (bandId (dragging, "gain"))->beginChangeGesture();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging < 0) return;
        setParam (bandId (dragging, "freq"), juce::jlimit (20.0f, 20000.0f, 20.0f * std::pow (1000.0f, (e.position.x - x0) / (x1 - x0))), false, false);
        if (! isCut (dragging))
            setParam (bandId (dragging, "gain"), juce::jlimit (-range, range, std::round ((yMid - e.position.y) / (yMid - yTop) * range * 10.0f) / 10.0f), false, false);
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging < 0) return;
        eq.state.getParameter (bandId (dragging, "freq"))->endChangeGesture();
        if (! isCut (dragging)) eq.state.getParameter (bandId (dragging, "gain"))->endChangeGesture();
        dragging = -1;
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const int b = hit (e.position);
        if (b >= 0) setParam (bandId (b, "on"), eq.band (b).on ? 0.0f : 1.0f, true, true);
    }
    void mouseMove (const juce::MouseEvent& e) override { setMouseCursor (hit (e.position) >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const int b = hit (e.position);
        if (b < 0 || w.deltaY == 0) return;
        if (sel != b) { sel = b; if (onSelect) onSelect(); }
        const float q = eq.band (b).q * std::pow (2.0f, (w.deltaY > 0 ? 1.0f : -1.0f) * 0.15f);
        setParam (bandId (b, "q"), juce::jlimit (0.1f, 18.0f, q), true, true);
    }
};

// the nine band buttons and the six shapes for the selected band
class BandPicker : public juce::Component
{
public:
    BandPicker (Eq& e, EqStage& s) : eq (e), st (s) { setSize (270, 96); }
    Eq& eq;
    EqStage& st;
    std::function<void()> onSelect;
    static const char* typeIcon (int t)
    {
        static const char* icons[] = { "M3 18c3 0 4-10 8-10h10", "M3 15h5c3 0 4-6 7-6h6", "M3 15h4c3 0 3-8 5-8s2 8 5 8h4",
                                       "M3 8h6c2 0 2 10 3 10s1-10 3-10h6", "M3 9h6c3 0 4 6 7 6h5", "M3 8h10c4 0 5 10 8 10" };
        return icons[juce::jlimit (0, 5, t)];
    }
    juce::Rectangle<float> bandCell (int b) const  { return { (float) b * 30.0f, 20, 26, 26 }; }
    juce::Rectangle<float> typeCell (int t) const  { return { 2.0f + (float) t * 38.0f, 56, 36, 22 }; }
    void paint (juce::Graphics& g) override
    {
        const auto b = eq.band (st.sel);
        static const char* names[] = { "Low cut", "Low shelf", "Bell", "Notch", "High shelf", "High cut" };
        g.setColour (C::dim); g.setFont (inter (11.0f, 600));
        g.drawText ("Band " + juce::String (st.sel + 1) + juce::String::fromUTF8 (" \xc2\xb7 ") + names[juce::jlimit (0, 5, b.type)], juce::Rectangle<float> (0, 0, 270, 14), juce::Justification::left);
        for (int i = 0; i < 9; ++i)
        {
            const auto r = bandCell (i);
            const bool s = i == st.sel, on = eq.band (i).on;
            g.setColour (s ? C::blue : juce::Colour (0xff1f2022)); g.fillEllipse (r);
            g.setColour (s ? C::blue : on ? C::grey4 : C::line); g.drawEllipse (r.reduced (0.75f), 1.5f);
            g.setColour (s ? juce::Colour (0xff17181a) : on ? C::soft : juce::Colour (0xff6a6e74));
            g.setFont (mono (11.0f, 600));
            g.drawText (juce::String (i + 1), r, juce::Justification::centred);
        }
        auto box = juce::Rectangle<float> (0, 54, 232, 26);
        g.setColour (C::field); g.fillRoundedRectangle (box, 6); g.setColour (C::line); g.drawRoundedRectangle (box.reduced (0.5f), 6, 1);
        for (int t = 0; t < 6; ++t)
        {
            const auto r = typeCell (t);
            const bool s = t == b.type;
            if (s) { g.setColour (C::sel); g.fillRoundedRectangle (r, 4); }
            auto p = juce::Drawable::parseSVGPath (typeIcon (t));
            p.applyTransform (juce::AffineTransform::scale (0.75f).translated (r.getCentreX() - 9, r.getCentreY() - 9));
            g.setColour (s ? C::blue : C::dim);
            g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        for (int i = 0; i < 9; ++i)
            if (bandCell (i).contains (e.position)) { st.sel = i; if (onSelect) onSelect(); repaint(); return; }
        for (int t = 0; t < 6; ++t)
            if (typeCell (t).contains (e.position))
            {
                auto* p = eq.state.getParameter (bandId (st.sel, "type"));
                p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 ((float) t)); p->endChangeGesture();
                if (onSelect) onSelect();
                repaint();
                return;
            }
    }
};

juce::AudioProcessorEditor* Eq::makeEditor()
{
    auto st = std::make_unique<EqStage> (*this);
    auto* stage = st.get();
    auto* ed = new Editor (*this, std::move (st), 898, 514, 344);
    ed->addHeader (ed->keep (std::make_unique<Pill> ("Analyzer", [this] { return analyzer.load(); },
                                                     [this] { analyzer.store (! analyzer.load()); state.state.setProperty ("analyzer", analyzer.load(), nullptr); })));
    auto& picker = ed->keep (std::make_unique<BandPicker> (*this, *stage));
    ed->addRow (picker);
    auto& f = ed->dial (bandId (5, "freq").toRawUTF8(), "Freq", false, 0, true);
    auto& gn = ed->dial (bandId (5, "gain").toRawUTF8(), "Gain", false, 0, false, true);
    auto& slope = ed->keep (std::make_unique<Seg> (param (bandId (5, "slope").toRawUTF8()), juce::StringArray { "12", "24", "48" }, true));
    auto& slopeCell = ed->keep (std::make_unique<Captioned> ("Slope", slope));
    ed->addRow (slopeCell);
    auto& q = ed->dial (bandId (5, "q").toRawUTF8(), "Q");
    auto& active = ed->keep (std::make_unique<Pill> (param (bandId (5, "on").toRawUTF8()), "Band"));
    active.showOnOff = true; active.setSize (60, 26);
    ed->addRow (ed->keep (std::make_unique<Captioned> ("Band", active)));
    ed->dial ("out", "Output", false, 0, false, true);
    // rebinds everything to the selected band
    auto bind = [this, ed, stage, &f, &gn, &q, &slope, &slopeCell, &active, &picker]
    {
        const int b = stage->sel;
        f.setParameter (param (bandId (b, "freq").toRawUTF8()), "Freq");
        gn.setParameter (param (bandId (b, "gain").toRawUTF8()), "Gain");
        q.setParameter (param (bandId (b, "q").toRawUTF8()), "Q");
        const int t = band (b).type;
        const bool cut = t == 0 || t == 5;
        gn.setVisible (t == 1 || t == 2 || t == 4);      // (a notch or a cut has no gain)
        slopeCell.setVisible (cut);
        slope.rebind (param (bandId (b, "slope").toRawUTF8()));
        active.rebind (param (bandId (b, "on").toRawUTF8()));
        ed->resized();
        picker.repaint();
    };
    stage->onSelect = bind;
    picker.onSelect = bind;
    // the selected band's type changed some other way (automation, undo): show the right controls
    ed->ticks.push_back ([this, stage, bind, last = -1] () mutable
    {
        const int t = band (stage->sel).type * 16 + stage->sel;
        if (t != last) { last = t; bind(); }
    });
    ed->finish();
    bind();
    return ed;
}

//==============================================================================
class Filter final : public Processor
{
public:
    static Params params()
    {
        Params p;
        p.choice ("type", "Type", { "LP", "HP", "BP", "Notch" }, 0);
        p.choice ("slope", "Slope", { "12", "24" }, 1);
        p.real ("cutoff", "Cutoff", 20, 20000, 1200, Fmt::hz, 1);
        p.real ("reso", "Resonance", 0, 1, 0.3f, Fmt::pct);
        p.real ("drive", "Drive", 0, 24, 0, Fmt::gain);
        p.real ("mix", "Mix", 0, 1, 1, Fmt::pct);
        p.real ("lfoRate", "LFO rate", 0.05f, 10, 0.5f, Fmt::rate, 1);
        p.real ("lfoDepth", "LFO depth", 0, 1, 0, Fmt::pct);
        return p;
    }
    Filter() : Processor (filterInfo, params()) {}
    obs::dsp::MultiFilter eng;
    std::atomic<float> cutNow { 1200 };
    obs::dsp::MultiFilter::Params cur() const
    {
        obs::dsp::MultiFilter::Params p;
        p.type = getChoice ("type"); p.slope = getChoice ("slope") == 1 ? 24 : 12; p.cutoff = get ("cutoff"); p.reso = get ("reso");
        p.driveDb = get ("drive"); p.mix = get ("mix"); p.lfoRate = get ("lfoRate"); p.lfoDepth = get ("lfoDepth");
        return p;
    }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void resetState() override { eng.reset(); }
    void processStereo (float* l, float* r, int n) override
    {
        eng.set (cur());
        float* ch[2] = { l, r };
        eng.process (ch, 2, n);
        cutNow.store (eng.currentCutoff());
    }
    juce::AudioProcessorEditor* makeEditor() override;
};

// the filter's curve (white), the range the LFO sweeps it through (shaded), and a dot to drag: across for the
// cutoff, up and down for the resonance
class FilterStage : public Stage
{
public:
    explicit FilterStage (Filter& f) : fl (f) { for (int i = 0; i < 220; ++i) freqs.push_back (20.0f * std::pow (1000.0f, (float) i / 219.0f)); }
    Filter& fl;
    std::vector<float> freqs;
    bool drag = false;
    juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced (16.0f, 12.0f).withTrimmedBottom (14.0f).withTrimmedRight (26.0f); }
    float X (float f) const { auto r = plot(); return r.getX() + std::log (f / 20.0f) / std::log (1000.0f) * r.getWidth(); }
    float Y (float d) const { auto r = plot(); return r.getY() + (24.0f - juce::jlimit (-36.0f, 24.0f, d)) / 60.0f * r.getHeight(); }
    // the curve (dB at each of `freqs`) with the cutoff at `cutoff`
    std::vector<float> curveAt (float cutoff) const
    {
        const int type = fl.getChoice ("type"), slope = fl.getChoice ("slope") == 1 ? 24 : 12;
        const float mix = fl.get ("mix");
        const double sr = fl.sampleRateNow();
        obs::dsp::Svf s[2];
        for (int sec = 0; sec < 2; ++sec)
            s[sec].set (type == 0 ? obs::dsp::Svf::lowPass : type == 1 ? obs::dsp::Svf::highPass : type == 2 ? obs::dsp::Svf::bandPass : obs::dsp::Svf::notch,
                        sr, cutoff, obs::dsp::MultiFilter::sectionQ (type, slope, fl.get ("reso"), sec));
        std::vector<float> out (freqs.size());
        for (size_t i = 0; i < freqs.size(); ++i)
        {
            double m = std::abs (s[0].response (freqs[i], sr));
            if (slope == 24) m *= std::abs (s[1].response (freqs[i], sr));
            m = m * mix + (1 - mix);
            out[i] = (float) (20 * std::log10 (std::max (m, 1e-6)));
        }
        return out;
    }
    void paintStage (juce::Graphics& g) override
    {
        const auto r = plot();
        g.setColour (C::grid);
        for (float d : { 12.0f, -12.0f, -24.0f }) g.drawHorizontalLine ((int) Y (d), r.getX(), r.getRight());
        g.setFont (mono (9.5f));
        for (auto [f, t] : { std::pair<float, const char*> { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } })
        {
            g.setColour (C::grid); g.drawVerticalLine ((int) X (f), r.getY(), r.getBottom());
            g.setColour (C::grey5); g.drawText (t, juce::Rectangle<float> (X (f) - 20, r.getBottom() + 2, 40, 12), juce::Justification::centred, false);
        }
        for (int d : { 12, 0, -12, -24 })
            g.drawText ((d > 0 ? "+" : "") + juce::String (d), juce::Rectangle<float> (r.getRight() + 4, Y ((float) d) - 6, 26, 12), juce::Justification::centredLeft, false);
        g.setColour (C::line);
        g.drawHorizontalLine ((int) Y (0), r.getX(), r.getRight());
        // the range the LFO sweeps through
        const float base = fl.get ("cutoff"), depth = fl.get ("lfoDepth");
        if (depth > 0.001f)
        {
            // everything the curve passes through as the LFO sweeps it
            std::vector<float> hi (freqs.size(), -100.0f), lo (freqs.size(), 100.0f);
            for (int k = 0; k <= 60; ++k)
            {
                const auto cv = curveAt (juce::jlimit (20.0f, 20000.0f, base * std::exp2 (3.0f * depth * (k / 30.0f - 1.0f))));
                for (size_t i = 0; i < freqs.size(); ++i) { hi[i] = juce::jmax (hi[i], cv[i]); lo[i] = juce::jmin (lo[i], cv[i]); }
            }
            juce::Path band;
            for (size_t i = 0; i < freqs.size(); ++i) if (i == 0) band.startNewSubPath (X (freqs[i]), Y (hi[i])); else band.lineTo (X (freqs[i]), Y (hi[i]));
            for (size_t i = freqs.size(); i-- > 0;) band.lineTo (X (freqs[i]), Y (lo[i]));
            band.closeSubPath();
            g.setColour (juce::Colour (0xff25272b)); g.fillPath (band);
        }
        const float cut = fl.cutNow.load();
        const auto now = curveAt (cut);
        juce::Path line, area;
        for (size_t i = 0; i < freqs.size(); ++i)
        {
            const float x = X (freqs[i]), y = Y (now[i]);
            if (i == 0) { line.startNewSubPath (x, y); area.startNewSubPath (x, r.getBottom()); }
            else line.lineTo (x, y);
            area.lineTo (x, y);
        }
        area.lineTo (r.getRight(), r.getBottom()); area.closeSubPath();
        g.setColour (C::blue.withAlpha (0.10f)); g.fillPath (area);
        g.setColour (C::white); g.strokePath (line, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        const auto n = node();
        g.setColour (juce::Colours::black.withAlpha (0.5f)); g.fillEllipse (n.x - 10, n.y - 7, 20, 20);
        g.setColour (C::blue); g.fillEllipse (n.x - 10, n.y - 10, 20, 20);
        g.setColour (C::stage); g.drawEllipse (n.x - 8, n.y - 8, 16, 16, 2.0f);
        g.setColour (C::blue); g.setFont (mono (12.0f, 500));
        g.drawText (formatValue (Fmt::hz, cut), r.reduced (4, 2), juce::Justification::topRight, false);
    }
    juce::Point<float> node() const { return { X (fl.cutNow.load()), Y (-3.0f + 27.0f * fl.get ("reso")) }; }
    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = node().getDistanceFrom (e.position) < 16;
        if (drag) { fl.param ("cutoff")->beginChangeGesture(); fl.param ("reso")->beginChangeGesture(); }
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag) return;
        const auto r = plot();
        fl.param ("cutoff")->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, (e.position.x - r.getX()) / r.getWidth()));
        const float d = 24.0f - (e.position.y - r.getY()) / r.getHeight() * 60.0f;
        fl.param ("reso")->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, (d + 3.0f) / 27.0f));
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (drag) { fl.param ("cutoff")->endChangeGesture(); fl.param ("reso")->endChangeGesture(); }
        drag = false;
    }
    void mouseMove (const juce::MouseEvent& e) override { setMouseCursor (node().getDistanceFrom (e.position) < 16 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor); }
};

juce::AudioProcessorEditor* Filter::makeEditor()
{
    auto* ed = new Editor (*this, std::make_unique<FilterStage> (*this), 662, 316, 150);
    ed->seg ("type");
    ed->seg ("slope", { "12", "24" }, true);
    ed->dial ("cutoff", "Cutoff", false, 0, true);
    ed->dial ("reso", "Resonance");
    ed->dial ("drive", "Drive");
    ed->dial ("mix", "Mix");
    ed->dial ("lfoRate", "LFO rate", true);
    ed->dial ("lfoDepth", "LFO depth", true);
    ed->finish ("LFO");
    return ed;
}

//==============================================================================
class Saturation final : public Processor
{
public:
    static Params params()
    {
        Params p;
        p.choice ("mode", "Character", { "Tape", "Tube", "Clip" }, 0);
        p.real ("drive", "Drive", 0, 36, 12, Fmt::gain);
        p.real ("tone", "Tone", -1, 1, 0, Fmt::tilt);
        p.real ("out", "Output", -24, 6, 0, Fmt::gain);
        p.real ("mix", "Mix", 0, 1, 1, Fmt::pct);
        return p;
    }
    Saturation() : Processor (saturationInfo, params()) {}
    obs::dsp::Saturation eng;
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    std::array<obs::dsp::DelayLine, 2> dryDelay;
    juce::AudioBuffer<float> dry;
    int lat = 0;
    obs::dsp::Saturation::Params cur() const { obs::dsp::Saturation::Params p; p.mode = getChoice ("mode"); p.driveDb = get ("drive"); p.tone = get ("tone"); p.outDb = get ("out"); p.mix = get ("mix"); return p; }
    int chunk = 512;
    void prepare (double s, int maxBlock) override
    {
        chunk = juce::jmax (1, maxBlock);
        os = std::make_unique<juce::dsp::Oversampling<float>> (2, 2, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        os->initProcessing ((size_t) chunk);
        lat = juce::roundToInt (os->getLatencyInSamples());
        setLatencySamples (lat);
        for (auto& d : dryDelay) d.prepare (lat + 4);
        dry.setSize (2, chunk);
        eng.set (cur());
        eng.prepare (s, s * 4);
    }
    void resetState() override { eng.reset(); if (os != nullptr) os->reset(); for (auto& d : dryDelay) d.reset(); }
    void processStereo (float* l, float* r, int n) override
    {
        eng.set (cur());
        // (in pieces no longer than the oversampler was set up for, whatever the host sends)
        for (int done = 0; done < n; done += chunk)
            processChunk (l + done, r + done, juce::jmin (chunk, n - done));
    }
    void processChunk (float* l, float* r, int n)
    {
        float* io[2] = { l, r };
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i) { dryDelay[(size_t) c].push (io[c][i]); dry.setSample (c, i, dryDelay[(size_t) c].tap (lat)); }
        juce::dsp::AudioBlock<float> block (io, 2, (size_t) n);
        auto up = os->processSamplesUp (block);
        float* uch[2] = { up.getChannelPointer (0), up.getChannelPointer (1) };
        eng.shapeBlock (uch, 2, (int) up.getNumSamples());
        os->processSamplesDown (block);
        const float* dch[2] = { dry.getReadPointer (0), dry.getReadPointer (1) };
        eng.finish (io, dch, 2, n);
    }
    juce::AudioProcessorEditor* makeEditor() override;
};

juce::AudioProcessorEditor* Saturation::makeEditor()
{
    auto* ed = new Editor (*this, nullptr, 520, Editor::compactHeight, 0);
    ed->seg ("mode");
    ed->dial ("drive", "Drive", false, 0, true);
    ed->dial ("tone", "Tone", false, 0, false, true);
    ed->dial ("out", "Output");
    ed->dial ("mix", "Mix");
    ed->finish();
    return ed;
}
} // namespace

std::unique_ptr<Processor> makeEq()         { return std::make_unique<Eq>(); }
std::unique_ptr<Processor> makeFilter()     { return std::make_unique<Filter>(); }
std::unique_ptr<Processor> makeSaturation() { return std::make_unique<Saturation>(); }
} // namespace Stock
