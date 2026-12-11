#pragma once
// Obsidian stock plugins: what every one of them shares - its description, parameters, saved
// state, mono / stereo handling and the hand-off of meters to its panel.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>

namespace Stock
{
struct Info
{
    const char* id;          // "reverb" -> fileOrIdentifier "obsidian:reverb"
    const char* name;        // "Reverb"
    const char* category;    // VST3-style, e.g. "Fx|Reverb" (the browser groups by it)
    int uid;
};

// how a parameter's value reads
enum class Fmt { pct, db, gain, ms, sec, hz, lowCut, highCut, ratio, rate, tilt, pan, plain, semis, range, a4, times, offset };
juce::String formatValue (Fmt, float);

// parameter list helpers
struct Params
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    // curve: 0 linear, 1 logarithmic, >1 power (finer near the bottom)
    void real (const char* id, const char* name, float lo, float hi, float def, Fmt fmt, float curve = 0);
    void choice (const char* id, const char* name, juce::StringArray items, int def);
    void toggle (const char* id, const char* name, bool def);
};

// A value written by the audio thread and read by the panel: keeps the biggest since the last read.
struct PeakHold
{
    std::atomic<float> v { 0.0f };
    void push (float x)            { float cur = v.load(); while (x > cur && ! v.compare_exchange_weak (cur, x)) {} }
    float take()                   { return v.exchange (0.0f); }
};

// Recent samples for the panel (scopes, analyzers, the tuner); never blocks the audio thread.
struct SampleFifo
{
    explicit SampleFifo (int size = 16384) : fifo (size) { buf.setSize (2, size); }
    void push (const float* l, const float* r, int n)
    {
        int s1, n1, s2, n2;
        fifo.prepareToWrite (n, s1, n1, s2, n2);
        if (n1 > 0) { buf.copyFrom (0, s1, l, n1); buf.copyFrom (1, s1, r != nullptr ? r : l, n1); }
        if (n2 > 0) { buf.copyFrom (0, s2, l + n1, n2); buf.copyFrom (1, s2, (r != nullptr ? r : l) + n1, n2); }
        fifo.finishedWrite (n1 + n2);
    }
    // the newest `n` samples (older ones are dropped); returns how many were there
    int pull (float* l, float* r, int n)
    {
        int ready = fifo.getNumReady();
        if (ready > n) { fifo.finishedRead (ready - n); ready = n; }
        int s1, n1, s2, n2;
        fifo.prepareToRead (ready, s1, n1, s2, n2);
        if (n1 > 0) { juce::FloatVectorOperations::copy (l, buf.getReadPointer (0, s1), n1); if (r) juce::FloatVectorOperations::copy (r, buf.getReadPointer (1, s1), n1); }
        if (n2 > 0) { juce::FloatVectorOperations::copy (l + n1, buf.getReadPointer (0, s2), n2); if (r) juce::FloatVectorOperations::copy (r + n1, buf.getReadPointer (1, s2), n2); }
        fifo.finishedRead (n1 + n2);
        return n1 + n2;
    }
    juce::AbstractFifo fifo;
    juce::AudioBuffer<float> buf;
};

//==============================================================================
class Processor : public juce::AudioPluginInstance
{
public:
    Processor (const Info&, Params&&);

    const Info info;
    juce::AudioProcessorValueTreeState state;

    float get (const char* id) const               { return state.getRawParameterValue (id)->load(); }
    int getChoice (const char* id) const           { return juce::roundToInt (get (id)); }
    bool getBool (const char* id) const            { return get (id) >= 0.5f; }
    juce::RangedAudioParameter* param (const char* id) { return state.getParameter (id); }
    double sampleRateNow() const                   { return sr; }

    // what each plugin fills in
    virtual void prepare (double sampleRate, int maxBlock) = 0;
    virtual void processStereo (float* l, float* r, int n) = 0;      // called with two channels (mono is handled here)
    virtual double tailSeconds() const             { return 0.0; }
    virtual juce::AudioProcessorEditor* makeEditor() = 0;
    virtual void stateRestored() {}
    virtual void resetState() {}                                      // forget everything still ringing (no allocation)

    // meters for the panel
    PeakHold inPeak, outPeak, grPeak;
    std::atomic<double> bpm { 120.0 };

    // juce::AudioProcessor
    const juce::String getName() const override    { return info.name; }
    void fillInPluginDescription (juce::PluginDescription&) const override;
    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    void reset() override                          { resetState(); }
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    double getTailLengthSeconds() const override   { return tailSeconds(); }
    bool acceptsMidi() const override              { return false; }
    bool producesMidi() const override             { return false; }
    bool hasEditor() const override                { return true; }
    juce::AudioProcessorEditor* createEditor() override { return makeEditor(); }
    int getNumPrograms() override                  { return 1; }
    int getCurrentProgram() override               { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

protected:
    double sr = 48000;
    juce::AudioBuffer<float> scratch;
};

juce::NormalisableRange<float> rangeFor (float lo, float hi, float curve);
} // namespace Stock
