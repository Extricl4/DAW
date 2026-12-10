#pragma once
#include <JuceHeader.h>
#include "../Core/WavePeaks.h"

// Draws audio the detailed way: each channel around its own centre line, the peaks in a soft tone with the
// average level (RMS) brighter inside, every sample as a line once zoomed in that far, and a red mark where
// the recording clipped.
namespace Waveform
{
    struct Look
    {
        juce::Colour peak, rms, centre;
        static Look normal();
        static Look selected();
        Look withAlpha (float) const;
    };

    // `area` shows the file from `start` for `length` seconds. Only the part inside the graphics' clip is drawn.
    // Returns false (and draws nothing) while the file's peaks are still being worked out.
    bool draw (juce::Graphics&, juce::Rectangle<int> area, WavePeaks&, const juce::File&,
               double start, double length, float gain, const Look&);

    // Hits (seconds into the file) as thin dotted lines from top to bottom of `area`.
    void drawHits (juce::Graphics&, juce::Rectangle<int> area, const std::vector<double>& hits,
                   double start, double length, juce::Colour);
}
