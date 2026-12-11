#include "StockBase.h"

namespace Stock
{
juce::String formatValue (Fmt f, float x)
{
    // (no "-0.0": round first, and a rounded zero is plain zero)
    auto tidy = [] (float v, int decimals) { const float k = std::pow (10.0f, (float) decimals); v = std::round (v * k) / k; return v == 0.0f ? 0.0f : v; };
    if (f == Fmt::db || f == Fmt::gain) x = tidy (x, 1);
    auto hz = [] (float v) { return v >= 1000.0f ? juce::String (v / 1000.0f, v >= 10000.0f ? 1 : 2) + " kHz" : juce::String (juce::roundToInt (v)) + " Hz"; };
    switch (f)
    {
        case Fmt::pct:     return juce::String (juce::roundToInt (x * 100.0f)) + "%";
        case Fmt::db:      return juce::String (x, 1) + " dB";
        case Fmt::gain:    return (x > 0.05f ? "+" : "") + juce::String (x, 1) + " dB";
        case Fmt::ms:      return x < 10.0f ? juce::String (x, x < 1.0f ? 2 : 1) + " ms" : x < 1000.0f ? juce::String (juce::roundToInt (x)) + " ms" : juce::String (x / 1000.0f, 2) + " s";
        case Fmt::sec:     return x < 10.0f ? juce::String (x, 2) + " s" : juce::String (x, 1) + " s";
        case Fmt::hz:      return hz (x);
        case Fmt::lowCut:  return x < 20.5f ? juce::String ("Off") : hz (x);
        case Fmt::highCut: return x > 19800.0f ? juce::String ("Off") : hz (x);
        case Fmt::ratio:   return (x < 10.0f ? juce::String (x, 1) : juce::String (juce::roundToInt (x))) + ":1";
        case Fmt::rate:    return juce::String (x, x < 1.0f ? 2 : 1) + " Hz";
        case Fmt::tilt:    return std::abs (x) < 0.01f ? juce::String ("0") : (x < 0 ? "Dark " : "Bright ") + juce::String (juce::roundToInt (std::abs (x) * 100.0f));
        case Fmt::pan:     return std::abs (x) < 0.005f ? juce::String ("C") : juce::String (juce::roundToInt (std::abs (x) * 100.0f)) + (x < 0 ? " L" : " R");
        case Fmt::semis:   return juce::String (x, 1) + " Hz";
        case Fmt::range:   return x <= -79.5f ? juce::String::fromUTF8 ("\xe2\x88\x92\xe2\x88\x9e") : juce::String (juce::roundToInt (x)) + " dB";
        case Fmt::a4:      return juce::String (x, 1) + " Hz";
        case Fmt::times:   return juce::String (x, 2) + juce::String::fromUTF8 ("\xc3\x97");
        case Fmt::offset:  { const int v = juce::roundToInt (x * 100.0f); return v == 0 ? juce::String ("0%") : (v > 0 ? "+" : juce::String::fromUTF8 ("\xe2\x88\x92")) + juce::String (std::abs (v)) + "%"; }
        case Fmt::plain:   break;
    }
    return juce::String (x, 2);
}

juce::NormalisableRange<float> rangeFor (float lo, float hi, float curve)
{
    if (curve == 1.0f)
        return { lo, hi,
                 [] (float s, float e, float t) { return s * std::pow (e / s, t); },
                 [] (float s, float e, float v) { return std::log (v / s) / std::log (e / s); },
                 [] (float s, float e, float v) { return juce::jlimit (s, e, v); } };
    if (curve > 1.0f)
        return { lo, hi,
                 [curve] (float s, float e, float t) { return s + (e - s) * std::pow (t, curve); },
                 [curve] (float s, float e, float v) { return std::pow (juce::jlimit (0.0f, 1.0f, (v - s) / (e - s)), 1.0f / curve); },
                 [] (float s, float e, float v) { return juce::jlimit (s, e, v); } };
    return { lo, hi };
}

void Params::real (const char* id, const char* name, float lo, float hi, float def, Fmt fmt, float curve)
{
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { id, 1 }, name, rangeFor (lo, hi, curve), def,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction ([fmt] (float v, int) { return formatValue (fmt, v); })));
}

