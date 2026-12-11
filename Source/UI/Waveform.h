#pragma once
#include <JuceHeader.h>
#include "../Core/WavePeaks.h"
namespace te = tracktion;

// Draws audio: each channel around its own centre line, per screen pixel (sharp on scaled screens), as a smooth shape:
// the peaks solid, the body of the sound (its average level) lighter on top, a crisp edge; the quiet parts made easier
// to see ("Fuller", a setting), the clip's fades applied, and red marks at the edges where it clipped.
// Zoomed in far enough it draws the samples themselves: a line through them, a dot on each when they're far apart.
namespace Waveform
{
    struct Style
    {
        juce::Colour wave { 0xffc3cad3 }, mid { 0xff4c525a };
        bool split = true;                            // stereo files: one band per channel (else both in one)
        bool fuller = true;                           // "Fuller": quiet parts drawn bigger (Settings › General)
        float height = 0.92f;                         // how much of each band the loudest sound fills
        std::function<float (double fileSeconds)> gainAt;   // the clip's fades (and nothing else), 0..1
    };
    inline bool fullerWaves = true;                   // the Settings › General › Waveforms choice
    inline float shapedLevel (float v, bool fuller)   // how tall a level is drawn ("Fuller": quiet parts bigger)
    {
        const float a = juce::jmin (1.0f, std::abs (v));
        return std::copysign (fuller ? std::pow (a, 0.72f) : a, v);
    }

    // the design's fade shapes, as the engine plays them
    inline float fadeShape (te::AudioFadeCurve::Type t, float u)
    {
        u = juce::jlimit (0.0f, 1.0f, u);
        switch (t)
        {
            case te::AudioFadeCurve::linear:  return u;
            case te::AudioFadeCurve::convex:  return std::sin (u * juce::MathConstants<float>::halfPi);
            case te::AudioFadeCurve::concave: return 1.0f - std::cos (u * juce::MathConstants<float>::halfPi);
            case te::AudioFadeCurve::sCurve:  return 0.5f - 0.5f * std::cos (u * juce::MathConstants<float>::pi);
            default:                          return u;
        }
    }
    inline float fadeGain (te::WaveAudioClip& w, double secIntoClip)
    {
        const double len = w.getPosition().getLength().inSeconds();
        const double fi = juce::jmin (w.getFadeIn().inSeconds(), len), fo = juce::jmin (w.getFadeOut().inSeconds(), len - fi);
        float gn = 1.0f;
        if (fi > 0 && secIntoClip < fi)        gn *= fadeShape (w.getFadeInType(), (float) (secIntoClip / fi));
        if (fo > 0 && secIntoClip > len - fo)  gn *= fadeShape (w.getFadeOutType(), (float) ((len - secIntoClip) / fo));
        return gn;
    }


    // `area` shows the file from `start` for `length` seconds. Only the part inside the graphics' clip is drawn.
    // Returns false (and draws nothing) while the file's peaks are still being worked out.
    bool draw (juce::Graphics&, juce::Rectangle<int> area, WavePeaks&, const juce::File&,
               double start, double length, float gain, const Style&);

    // Hits (seconds into the file) as thin dotted lines from top to bottom of `area`.
    void drawHits (juce::Graphics&, juce::Rectangle<int> area, const std::vector<double>& hits,
                   double start, double length, juce::Colour);
}
