#pragma once
#include <JuceHeader.h>

namespace te = tracktion;

// Keeps a sound that only has one side in the middle. A guitar on one input of a stereo pair would otherwise be
// heard in one ear only, and so would a plugin set to mono that only plays on its left side. Sound on both sides
// (a doubler, a stereo widener, a synth) goes through untouched.
// Two of these sit on a track, hidden (they never show in the chain):
//  - "in", before an audio track's plugins: a one-sided input reaches the plugins on both sides
//  - "out", after a stereo track's plugins (just before its volume and pan): a one-sided plugin is put in the middle
// One-sided sound is put in the middle at once; after real stereo it waits a few seconds first. It fades over 20 ms
// when it changes: no clicks.
class CentrePlugin : public te::Plugin
{
public:
    explicit CentrePlugin (te::PluginCreationInfo info) : te::Plugin (info) {}
    ~CentrePlugin() override                                { notifyListenersOfDeletion(); }

    static const char* getPluginName()                      { return "Centre"; }
    static inline const char* xmlTypeName = "obsidianCentre";

    juce::String getName() const override                   { return "Centre"; }
    juce::String getPluginType() override                   { return xmlTypeName; }
    juce::String getSelectableDescription() override        { return "Centre"; }
    bool canBeAddedToClip() override                        { return false; }
    bool canBeAddedToRack() override                        { return false; }
    bool canBeDisabled() override                           { return false; }
    bool needsConstantBufferSize() override                 { return false; }
    bool isInput() const                                    { return state.getProperty ("role").toString() == "in"; }   // (message thread)

    void initialise (const te::PluginInitialisationInfo& info) override
    {
        fadeStep = (float) (1.0 / juce::jmax (1.0, 0.02 * info.sampleRate));
        // a long memory (1 s): a ping-pong delay, or a sound panned from side to side, is never taken for one-sided
        envDecay = (float) std::exp (-1.0 / juce::jmax (1.0, 1.0 * info.sampleRate));
        envL = envR = 0.0f;
        toRight = toLeft = 0.0f;
        targetRight = targetLeft = 0.0f;
    }
    void deinitialise() override {}

    void applyToBuffer (const te::PluginRenderContext& fc) override
    {
        if (fc.destBuffer == nullptr || fc.destBuffer->getNumChannels() < 2)
            return;                                          // one channel: nothing to put anywhere
        const int n = fc.bufferNumSamples;
        if (n <= 0) return;
        auto* l = fc.destBuffer->getWritePointer (0, fc.bufferStartSample);
        auto* r = fc.destBuffer->getWritePointer (1, fc.bufferStartSample);

        // how loud each side has been lately
        auto peakOf = [n] (const float* x) { auto m = juce::FloatVectorOperations::findMinAndMax (x, n); return juce::jmax (std::abs (m.getStart()), std::abs (m.getEnd())); };
        const float decayed = std::pow (envDecay, (float) n);
        envL = juce::jmax (peakOf (l), envL * decayed);
        envR = juce::jmax (peakOf (r), envR * decayed);

        // one side 30 dB below the other (or silent) while the other plays: copy the playing side over;
        // back to as it is once the quiet side comes within 20 dB
        constexpr float quiet = 0.0316f, back = 0.1f, floor = 1.0e-5f;
        if (envL > floor || envR > floor)
        {
            if (envR < envL * quiet)        { targetRight = 1.0f; targetLeft = 0.0f; }
            else if (envL < envR * quiet)   { targetLeft = 1.0f;  targetRight = 0.0f; }
            else if (envR > envL * back && envL > envR * back) { targetRight = targetLeft = 0.0f; }
        }

        if (toRight == 0.0f && targetRight == 0.0f && toLeft == 0.0f && targetLeft == 0.0f)
            return;                                          // both sides playing: untouched
        for (int i = 0; i < n; ++i)
        {
            toRight += juce::jlimit (-fadeStep, fadeStep, targetRight - toRight);
            toLeft  += juce::jlimit (-fadeStep, fadeStep, targetLeft - toLeft);
            const float li = l[i], ri = r[i];
            r[i] = ri * (1.0f - toRight) + li * toRight;
            l[i] = li * (1.0f - toLeft)  + ri * toLeft;
        }
    }

private:
    float fadeStep = 0.001f, envDecay = 0.9999f, envL = 0.0f, envR = 0.0f;
    float toRight = 0.0f, toLeft = 0.0f, targetRight = 0.0f, targetLeft = 0.0f;
};
