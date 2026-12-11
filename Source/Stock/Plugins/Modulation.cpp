// Chorus, Flanger, Phaser, Tremolo
#include "Plugins.h"
#include "../dsp/Modulation.h"
#include <deque>

namespace Stock
{
using namespace UI;

namespace
{
class ModProcessor : public Processor
{
public:
    using Processor::Processor;
    std::atomic<double> phase { 0.0 };
};

// stage base: the last few frames of a curve, drawn going back into the screen
class Waterfall : public Stage
{
public:
    std::deque<std::vector<float>> frames;     // y positions (stage pixels), newest first
    std::vector<float> freqs;
    const float x0 = 30, x1 = 560, yTop = 50, yBot = 196;
    Waterfall() { for (int i = 0; i < 200; ++i) freqs.push_back (20.0f * std::pow (1000.0f, (float) i / 199.0f)); }
    float X (int i) const { return x0 + (float) i / 199.0f * (x1 - x0); }
    float Xf (float f) const { return x0 + std::log (f / 20.0f) / std::log (1000.0f) * (x1 - x0); }
    juce::Point<float> D (float x, float y, float t) const { return { x + (470 - x) * t, y + (-110 - y) * t }; }
    void push (std::vector<float> ys) { frames.push_front (std::move (ys)); while (frames.size() > 17) frames.pop_back(); }

