#pragma once
#include <JuceHeader.h>

namespace te = tracktion;

// A track's "mono" switch, the way Cubase does it: a mono track is mono all the way. Whatever its plugins do
// (a doubler, a stereo delay), it plays one channel, which the track's pan then places. Stereo keeps it all.
// It sits after the track's plugins, just before its volume and pan. Hidden: it never shows in the chain.
//  - one side silent (a single input, or a mono plugin's output on the left only): that side is used as it is
//  - both sides: left and right folded together (half of each)
class MonoPlugin : public te::Plugin
{
public:
    explicit MonoPlugin (te::PluginCreationInfo info) : te::Plugin (info) {}
    ~MonoPlugin() override                                  { notifyListenersOfDeletion(); }

    static const char* getPluginName()                      { return "Mono"; }
    static inline const char* xmlTypeName = "obsidianMono";

    juce::String getName() const override                   { return "Mono"; }
    juce::String getPluginType() override                   { return xmlTypeName; }
    juce::String getSelectableDescription() override        { return "Mono"; }
    bool canBeAddedToClip() override                        { return false; }
    bool canBeAddedToRack() override                        { return false; }
    bool canBeDisabled() override                           { return false; }
    bool needsConstantBufferSize() override                 { return false; }
    void initialise (const te::PluginInitialisationInfo&) override {}
    void deinitialise() override                            {}

    void applyToBuffer (const te::PluginRenderContext& fc) override
    {
        if (fc.destBuffer == nullptr || fc.destBuffer->getNumChannels() < 2)
            return;                                          // already one channel
        const int n = fc.bufferNumSamples;
        auto* l = fc.destBuffer->getWritePointer (0, fc.bufferStartSample);
        auto* r = fc.destBuffer->getWritePointer (1, fc.bufferStartSample);
        const bool leftSilent = juce::FloatVectorOperations::findMinAndMax (l, n).isEmpty() && l[0] == 0.0f;
        const bool rightSilent = juce::FloatVectorOperations::findMinAndMax (r, n).isEmpty() && r[0] == 0.0f;
        if (rightSilent)       juce::FloatVectorOperations::copy (r, l, n);
        else if (leftSilent)   juce::FloatVectorOperations::copy (l, r, n);
        else
            for (int i = 0; i < n; ++i)
            {
                const float m = 0.5f * (l[i] + r[i]);
                l[i] = m;
                r[i] = m;
            }
    }
};
