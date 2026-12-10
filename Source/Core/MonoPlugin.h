#pragma once
#include <JuceHeader.h>

namespace te = tracktion;

// A track's "mono" switch: the left and right channels summed to one (half of each), so the track's pan places one
// sound in the stereo field. Hidden: it never shows in the chain, and it sits just before the track's volume and pan.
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
        auto* l = fc.destBuffer->getWritePointer (0, fc.bufferStartSample);
        auto* r = fc.destBuffer->getWritePointer (1, fc.bufferStartSample);
        for (int i = 0; i < fc.bufferNumSamples; ++i)
        {
            const float m = 0.5f * (l[i] + r[i]);
            l[i] = m;
            r[i] = m;
        }
    }
};