    void drawWaterfall (juce::Graphics& g, float zeroY)
    {
        const float tb = 0.4f;
        juce::Path box;
        box.startNewSubPath (x0, yBot); box.lineTo (D (x0, yBot, tb)); box.lineTo (D (x1, yBot, tb)); box.lineTo (x1, yBot); box.closeSubPath();
        g.setColour (juce::Colour (0xff26282b)); g.strokePath (box, juce::PathStrokeType (1.0f));
        juce::Path far, mid, near;
        for (size_t j = 1; j < frames.size(); ++j)
        {
            juce::Path p;
            const float t = (float) j * 0.024f;
            for (size_t i = 0; i < frames[j].size(); ++i)
            {
                const auto q = D (X ((int) i), frames[j][i], t);
                if (i == 0) p.startNewSubPath (q); else p.lineTo (q);
            }
            (j <= 4 ? near : j <= 9 ? mid : far).addPath (p);
        }
        g.setColour (juce::Colour (0xff2a2c30)); g.strokePath (far, juce::PathStrokeType (1.2f));
        g.setColour (juce::Colour (0xff3a3d42)); g.strokePath (mid, juce::PathStrokeType (1.2f));
        g.setColour (C::grey5); g.strokePath (near, juce::PathStrokeType (1.3f));
        juce::Path grid;
        grid.startNewSubPath (x0, zeroY); grid.lineTo (x1, zeroY);
        for (float f : { 100.0f, 1000.0f, 10000.0f }) { grid.startNewSubPath (Xf (f), yTop); grid.lineTo (Xf (f), yBot); }
        g.setColour (C::grid); g.strokePath (grid, juce::PathStrokeType (1.0f));
        if (! frames.empty())
        {
            juce::Path line, area;
            area.startNewSubPath (x0, yBot);
            for (size_t i = 0; i < frames[0].size(); ++i)
            {
                if (i == 0) line.startNewSubPath (X (0), frames[0][0]); else line.lineTo (X ((int) i), frames[0][i]);
                area.lineTo (X ((int) i), frames[0][i]);
            }
            area.lineTo (x1, yBot); area.closeSubPath();
            g.setColour (C::blue.withAlpha (0.12f)); g.fillPath (area);
            g.setColour (C::white); g.strokePath (line, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setColour (C::faint); g.setFont (mono (10.0f));
        for (auto [f, t] : { std::pair<float, const char*> { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } })
            g.drawText (t, juce::Rectangle<float> (Xf (f) - 8, 202, 40, 12), juce::Justification::left);
    }
};

float yDb (float d) { return 50.0f + ((12.0f - juce::jlimit (-30.0f, 12.0f, d)) / 42.0f) * 146.0f; }

//==============================================================================
class Chorus final : public ModProcessor
{
public:
    static Params params()
    {
        Params p;
        p.choice ("voices", "Voices", { "2", "3", "4" }, 1);
        p.real ("rate", "Rate", 0.05f, 5, 0.8f, Fmt::rate, 1);
        p.real ("depth", "Depth", 0, 1, 0.4f, Fmt::pct);
        p.real ("width", "Width", 0, 1, 0.8f, Fmt::pct);
        p.real ("mix", "Mix", 0, 1, 0.5f, Fmt::pct);
        return p;
    }
    Chorus() : ModProcessor (chorusInfo, params()) {}
    obs::dsp::Chorus eng;
    obs::dsp::Chorus::Params cur() const { obs::dsp::Chorus::Params p; p.rate = get ("rate"); p.depth = get ("depth"); p.width = get ("width"); p.mix = get ("mix"); p.voices = getChoice ("voices") + 2; return p; }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); phase.store (eng.lfoPhase()); }
    juce::AudioProcessorEditor* makeEditor() override;
};

// each voice is a curtain at its own depth, moving with the real LFO
class CurtainStage : public Stage
{
public:
    explicit CurtainStage (Chorus& c) : ch (c) {}
    Chorus& ch;
    void paintStage (juce::Graphics& g) override
    {
        Persp P; P.hw = 260; P.h = 140;
        P.floor (g);
        const int nv = ch.getChoice ("voices") + 2;
        const float depth = ch.get ("depth"), width = ch.get ("width"), mix = ch.get ("mix");
        const double ph = ch.phase.load();
        const juce::Colour cols[4] = { C::white, C::blue, C::mute, C::grey5 };
        for (int v = nv - 1; v >= 0; --v)
        {
            const float z = 0.1f + v * (0.72f / juce::jmax (1, nv - 1));
            const float shift = (nv > 1 ? (float) v / (nv - 1) - 0.5f : 0.0f) * width * 0.5f;
            const float amp = (0.06f + depth * 0.22f) * (v == 0 ? 1.0f : 0.6f + 0.4f * mix);
            juce::Path line;
            for (int i = 0; i <= 90; ++i)
            {
                const float x = -0.95f + i * (1.9f / 90.0f) + shift;
                const auto q = P (x, 0.42f + amp * (float) std::sin (2 * juce::MathConstants<double>::pi * (ph - i / 45.0) + v * juce::MathConstants<double>::twoPi / nv), z);
                if (i == 0) line.startNewSubPath (q); else line.lineTo (q);
            }
            juce::Path area (line);
            area.lineTo (P (0.95f + shift, 0, z)); area.lineTo (P (-0.95f + shift, 0, z)); area.closeSubPath();
            g.setColour (cols[v].withAlpha (0.07f)); g.fillPath (area);
            g.setColour (cols[v]); g.strokePath (line, juce::PathStrokeType (v == 0 ? 2.0f : 1.7f));
        }
        readout (g, getLocalBounds().toFloat(), juce::String (nv), "VOICES", true, C::blue);
    }
};

juce::AudioProcessorEditor* Chorus::makeEditor()
{
    auto* ed = new Editor (*this, std::make_unique<CurtainStage> (*this), 662, 394, 224);
    ed->seg ("voices", {}, true);
    ed->dial ("rate", "Rate"); ed->dial ("depth", "Depth"); ed->dial ("width", "Width"); ed->dial ("mix", "Mix", false, 0, true);
    ed->finish();
    return ed;
}

//==============================================================================
class Flanger final : public ModProcessor
{
public:
    static Params params()
    {
        Params p;
        p.choice ("stereo", "Stereo", { "Mono", "Wide" }, 1);
        p.real ("rate", "Rate", 0.02f, 5, 0.25f, Fmt::rate, 1);
        p.real ("depth", "Depth", 0, 1, 0.7f, Fmt::pct);
        p.real ("delay", "Delay", 0.2f, 10, 1.5f, Fmt::ms, 1);
        p.real ("fb", "Feedback", -0.95f, 0.95f, 0.5f, Fmt::pct);
        p.real ("mix", "Mix", 0, 1, 0.5f, Fmt::pct);
        return p;
    }
    Flanger() : ModProcessor (flangerInfo, params()) {}
    obs::dsp::Flanger eng;
    obs::dsp::Flanger::Params cur() const { obs::dsp::Flanger::Params p; p.rate = get ("rate"); p.depth = get ("depth"); p.delayMs = get ("delay"); p.feedback = get ("fb"); p.mix = get ("mix"); p.wide = getChoice ("stereo") == 1; return p; }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); phase.store (eng.lfoPhase()); }
    juce::AudioProcessorEditor* makeEditor() override;
};

