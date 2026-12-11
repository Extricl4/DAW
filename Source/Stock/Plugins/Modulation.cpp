// Chorus, Flanger, Phaser, Tremolo
#include "Plugins.h"
#include "../dsp/Modulation.h"

namespace Stock
{
using namespace UI;

namespace
{
class ModProcessor : public Processor
{
public:
    using Processor::Processor;
    template <typename E> static void resetEngine (E& e) { if constexpr (requires { e.reset(); }) e.reset(); }
};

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
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); }
    void resetState() override { resetEngine (eng); }
    juce::AudioProcessorEditor* makeEditor() override;
};

juce::AudioProcessorEditor* Chorus::makeEditor()
{
    auto* ed = new Editor (*this, nullptr, 520, Editor::compactHeight, 0);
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
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); }
    void resetState() override { resetEngine (eng); }
    juce::AudioProcessorEditor* makeEditor() override;
};

juce::AudioProcessorEditor* Flanger::makeEditor()
{
    auto* ed = new Editor (*this, nullptr, 560, Editor::compactHeight, 0);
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
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); }
    void resetState() override { resetEngine (eng); }
    juce::AudioProcessorEditor* makeEditor() override;
};

juce::AudioProcessorEditor* Phaser::makeEditor()
{
    auto* ed = new Editor (*this, nullptr, 520, Editor::compactHeight, 0);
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
    void processStereo (float* l, float* r, int n) override { eng.set (cur()); eng.process (l, r, n); }
    void resetState() override { resetEngine (eng); }
    juce::AudioProcessorEditor* makeEditor() override;
};

juce::AudioProcessorEditor* Tremolo::makeEditor()
{
    auto* ed = new Editor (*this, nullptr, 470, Editor::compactHeight, 0);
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
