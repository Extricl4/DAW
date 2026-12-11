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

// the curve, its draggable bands and (behind them) the spectrum flowing back in 3D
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
    std::vector<float> freqs, wf, smooth, fftIn;
    std::deque<std::vector<float>> frames;
    juce::dsp::FFT fft { 12 };
    std::vector<float> l = std::vector<float> (4096), r = std::vector<float> (4096), hist = std::vector<float> (4096, 0.0f);
    const float x0 = 24, x1 = 800, yTop = 46, yBot = 318, yMid = 182, range = 18;
    int dragging = -1;

    float X (float f) const { return x0 + std::log (f / 20.0f) / std::log (1000.0f) * (x1 - x0); }
    float Y (float g) const { return yMid - juce::jlimit (-range * 1.5f, range * 1.5f, g) / range * (yMid - yTop); }
    juce::Point<float> D (float x, float y, float t) const { return { x + (640 - x) * t, y + (-160 - y) * t }; }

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
        if (! eq.analyzer.load()) { frames.clear(); return; }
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
            ys.push_back (yBot - (juce::jlimit (-100.0f, -12.0f, smooth[k]) + 100.0f) / 88.0f * (yBot - yTop) * 0.85f);
        }
        frames.push_front (ys);
        while (frames.size() > 12) frames.pop_back();
    }

    void paintStage (juce::Graphics& g) override
    {
        auto d = display();
        // the 3D box and the spectrum flowing back
        const float tb = 0.31f;
        juce::Path box;
        box.startNewSubPath (x0, yBot); box.lineTo (D (x0, yBot, tb)); box.lineTo (D (x1, yBot, tb)); box.lineTo (x1, yBot);
        box.startNewSubPath (D (x0, yBot, tb)); box.lineTo (D (x0, yTop, tb)); box.startNewSubPath (x0, yTop); box.lineTo (D (x0, yTop, tb));
        g.setColour (juce::Colour (0xff26282b)); g.strokePath (box, juce::PathStrokeType (1.0f));
        juce::Path far, mid, near;
        for (size_t j = 1; j < frames.size(); ++j)
        {
            juce::Path p;
            for (size_t i = 0; i < wf.size(); ++i)
            {
                const auto q = D (X (wf[i]), frames[j][i], (float) j * 0.022f);
                if (i == 0) p.startNewSubPath (q); else p.lineTo (q);
            }
            (j <= 4 ? near : j <= 9 ? mid : far).addPath (p);
        }
        {
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (juce::Rectangle<int> (0, 8, (int) x1 + 40, (int) yBot - 8));
            g.setColour (juce::Colour (0xff222427)); g.strokePath (far, juce::PathStrokeType (1.0f));
            g.setColour (juce::Colour (0xff292b2f)); g.strokePath (mid, juce::PathStrokeType (1.1f));
            g.setColour (juce::Colour (0xff31343a)); g.strokePath (near, juce::PathStrokeType (1.2f));
        }
        if (! frames.empty())
        {
            juce::Path spec;
            spec.startNewSubPath (x0, yBot);
            for (size_t i = 0; i < wf.size(); ++i) spec.lineTo (X (wf[i]), frames[0][i]);
            spec.lineTo (x1, yBot); spec.closeSubPath();
            g.setColour (juce::Colour (0xd92a2c30)); g.fillPath (spec);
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
        gn.setVisible (! cut);
        slopeCell.setVisible (cut);
        slope.rebind (param (bandId (b, "slope").toRawUTF8()));
        active.rebind (param (bandId (b, "on").toRawUTF8()));
        ed->resized();
        picker.repaint();
    };
    stage->onSelect = bind;
    picker.onSelect = bind;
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
    void processStereo (float* l, float* r, int n) override
    {
        eng.set (cur());
        float* ch[2] = { l, r };
        eng.process (ch, 2, n);
        cutNow.store (eng.currentCutoff());
    }
    juce::AudioProcessorEditor* makeEditor() override;
};

