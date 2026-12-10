#include "Waveform.h"

namespace Waveform
{
using Peaks = WavePeaks::Peaks;

Look Look::normal()     { return { juce::Colour (0xff9da6b1), juce::Colour (0xffd0d6dd), juce::Colour (0x70b8c0c9) }; }
Look Look::selected()   { return { juce::Colour (0xffb3bdc9), juce::Colour (0xffeef2f7), juce::Colour (0x90d8e0e9) }; }

Look Look::withAlpha (float a) const
{
    return { peak.withMultipliedAlpha (a), rms.withMultipliedAlpha (a), centre.withMultipliedAlpha (a) };
}

namespace
{
    struct Column { float lo = 0, hi = 0, rms = 0; bool valid = false, clipped = false; };

    struct Band
    {
        juce::Rectangle<int> area;
        float centre, scale;            // y of silence; pixels for full scale (with the clip's gain)
        float y (float v) const         { return juce::jlimit ((float) area.getY(), (float) area.getBottom(), centre - v * scale); }
    };

    // One channel, a column per pixel: the peaks, the RMS inside them, red marks where it clipped.
    // (Soft-edged rectangles: as smooth as a filled outline, and much quicker to draw.)
    void fillColumns (juce::Graphics& g, const Band& band, const std::vector<Column>& cols, int ch, int c, int x0, const Look& look)
    {
        const int n = (int) cols.size() / ch;
        juce::RectangleList<float> peaks, rms;
        juce::RectangleList<int> clips;
        for (int i = 0; i < n; ++i)
        {
            auto& col = cols[(size_t) (i * ch + c)];
            if (! col.valid) continue;
            const float x = (float) (x0 + i);
            float yh = band.y (col.hi), yl = band.y (col.lo);
            if (yl - yh < 1.0f) { auto m = (yh + yl) * 0.5f; yh = m - 0.5f; yl = m + 0.5f; }   // silence still shows
            peaks.addWithoutMerging ({ x, yh, 1.0f, yl - yh });
            const float rh = band.y (std::min (col.rms, col.hi)), rl = band.y (std::max (-col.rms, col.lo));
            if (rl - rh > 0.25f)
                rms.addWithoutMerging ({ x, rh, 1.0f, rl - rh });
            if (col.clipped)
            {
                clips.addWithoutMerging ({ x0 + i, band.area.getY(), 1, 2 });
                clips.addWithoutMerging ({ x0 + i, band.area.getBottom() - 2, 1, 2 });
            }
        }
        g.setColour (look.peak);
        g.fillRectList (peaks);
        g.setColour (look.rms);
        g.fillRectList (rms);
        if (! clips.isEmpty())
        {
            g.setColour (juce::Colour (0xffe5484d));
            g.fillRectList (clips);
        }
    }
}

bool draw (juce::Graphics& g, juce::Rectangle<int> area, WavePeaks& wp, const juce::File& file,
           double start, double length, float gain, const Look& look)
{
    auto peaks = wp.peaksFor (file);
    if (peaks == nullptr)
        return false;
    const auto vis = g.getClipBounds().getIntersection (area);
    if (vis.isEmpty() || length <= 0.0 || area.getHeight() < 3)
        return true;

    const int ch = peaks->channels;
    const double spp = length * peaks->sampleRate / area.getWidth();      // file samples in one pixel
    const double s0 = start * peaks->sampleRate;                          // file sample at area's left edge
    const juce::int64 total = peaks->length;
    auto sampleAt = [&] (double x) { return s0 + (x - area.getX()) * spp; };

    // a band per channel, each with its centre line
    std::vector<Band> bands;
    const int bandH = area.getHeight() / ch;
    for (int c = 0; c < ch; ++c)
    {
        auto r = juce::Rectangle<int> (area.getX(), area.getY() + c * bandH, area.getWidth(), c == ch - 1 ? area.getHeight() - c * bandH : bandH);
        const float half = r.getHeight() * 0.5f;
        bands.push_back ({ r, (float) r.getY() + half, (half - 1.0f) * gain });
        g.setColour (look.centre);
        g.fillRect (vis.getX(), r.getY() + (int) half, vis.getWidth(), 1);
        if (c > 0)
        {
            g.setColour (juce::Colours::white.withAlpha (0.06f));
            g.fillRect (vis.getX(), r.getY(), vis.getWidth(), 1);
        }
    }

    // Zoomed in to the samples themselves: a line through them (and a dot on each when they're far apart).
    if (spp < 1.0)
    {
        const auto i0 = std::max ((juce::int64) 0, (juce::int64) std::floor (sampleAt (vis.getX())) - 1);
        const auto i1 = std::min (total - 1, (juce::int64) std::ceil (sampleAt (vis.getRight())) + 1);
        juce::AudioBuffer<float> buf;
        if (i1 < i0 || ! wp.readSamples (file, i0, (int) (i1 - i0 + 1), buf))
            return true;
        auto xOf = [&] (juce::int64 i) { return (float) (area.getX() + (i - s0) / spp); };
        const bool dots = 1.0 / spp >= 6.0;
        for (int c = 0; c < std::min (ch, buf.getNumChannels()); ++c)
        {
            auto& b = bands[(size_t) c];
            auto* x = buf.getReadPointer (c);
            juce::Path line, fill;
            fill.startNewSubPath (xOf (i0), b.centre);
            for (juce::int64 i = i0; i <= i1; ++i)
            {
                const float px = xOf (i), py = b.y (x[i - i0]);
                if (i == i0) line.startNewSubPath (px, py); else line.lineTo (px, py);
                fill.lineTo (px, py);
            }
            fill.lineTo (xOf (i1), b.centre);
            fill.closeSubPath();
            g.setColour (look.peak.withMultipliedAlpha (0.45f));
            g.fillPath (fill);
            g.setColour (look.rms);
            g.strokePath (line, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            if (dots)
                for (juce::int64 i = i0; i <= i1; ++i)
                {
                    const float v = x[i - i0];
                    g.setColour (std::abs (v) >= 0.999f ? juce::Colour (0xffe5484d) : look.rms);
                    g.fillEllipse (juce::Rectangle<float> (3.4f, 3.4f).withCentre ({ xOf (i), b.y (v) }));
                }
        }
        return true;
    }

    // Otherwise a column per pixel: lowest, highest and RMS of the samples under it.
    const int n = vis.getWidth();
    std::vector<Column> cols ((size_t) (n * ch));
    if (spp >= Peaks::fineBin)
    {
        const bool coarse = spp >= Peaks::coarseBin * 1.5;
        const int bin = coarse ? Peaks::coarseBin : Peaks::fineBin;
        const auto& d = coarse ? peaks->coarse : peaks->fine;
        const int nb = peaks->bins (coarse);
        for (int i = 0; i < n; ++i)
        {
            const double a = sampleAt (vis.getX() + i), b = sampleAt (vis.getX() + i + 1);
            if (b <= 0.0 || a >= (double) total) continue;
            const int b0 = juce::jlimit (0, nb - 1, (int) (std::max (0.0, a) / bin));
            const int b1 = juce::jlimit (b0 + 1, nb, (int) std::ceil (std::min ((double) total, b) / bin));
            for (int c = 0; c < ch; ++c)
            {
                int lo = 32767, hi = -32767;
                double sumSq = 0.0;
                for (int k = b0; k < b1; ++k)
                {
                    auto* s = &d[(size_t) ((k * ch + c) * 3)];
                    lo = std::min (lo, (int) s[0]);
                    hi = std::max (hi, (int) s[1]);
                    sumSq += (double) s[2] * s[2];
                }
                auto& col = cols[(size_t) (i * ch + c)];
                col = { lo / 32767.0f, hi / 32767.0f, (float) std::sqrt (sumSq / (b1 - b0)) / 32767.0f, true, hi >= 32700 || lo <= -32700 };
            }
        }
    }
    else
    {
        // closer than the stored levels go: straight from the file
        const auto r0 = std::max ((juce::int64) 0, (juce::int64) std::floor (sampleAt (vis.getX())));
        const auto r1 = std::min (total, (juce::int64) std::ceil (sampleAt (vis.getRight())) + 1);
        juce::AudioBuffer<float> buf;
        if (r1 <= r0 || ! wp.readSamples (file, r0, (int) (r1 - r0), buf))
            return true;
        for (int i = 0; i < n; ++i)
        {
            const double a = sampleAt (vis.getX() + i), b = sampleAt (vis.getX() + i + 1);
            const auto k0 = std::max (r0, (juce::int64) std::floor (a)), k1 = std::min (r1, std::max (k0 + 1, (juce::int64) std::ceil (b)));
            if (k0 >= r1 || b <= 0.0) continue;
            for (int c = 0; c < std::min (ch, buf.getNumChannels()); ++c)
            {
                auto* x = buf.getReadPointer (c);
                float lo = x[k0 - r0], hi = lo;
                double sumSq = 0.0;
                for (auto k = k0; k < k1; ++k)
                {
                    const float v = x[k - r0];
                    lo = std::min (lo, v); hi = std::max (hi, v);
                    sumSq += (double) v * v;
                }
                cols[(size_t) (i * ch + c)] = { lo, hi, (float) std::sqrt (sumSq / (double) (k1 - k0)), true, hi >= 0.999f || lo <= -0.999f };
            }
        }
    }

    for (int c = 0; c < ch; ++c)
        fillColumns (g, bands[(size_t) c], cols, ch, c, vis.getX(), look);
    return true;
}

void drawHits (juce::Graphics& g, juce::Rectangle<int> area, const std::vector<double>& hits,
               double start, double length, juce::Colour colour)
{
    const auto vis = g.getClipBounds().getIntersection (area);
    if (vis.isEmpty() || length <= 0.0 || hits.empty())
        return;
    const double pxPerSec = area.getWidth() / length;
    const double t0 = start + (vis.getX() - area.getX() - 1) / pxPerSec;
    const double t1 = start + (vis.getRight() - area.getX() + 1) / pxPerSec;

    juce::RectangleList<int> dots;
    const int firstY = vis.getY() + ((3 - (vis.getY() % 3)) % 3);      // every line dotted in step with the others
    std::optional<int> lastX;
    for (auto it = std::lower_bound (hits.begin(), hits.end(), t0); it != hits.end() && *it <= t1; ++it)
    {
        const int x = area.getX() + (int) std::floor ((*it - start) * pxPerSec);
        if (lastX && x - *lastX < 3) continue;             // zoomed far out: no solid blocks
        lastX = x;
        for (int y = firstY; y < vis.getBottom(); y += 3)
            dots.addWithoutMerging ({ x, y, 1, 1 });
    }
    g.setColour (colour);
    g.fillRectList (dots);
}
}
