#pragma once
#include <JuceHeader.h>

// Puts a sound that only has one side on both sides. A guitar on one input of a stereo pair, or a plugin set to
// mono that only plays on its left, would otherwise be heard in one ear. Sound on both sides goes through untouched.
// One side counts as missing when it's 30 dB below the other (or silent) while the other plays; it's real stereo
// again once the quiet side comes within 20 dB. The first decision is taken at once; after that it changes over
// 20 ms (no clicks), and its memory is long (1 s), so a ping-pong delay or a sound panned from side to side is
// never taken for one-sided. Used by the track's hidden stages (CentrePlugin, MonoPlugin).
struct OneSided
{
    void prepare (double sampleRate)
    {
        fadeStep = (float) (1.0 / juce::jmax (1.0, 0.02 * sampleRate));
        envDecay = (float) std::exp (-1.0 / juce::jmax (1.0, 1.0 * sampleRate));
        envL = envR = 0.0f;
        toRight = toLeft = targetRight = targetLeft = 0.0f;
        decided = false;
    }

    void process (float* l, float* r, int n) noexcept
    {
        // how loud each side has been lately
        auto peakOf = [n] (const float* x) { auto m = juce::FloatVectorOperations::findMinAndMax (x, n); return juce::jmax (std::abs (m.getStart()), std::abs (m.getEnd())); };
        const float decayed = std::pow (envDecay, (float) n);
        envL = juce::jmax (peakOf (l), envL * decayed);
        envR = juce::jmax (peakOf (r), envR * decayed);

        constexpr float quiet = 0.0316f, back = 0.1f, floor = 1.0e-5f;
        if (envL > floor || envR > floor)
        {
            if (envR < envL * quiet)        { targetRight = 1.0f; targetLeft = 0.0f; }
            else if (envL < envR * quiet)   { targetLeft = 1.0f;  targetRight = 0.0f; }
            else if (envR > envL * back && envL > envR * back) { targetRight = targetLeft = 0.0f; }
            if (! decided)
            {
                decided = true;             // the first sound: as it should be from its first sample
                toRight = targetRight;
                toLeft = targetLeft;
            }
        }

        if (toRight == 0.0f && targetRight == 0.0f && toLeft == 0.0f && targetLeft == 0.0f)
            return;                         // both sides playing: untouched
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
    bool decided = false;
};