void Params::choice (const char* id, const char* name, juce::StringArray items, int def)
{
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, 1 }, name, items, def));
}

void Params::toggle (const char* id, const char* name, bool def)
{
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, def));
}

//==============================================================================
Processor::Processor (const Info& i, Params&& p)
    : juce::AudioPluginInstance (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                                  .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      info (i),
      state (*this, nullptr, "ObsidianStock", std::move (p.layout))
{
}

void Processor::fillInPluginDescription (juce::PluginDescription& d) const
{
    d.name = info.name;
    d.descriptiveName = juce::String ("Obsidian ") + info.name;
    d.pluginFormatName = "Obsidian";
    d.category = info.category;
    d.manufacturerName = "Obsidian";
    d.version = "1.0";
    d.fileOrIdentifier = juce::String ("obsidian:") + info.id;
    d.lastFileModTime = juce::Time (2026, 11, 11, 0, 0);
    d.lastInfoUpdateTime = d.lastFileModTime;
    d.uniqueId = info.uid;
    d.deprecatedUid = info.uid;
    d.isInstrument = false;
    d.numInputChannels = 2;
    d.numOutputChannels = 2;
    d.hasSharedContainer = false;
    d.hasARAExtension = false;
}

bool Processor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    return in == out && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
}

void Processor::prepareToPlay (double sampleRate, int maxBlock)
{
    sr = sampleRate > 0 ? sampleRate : 48000.0;
    scratch.setSize (2, juce::jmax (maxBlock, 512), false, true, true);
    prepare (sr, juce::jmax (maxBlock, 512));
}

void Processor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            if (auto t = pos->getBpm()) bpm.store (*t);

    const int n = b.getNumSamples(), nc = b.getNumChannels();
    for (int c = 2; c < nc; ++c) b.clear (c, 0, n);
    if (n <= 0 || nc <= 0) return;
    if (scratch.getNumSamples() < n) scratch.setSize (2, n, false, true, true);   // (a host that sends bigger blocks than it said)

    // anything not a number coming in (a broken plugin before this one) becomes silence, so it can't get stuck inside
    for (int c = 0; c < juce::jmin (2, nc); ++c)
    {
        auto* d = b.getWritePointer (c);
        for (int i = 0; i < n; ++i)
            if (! std::isfinite (d[i])) d[i] = 0.0f;
    }
    inPeak.push (b.getMagnitude (0, n));
    if (nc >= 2)
        processStereo (b.getWritePointer (0), b.getWritePointer (1), n);
    else
    {
        // mono: run in stereo, then fold back to one channel
        auto* l = b.getWritePointer (0);
        auto* r = scratch.getWritePointer (1);
        juce::FloatVectorOperations::copy (r, l, n);
        processStereo (l, r, n);
        juce::FloatVectorOperations::add (l, r, n);
        juce::FloatVectorOperations::multiply (l, 0.5f, n);
    }
    // anything not a number going out (it should never happen) is silenced, and the plugin starts clean
    bool broken = false;
    for (int c = 0; c < juce::jmin (2, nc); ++c)
    {
        auto* d = b.getWritePointer (c);
        for (int i = 0; i < n; ++i)
            if (! std::isfinite (d[i])) { broken = true; break; }
    }
    if (broken)
    {
        for (int c = 0; c < juce::jmin (2, nc); ++c) b.clear (c, 0, n);
        resetState();
    }
    outPeak.push (b.getMagnitude (0, n));
}

void Processor::getStateInformation (juce::MemoryBlock& dest)
{
    if (auto xml = state.copyState().createXml())
        copyXmlToBinary (*xml, dest);
}

void Processor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (state.state.getType()))
        {
            state.replaceState (juce::ValueTree::fromXml (*xml));
            stateRestored();
        }
}
} // namespace Stock
