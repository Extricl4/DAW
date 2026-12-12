#pragma once
#include <JuceHeader.h>
#include "MixProbe.h"

namespace te = tracktion;

// The faders go from silence to +12 dB, with 0 dB three quarters of the way up (like a real mixing desk).
// The engine's own volume stops at +6 dB, so every track and the master have a hidden, fixed +6 dB stage just
// before their volume, and the engine's volume is kept 6 dB below what the fader shows.
namespace Headroom
{
    constexpr float boostDb = 6.0f;
    constexpr float topDb   = 12.0f;
    constexpr float silent  = -100.0f;               // "-inf": the bottom of the fader

    inline float shownFromEngine (float engineDb)    { return engineDb <= -99.0f ? silent : juce::jmin (topDb, engineDb + boostDb); }
    inline float engineFromShown (float shownDb)     { return shownDb <= -99.0f ? silent : juce::jmin (topDb - boostDb, shownDb - boostDb); }

    // where the fader sits (0 bottom, 1 top) for a level, and back. Straight lines between the marks of a desk's scale.
    struct Mark { float pos, db; };
    inline const Mark marks[] = { { 0.0f, -100.0f }, { 0.04f, -60.0f }, { 0.10f, -50.0f }, { 0.19f, -40.0f }, { 0.30f, -30.0f },
                                  { 0.43f, -20.0f }, { 0.58f, -10.0f }, { 0.75f, 0.0f }, { 0.875f, 6.0f }, { 1.0f, 12.0f } };
    inline float posFromDb (float db)
    {
        if (db <= marks[0].db) return 0.0f;
        for (size_t i = 1; i < std::size (marks); ++i)
            if (db <= marks[i].db)
                return marks[i - 1].pos + (db - marks[i - 1].db) / (marks[i].db - marks[i - 1].db) * (marks[i].pos - marks[i - 1].pos);
        return 1.0f;
    }
    inline float dbFromPos (float pos)
    {
        if (pos <= 0.0f) return marks[0].db;
        for (size_t i = 1; i < std::size (marks); ++i)
            if (pos <= marks[i].pos)
                return marks[i - 1].db + (pos - marks[i - 1].pos) / (marks[i].pos - marks[i - 1].pos) * (marks[i].db - marks[i - 1].db);
        return topDb;
    }

    // A plugin that goes wrong can put NaN or infinite numbers out. Passed on, they spread through everything after
    // them (the master, the speakers: a full-scale bang or dead silence). Such a block is turned into silence instead.
    // Returns true when it had to. (x * 0 is 0 for every real number and NaN otherwise, so the sum shows it.)
    inline bool silenceIfBroken (juce::AudioBuffer<float>& b, int start, int num) noexcept
    {
        for (int c = 0; c < b.getNumChannels(); ++c)
        {
            const float* d = b.getReadPointer (c, start);
            float sum = 0.0f;
            for (int i = 0; i < num; ++i)
                sum += d[i] * 0.0f;
            if (sum != sum)
            {
                b.clear (start, num);
                return true;
            }
        }
        return false;
    }
}

// The hidden +6 dB stage (see above). It never shows in the chain.
// It also holds the track's Mix Map probe: the sound arriving here (after the effects, before the fader).
class HeadroomPlugin : public te::Plugin
{
public:
    explicit HeadroomPlugin (te::PluginCreationInfo info) : te::Plugin (info) {}
    ~HeadroomPlugin() override                              { notifyListenersOfDeletion(); }

    static const char* getPluginName()                      { return "Headroom"; }
    static inline const char* xmlTypeName = "obsidianHeadroom";

    juce::String getName() const override                   { return "Headroom"; }
    juce::String getPluginType() override                   { return xmlTypeName; }
    juce::String getSelectableDescription() override        { return "Headroom"; }
    bool canBeAddedToClip() override                        { return false; }
    bool canBeAddedToRack() override                        { return false; }
    bool canBeDisabled() override                           { return false; }
    bool needsConstantBufferSize() override                 { return false; }
    void initialise (const te::PluginInitialisationInfo& info) override  { probe.sampleRate = info.sampleRate; }
    void deinitialise() override                            {}

    void applyToBuffer (const te::PluginRenderContext& fc) override
    {
        if (fc.destBuffer == nullptr)
            return;
        if (Headroom::silenceIfBroken (*fc.destBuffer, fc.bufferStartSample, fc.bufferNumSamples))
            brokenBlocks.fetch_add (1, std::memory_order_relaxed);
        probe.write (*fc.destBuffer, fc.bufferStartSample, fc.bufferNumSamples);
        fc.destBuffer->applyGain (fc.bufferStartSample, fc.bufferNumSamples, juce::Decibels::decibelsToGain (Headroom::boostDb));
    }

    MixProbe probe;
    std::atomic<int> brokenBlocks { 0 };       // blocks of broken numbers silenced here
};
