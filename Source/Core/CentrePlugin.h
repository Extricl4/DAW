#pragma once
#include <JuceHeader.h>
#include "OneSided.h"

namespace te = tracktion;

// Keeps a sound that only has one side in the middle (see OneSided.h). Two of these sit on a track, hidden (they
// never show in the chain):
//  - "in", before an audio track's plugins: a one-sided input reaches the plugins on both sides
//  - "out", after a stereo track's plugins (just before its volume and pan): a one-sided plugin is put in the middle
// The "in" stage of a mono track that shares a stereo pair of inputs with a stereo track takes only its own input
// (pick): the pair carries both, and the other one belongs to another track.
class CentrePlugin : public te::Plugin
{
public:
    explicit CentrePlugin (te::PluginCreationInfo info) : te::Plugin (info)   { pick.store ((int) state.getProperty ("pick", -1)); }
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

    void initialise (const te::PluginInitialisationInfo& info) override   { centre.prepare (info.sampleRate); }
    void deinitialise() override {}

    void applyToBuffer (const te::PluginRenderContext& fc) override
    {
        if (fc.destBuffer == nullptr || fc.destBuffer->getNumChannels() < 2)
            return;                                          // one channel: nothing to put anywhere
        const int n = fc.bufferNumSamples;
        if (n <= 0) return;
        auto* l = fc.destBuffer->getWritePointer (0, fc.bufferStartSample);
        auto* r = fc.destBuffer->getWritePointer (1, fc.bufferStartSample);
        switch (pick.load (std::memory_order_relaxed))
        {
            case 0:  juce::FloatVectorOperations::copy (r, l, n); break;
            case 1:  juce::FloatVectorOperations::copy (l, r, n); break;
            default: centre.process (l, r, n); break;
        }
    }

    // 0: only the left input is this track's, 1: only the right, -1: whatever comes. Kept in the plugin's data too
    // (setPick), so it's still right when the engine makes the plugin again (a freeze, an undo).
    std::atomic<int> pick { -1 };
    void setPick (int p)
    {
        if ((int) state.getProperty ("pick", -1) != p) state.setProperty ("pick", p, nullptr);
        pick.store (p, std::memory_order_relaxed);
    }

private:
    OneSided centre;
};