class FlangerStage : public Waterfall
{
public:
    explicit FlangerStage (Flanger& f) : fl (f) {}
    Flanger& fl;
    float tauMs = 1;
    void tick (double) override
    {
        const float fb = fl.get ("fb"), mix = fl.get ("mix");
        tauMs = fl.get ("delay") * std::pow (2.0f, fl.get ("depth") * 1.6f * (float) std::sin (juce::MathConstants<double>::twoPi * fl.phase.load()));
        const double tau = tauMs / 1000.0;
        std::vector<float> ys;
        for (float f : freqs)
        {
            const double th = juce::MathConstants<double>::twoPi * f * tau, zr = std::cos (th), zi = -std::sin (th);
            const double dr = 1 - fb * zr, di = -fb * zi, dd = dr * dr + di * di;
            const double wr = (zr * dr + zi * di) / dd, wi = (zi * dr - zr * di) / dd;
            const double hr = (1 - mix * 0.5) + mix * 0.7 * wr, hi = mix * 0.7 * wi;
            ys.push_back (yDb ((float) (10 * std::log10 (std::max (1e-9, hr * hr + hi * hi)))));
        }
        push (std::move (ys));
    }
    void paintStage (juce::Graphics& g) override
    {
        drawWaterfall (g, yDb (0));
        readout (g, getLocalBounds().toFloat(), formatValue (Fmt::ms, tauMs), "DELAY NOW", true, C::blue);
    }
};

juce::AudioProcessorEditor* Flanger::makeEditor()
{
    auto* ed = new Editor (*this, std::make_unique<FlangerStage> (*this), 662, 394, 224);
    ed->seg ("stereo");
    ed->dial ("rate", "Rate"); ed->dial ("depth", "Depth"); ed->dial ("delay", "Delay");
    ed->dial ("fb", "Feedback", false, 0, false, true);
    ed->dial ("mix", "Mix", false, 0, true);
    ed->finish();
    return ed;
}

//==============================================================================
class Phaser final : public ModProcessor
{
public:
    static Params params()
    {
        Params p;
        p.choice ("stages", "Stages", { "4", "6", "8", "12" }, 1);
        p.real ("rate", "Rate", 0.02f, 5, 0.4f, Fmt::rate, 1);
        p.real ("depth", "Depth", 0, 1, 0.7f, Fmt::pct);
        p.real ("fb", "Feedback", 0, 0.95f, 0.4f, Fmt::pct);
        p.real ("mix", "Mix", 0, 1, 0.5f, Fmt::pct);
        return p;
    }
    Phaser() : ModProcessor (phaserInfo, params()) {}
    obs::dsp::Phaser eng;
    int stages() const { static const int s[] = { 4, 6, 8, 12 }; return s[juce::jlimit (0, 3, getChoice ("stages"))]; }
    obs::dsp::Phaser::Params cur() const { obs::dsp::Phaser::Params p; p.rate = get ("rate"); p.depth = get ("depth"); p.feedback = get ("fb"); p.mix = get ("mix"); p.stages = stages(); return p; }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); phase.store (eng.lfoPhase()); }
    juce::AudioProcessorEditor* makeEditor() override;
};

class PhaserStage : public Waterfall
{
public:
    explicit PhaserStage (Phaser& p) : ph (p) {}
    Phaser& ph;
    float fc = 700;
    void tick (double) override
    {
        const float fb = ph.get ("fb"), mix = ph.get ("mix");
        const int N = ph.stages();
        fc = obs::dsp::Phaser::sweepHz (ph.phase.load(), ph.get ("depth"));
        std::vector<float> ys;
        for (float f : freqs)
        {
            const double phi = N * (juce::MathConstants<double>::pi - 2 * std::atan (f / fc));
            const double ar = std::cos (phi), ai = std::sin (phi);
            const double dr = 1 - fb * ar, di = -fb * ai, dd = dr * dr + di * di;
            const double wr = (ar * dr + ai * di) / dd, wi = (ai * dr - ar * di) / dd;
            const double hr = (1 - mix * 0.5) + 0.5 * mix * wr, hi = 0.5 * mix * wi;
            ys.push_back (yDb ((float) (10 * std::log10 (std::max (1e-9, hr * hr + hi * hi)))));
        }
        push (std::move (ys));
    }
    void paintStage (juce::Graphics& g) override
    {
        drawWaterfall (g, yDb (0));
        g.setColour (C::blue.withAlpha (0.8f));
        const float x = Xf (juce::jlimit (20.0f, 20000.0f, fc));
        for (float y = yTop; y < yBot; y += 5) g.drawLine (x, y, x, y + 2, 1.0f);
        readout (g, getLocalBounds().toFloat(), formatValue (Fmt::hz, fc), "SWEEP", true, C::blue);
    }
};