class FilterStage : public Stage
{
public:
    explicit FilterStage (Filter& f) : fl (f) { for (int i = 0; i < 200; ++i) freqs.push_back (20.0f * std::pow (1000.0f, (float) i / 199.0f)); }
    Filter& fl;
    std::vector<float> freqs;
    std::deque<std::vector<float>> frames;
    const float x0 = 30, x1 = 560, yTop = 50, yBot = 196;
    bool drag = false;
    float X (float f) const { return x0 + std::log (f / 20.0f) / std::log (1000.0f) * (x1 - x0); }
    float Y (float d) const { return yTop + (24.0f - juce::jlimit (-36.0f, 24.0f, d)) / 60.0f * (yBot - yTop); }
    juce::Point<float> D (float x, float y, float t) const { return { x + (470 - x) * t, y + (-110 - y) * t }; }
    std::vector<float> curve (float cutoff)
    {
        const int type = fl.getChoice ("type"), stages = fl.getChoice ("slope") == 1 ? 2 : 1;
        const float mix = fl.get ("mix");
        obs::dsp::Svf s;
        s.set (type == 0 ? obs::dsp::Svf::lowPass : type == 1 ? obs::dsp::Svf::highPass : type == 2 ? obs::dsp::Svf::bandPass : obs::dsp::Svf::notch,
               fl.sampleRateNow(), cutoff, obs::dsp::MultiFilter::qFor (fl.get ("reso"), stages == 2 ? 24 : 12));
        std::vector<float> ys;
        for (auto f : freqs)
        {
            const double m = std::pow (std::abs (s.response (f, fl.sampleRateNow())), (double) stages) * mix + (1 - mix);
            ys.push_back (Y ((float) (20 * std::log10 (std::max (m, 1e-6)))));
        }
        return ys;
    }
    void tick (double) override { frames.push_front (curve (fl.cutNow.load())); while (frames.size() > 17) frames.pop_back(); }
    void paintStage (juce::Graphics& g) override
    {
        auto Xi = [this] (size_t i) { return x0 + (float) i / 199.0f * (x1 - x0); };
        juce::Path box;
        box.startNewSubPath (x0, yBot); box.lineTo (D (x0, yBot, 0.4f)); box.lineTo (D (x1, yBot, 0.4f)); box.lineTo (x1, yBot); box.closeSubPath();
        g.setColour (juce::Colour (0xff26282b)); g.strokePath (box, juce::PathStrokeType (1.0f));
        juce::Path far, mid, near;
        for (size_t j = 1; j < frames.size(); ++j)
        {
            juce::Path p;
            for (size_t i = 0; i < frames[j].size(); ++i) { const auto q = D (Xi (i), frames[j][i], (float) j * 0.024f); if (i == 0) p.startNewSubPath (q); else p.lineTo (q); }
            (j <= 4 ? near : j <= 9 ? mid : far).addPath (p);
        }
        g.setColour (juce::Colour (0xff2a2c30)); g.strokePath (far, juce::PathStrokeType (1.2f));
        g.setColour (juce::Colour (0xff3a3d42)); g.strokePath (mid, juce::PathStrokeType (1.2f));
        g.setColour (C::grey5); g.strokePath (near, juce::PathStrokeType (1.3f));
        g.setColour (C::grid);
        g.drawHorizontalLine ((int) Y (0), x0, x1);
        for (float f : { 100.0f, 1000.0f, 10000.0f }) g.drawVerticalLine ((int) X (f), yTop, yBot);
        if (! frames.empty())
        {
            juce::Path line, area;
            area.startNewSubPath (x0, yBot);
            for (size_t i = 0; i < frames[0].size(); ++i) { if (i == 0) line.startNewSubPath (Xi (0), frames[0][0]); else line.lineTo (Xi (i), frames[0][i]); area.lineTo (Xi (i), frames[0][i]); }
            area.lineTo (x1, yBot); area.closeSubPath();
            g.setColour (C::blue.withAlpha (0.12f)); g.fillPath (area);
            g.setColour (C::white); g.strokePath (line, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setColour (C::faint); g.setFont (mono (10.0f));
        for (auto [f, t] : { std::pair<float, const char*> { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } })
            g.drawText (t, juce::Rectangle<float> (X (f) - 8, 202, 40, 12), juce::Justification::left);
        const auto n = node();
        g.setColour (juce::Colours::black.withAlpha (0.5f)); g.fillEllipse (n.x - 11, n.y - 7, 22, 22);
        g.setColour (C::blue); g.fillEllipse (n.x - 11, n.y - 11, 22, 22);
        g.setColour (C::stage); g.drawEllipse (n.x - 9, n.y - 9, 18, 18, 2.0f);
        readout (g, getLocalBounds().toFloat(), formatValue (Fmt::hz, fl.cutNow.load()), "CUTOFF", true, C::blue);
    }
    juce::Point<float> node() { return { X (fl.cutNow.load()), Y (-3.0f + 27.0f * fl.get ("reso")) }; }
    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = node().getDistanceFrom (e.position) < 16;
        if (drag) { fl.param ("cutoff")->beginChangeGesture(); fl.param ("reso")->beginChangeGesture(); }
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! drag) return;
        auto* c = fl.param ("cutoff"); auto* r = fl.param ("reso");
        c->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, (e.position.x - x0) / (x1 - x0)));
        const float d = 24.0f - (e.position.y - yTop) / (yBot - yTop) * 60.0f;
        r->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, (d + 3.0f) / 27.0f));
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
    auto* ed = new Editor (*this, std::make_unique<FilterStage> (*this), 662, 394, 224);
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
        p.real ("out", "Output", -24, 6, -4, Fmt::gain);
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
    void prepare (double s, int maxBlock) override
    {
        os = std::make_unique<juce::dsp::Oversampling<float>> (2, 2, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        os->initProcessing ((size_t) maxBlock);
        lat = juce::roundToInt (os->getLatencyInSamples());
        setLatencySamples (lat);
        for (auto& d : dryDelay) d.prepare (lat + 4);
        dry.setSize (2, maxBlock);
        eng.set (cur());
        eng.prepare (s, s * 4);
    }
    void processStereo (float* l, float* r, int n) override
    {
        eng.set (cur());
        if (dry.getNumSamples() < n) dry.setSize (2, n);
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

// waves going from clean (back) to driven (front), and the harmonics as 3D bars
class SatStage : public Stage
{
public:
    explicit SatStage (Saturation& s) : sat (s) {}
    Saturation& sat;
    void paintStage (juce::Graphics& g) override
    {
        Persp P; P.hw = 260; P.h = 140;
        P.floor (g);
        const int mode = sat.getChoice ("mode");
        const float drive = sat.get ("drive"), mix = sat.get ("mix"), og = obs::dsp::dbToGain (sat.get ("out"));
        const juce::Colour cols[4] = { C::grey3, C::grey4, C::faint, C::white };
        for (int j = 0; j <= 7; ++j)
        {
            const float z = 0.86f - j * 0.11f, k = obs::dsp::dbToGain (drive * j / 7.0f), mk = obs::dsp::Saturation::makeup (mode, k);
            juce::Path p;
            for (int i = 0; i <= 80; ++i)
            {
                const float x = 0.9f * std::sin (i / 80.0f * 4 * juce::MathConstants<float>::pi);
                float y = obs::dsp::Saturation::shape (mode, x, k) * mk;
                if (j == 7) y = (mix * y + (1 - mix) * x) * og;
                const auto q = P (-0.98f + i * (1.2f / 80), 0.42f + 0.3f * juce::jlimit (-1.3f, 1.3f, y), z);
                if (i == 0) p.startNewSubPath (q); else p.lineTo (q);
            }
            const int b = j <= 2 ? 0 : j <= 4 ? 1 : j <= 6 ? 2 : 3;
            g.setColour (cols[b]);
            g.strokePath (p, juce::PathStrokeType (j == 7 ? 2.2f : 1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        // harmonics 2-9
        const int N = 128;
        std::vector<float> sig (N);
        const float k = obs::dsp::dbToGain (drive), mk = obs::dsp::Saturation::makeup (mode, k);
        for (int i = 0; i < N; ++i) sig[(size_t) i] = obs::dsp::Saturation::shape (mode, 0.9f * std::sin (juce::MathConstants<float>::twoPi * i / N), k) * mk;
        float fund = 0, thd = 0;
        for (int h = 1; h <= 9; ++h)
        {
            double re = 0, im = 0;
            for (int i = 0; i < N; ++i) { re += sig[(size_t) i] * std::cos (juce::MathConstants<double>::twoPi * h * i / N); im += sig[(size_t) i] * std::sin (juce::MathConstants<double>::twoPi * h * i / N); }
            const float a = (float) (2 * std::sqrt (re * re + im * im) / N);
            if (h == 1) { fund = a; continue; }
            thd += a * a;
            const float hgt = juce::jmax (0.01f, (juce::jmax (-72.0f, obs::dsp::gainToDb (a)) + 72.0f) / 72.0f * 0.75f);
            const float x = 0.4f + (h - 2) * 0.075f, w = 0.045f, z = 0.18f, dz = 0.07f;
            juce::Path side, top, front;
            side.startNewSubPath (P (x, 0, z)); side.lineTo (P (x, 0, z + dz)); side.lineTo (P (x, hgt, z + dz)); side.lineTo (P (x, hgt, z)); side.closeSubPath();
            top.startNewSubPath (P (x, hgt, z)); top.lineTo (P (x + w, hgt, z)); top.lineTo (P (x + w, hgt, z + dz)); top.lineTo (P (x, hgt, z + dz)); top.closeSubPath();
            front.startNewSubPath (P (x, 0, z)); front.lineTo (P (x + w, 0, z)); front.lineTo (P (x + w, hgt, z)); front.lineTo (P (x, hgt, z)); front.closeSubPath();
            g.setColour (C::grey4); g.fillPath (side);
            g.setColour (C::white.withAlpha (0.9f)); g.fillPath (top);
            g.setColour (h % 2 ? C::dim : C::blue); g.fillPath (front);
        }
        g.setColour (C::faint); g.setFont (mono (10.0f).withExtraKerningFactor (0.1f));
        g.drawText (juce::String::fromUTF8 ("HARMONICS 2\xe2\x80\x93" "9"), juce::Rectangle<float> (392, 200, 200, 14), juce::Justification::left);
        const float pct = fund > 0 ? std::sqrt (thd) / fund * 100.0f : 0.0f;
        readout (g, getLocalBounds().toFloat(), (pct < 10 ? juce::String (pct, 1) : juce::String (juce::roundToInt (pct))) + "%", "DISTORTION", true, C::blue);
    }
};

juce::AudioProcessorEditor* Saturation::makeEditor()
{
    auto* ed = new Editor (*this, std::make_unique<SatStage> (*this), 662, 394, 224);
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