juce::AudioProcessorEditor* Phaser::makeEditor()
{
    auto* ed = new Editor (*this, std::make_unique<PhaserStage> (*this), 662, 394, 224);
    ed->seg ("stages", {}, true);
    ed->dial ("rate", "Rate"); ed->dial ("depth", "Depth"); ed->dial ("fb", "Feedback"); ed->dial ("mix", "Mix", false, 0, true);
    ed->finish();
    return ed;
}

//==============================================================================
class Tremolo final : public ModProcessor
{
public:
    static Params params()
    {
        Params p;
        p.choice ("shape", "Shape", { "Sine", "Triangle", "Square" }, 0);
        p.real ("rate", "Rate", 0.1f, 20, 5, Fmt::rate, 1);
        p.real ("depth", "Depth", 0, 1, 0.6f, Fmt::pct);
        p.real ("stereo", "Stereo", 0, 1, 0, Fmt::pct);
        return p;
    }
    Tremolo() : ModProcessor (tremoloInfo, params()) {}
    obs::dsp::Tremolo eng;
    obs::dsp::Tremolo::Params cur() const { obs::dsp::Tremolo::Params p; p.rate = get ("rate"); p.depth = get ("depth"); p.stereo = get ("stereo"); p.shape = getChoice ("shape"); return p; }
    void prepare (double s, int) override { eng.set (cur()); eng.prepare (s); }
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); phase.store (eng.lfoPhase()); }
    juce::AudioProcessorEditor* makeEditor() override;
};

class TremoloStage : public Stage
{
public:
    explicit TremoloStage (Tremolo& t) : tr (t) {}
    Tremolo& tr;
    void paintStage (juce::Graphics& g) override
    {
        Persp P; P.hw = 260; P.h = 140;
        P.floor (g);
        const float depth = tr.get ("depth"), off = tr.get ("stereo") * 0.5f, rate = tr.get ("rate");
        const int shape = tr.getChoice ("shape");
        const double ph = tr.phase.load(), cycles = juce::jlimit (1.5, 8.0, rate * 1.2);
        auto curtain = [&] (float o, float z, juce::Colour c, float wdt)
        {
            juce::Path line;
            juce::Point<float> end;
            for (int i = 0; i <= 120; ++i)
            {
                const float lv = 0.5f + 0.5f * obs::dsp::Lfo::shape (ph - (1 - i / 120.0) * cycles + o, shape);
                end = P (-0.95f + i * (1.9f / 120.0f), 0.08f + (1 - depth * (1 - lv)) * 0.72f, z);
                if (i == 0) line.startNewSubPath (end); else line.lineTo (end);
            }
            juce::Path area (line);
            area.lineTo (P (0.95f, 0, z)); area.lineTo (P (-0.95f, 0, z)); area.closeSubPath();
            g.setColour (c.withAlpha (0.07f)); g.fillPath (area);
            g.setColour (c); g.strokePath (line, juce::PathStrokeType (wdt, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.fillEllipse (end.x - 4.5f, end.y - 4.5f, 9, 9);
        };
        curtain (off, 0.62f, C::blue, 1.8f);
        curtain (0, 0.12f, C::white, 2.0f);
        g.setFont (mono (10.0f, 600));
        g.setColour (C::soft); g.drawText ("L", juce::Rectangle<float> (14, 176, 20, 14), juce::Justification::left);
        const auto rp = P (-0.95f, 0.2f, 0.62f);
        g.setColour (C::blue); g.drawText ("R", juce::Rectangle<float> (rp.x - 24, rp.y - 7, 18, 14), juce::Justification::right);
        readout (g, getLocalBounds().toFloat(), off > 0.24f ? "AUTO-PAN" : off > 0.004f ? "WIDE" : "MONO",
                 juce::String (juce::roundToInt (off * 360)) + juce::String::fromUTF8 ("\xc2\xb0 L / R"), true, C::blue);
    }
};

juce::AudioProcessorEditor* Tremolo::makeEditor()
{
    auto* ed = new Editor (*this, std::make_unique<TremoloStage> (*this), 662, 394, 224);
    ed->seg ("shape");
    ed->dial ("rate", "Rate"); ed->dial ("depth", "Depth", false, 0, true); ed->dial ("stereo", "Stereo");
    ed->finish();
    return ed;
}
} // namespace

std::unique_ptr<Processor> makeChorus()  { return std::make_unique<Chorus>(); }
std::unique_ptr<Processor> makeFlanger() { return std::make_unique<Flanger>(); }
std::unique_ptr<Processor> makePhaser()  { return std::make_unique<Phaser>(); }
std::unique_ptr<Processor> makeTremolo() { return std::make_unique<Tremolo>(); }
} // namespace Stock
