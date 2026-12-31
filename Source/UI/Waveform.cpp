#include "Waveform.h"

namespace Waveform
{
using Peaks = WavePeaks::Peaks;

namespace
{
    struct Column { float lo = 0, hi = 0, rms = 0; bool valid = false, clipped = false; };

    float shaped (float v, bool fuller)               { return Waveform::shapedLevel (v, fuller); }
}

bool draw (juce::Graphics& g, juce::Rectangle<int> area, WavePeaks& wp, const juce::File& file,
           double start, double length, float gain, const Style& st)
{
    auto peaks = wp.peaksFor (file);
    if (peaks == nullptr)
        return false;
    const auto vis = g.getClipBounds().getIntersection (area);
    if (vis.isEmpty() || length <= 0.0 || area.getHeight() < 3)
        return true;

    const int fileCh = peaks->channels, ch = st.split ? fileCh : 1;      // channels in the file / bands drawn
    const double sr = peaks->sampleRate;
    const double spp = length * sr / area.getWidth();          // file samples in one pixel
    const double s0 = start * sr;                              // file sample at area's left edge
    const juce::int64 total = peaks->length;
    if (total <= 0)
        return true;                                           // a file that couldn't be read: nothing to draw
    auto sampleAt = [&] (double x) { return s0 + (x - area.getX()) * spp; };
    auto fadeAt = [&] (double x) { return st.gainAt ? (float) st.gainAt (sampleAt (x) / sr) : 1.0f; };

    // a band per channel drawn, each with its centre line
    struct Band { juce::Rectangle<int> r; float centre, scale; };
    std::vector<Band> bands;
    const int bandH = area.getHeight() / ch;
    for (int c = 0; c < ch; ++c)
    {
        auto r = juce::Rectangle<int> (area.getX(), area.getY() + c * bandH, area.getWidth(), c == ch - 1 ? area.getHeight() - c * bandH : bandH);
        const float half = r.getHeight() * 0.5f;
        bands.push_back ({ r, (float) r.getY() + half, half * st.height });
        g.setColour (st.mid);
        g.fillRect (vis.getX(), r.getY() + (int) half, vis.getWidth(), 1);
    }
    auto yOf = [&] (const Band& b, float v) { return juce::jlimit ((float) b.r.getY(), (float) b.r.getBottom(), b.centre - shaped (v, st.fuller) * b.scale); };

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
        for (int c = 0; c < ch; ++c)
        {
            auto& b = bands[(size_t) c];
            auto value = [&] (juce::int64 i)
            {
                float v = buf.getSample (juce::jmin (c, buf.getNumChannels() - 1), (int) (i - i0));
                if (! st.split && buf.getNumChannels() > 1)      // both channels in one band: the one further from silence
                {
                    const float v2 = buf.getSample (1, (int) (i - i0));
                    if (std::abs (v2) > std::abs (v)) v = v2;
                }
                return v * gain * fadeAt (xOf (i));
            };
            juce::Path line;
            for (juce::int64 i = i0; i <= i1; ++i)
                if (i == i0) line.startNewSubPath (xOf (i), yOf (b, value (i))); else line.lineTo (xOf (i), yOf (b, value (i)));
            juce::Path fill (line);
            fill.lineTo (xOf (i1), b.centre);
            fill.lineTo (xOf (i0), b.centre);
            fill.closeSubPath();
            g.setColour (st.wave.withMultipliedAlpha (0.4f));
            g.fillPath (fill);
            g.setColour (st.wave);
            g.strokePath (line, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            if (dots)
                for (juce::int64 i = i0; i <= i1; ++i)
                {
                    const float v = value (i);
                    g.setColour (std::abs (v) >= 0.995f ? juce::Colour (0xffe5484d) : st.wave);
                    g.fillEllipse (juce::Rectangle<float> (3.4f, 3.4f).withCentre ({ xOf (i), yOf (b, v) }));
                }
        }
        return true;
    }

    // Otherwise a column per physical pixel (as sharp as the screen, scaled or not): the lowest and highest sample
    // under it and their average level (RMS). Drawn as smooth outlines: the peaks in a lighter shade, the body of the
    // sound (its average level) solid on top.
    const float scale = juce::jlimit (1.0f, 4.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const double colW = 1.0 / scale;                                // a column's width in (logical) pixels
    // The columns sit on one grid for the whole area (from its left edge), and a few beyond what's being drawn are
    // worked out too: a part redrawn in pieces (a playhead strip, a selection) looks exactly like one drawn whole,
    // with no seams where the pieces meet.
    const int radius = juce::jmax (1, (int) std::round (scale));            // (the smoothing below reaches this far)
    const int allCols = juce::jmax (1, (int) std::ceil (area.getWidth() * scale));
    const int c0 = juce::jmax (0, (int) std::floor ((vis.getX() - area.getX()) * scale) - radius - 2);
    const int c1 = juce::jmin (allCols, (int) std::ceil ((vis.getRight() - area.getX()) * scale) + radius + 2);
    const int n = juce::jmax (1, c1 - c0);
    const double spc = spp * colW;                                  // file samples in one column
    auto colX = [&] (int i) { return area.getX() + (c0 + i) * colW; };
    std::vector<Column> cols ((size_t) (n * fileCh));
    if (spc >= Peaks::fineBin)
    {
        const bool coarse = spc >= Peaks::coarseBin * 1.5;
        const int bin = coarse ? Peaks::coarseBin : Peaks::fineBin;
        const auto& d = coarse ? peaks->coarse : peaks->fine;
        const int nb = peaks->bins (coarse);
        for (int i = 0; i < n; ++i)
        {
            const double a = sampleAt (colX (i)), b = sampleAt (colX (i + 1));
            if (b <= 0.0 || a >= (double) total) continue;
            const int b0 = juce::jlimit (0, nb - 1, (int) (std::max (0.0, a) / bin));
            const int b1 = juce::jlimit (b0 + 1, nb, (int) std::ceil (std::min ((double) total, b) / bin));
            for (int c = 0; c < fileCh; ++c)
            {
                int lo = 32767, hi = -32767;
                double sq = 0;
                for (int k = b0; k < b1; ++k)
                {
                    auto* q = &d[(size_t) ((k * fileCh + c) * 3)];
                    lo = std::min (lo, (int) q[0]);
                    hi = std::max (hi, (int) q[1]);
                    sq += (double) q[2] * q[2];
                }
                const float rms = (float) (std::sqrt (sq / (b1 - b0)) / 32767.0);
                cols[(size_t) (i * fileCh + c)] = { lo / 32767.0f, hi / 32767.0f, rms, true, hi >= 32600 || lo <= -32600 };
            }
        }
    }
    else
    {
        // closer than the stored levels go: straight from the file
        const auto r0 = std::max ((juce::int64) 0, (juce::int64) std::floor (sampleAt (colX (0))));
        const auto r1 = std::min (total, (juce::int64) std::ceil (sampleAt (colX (n))) + 1);
        juce::AudioBuffer<float> buf;
        if (r1 <= r0 || ! wp.readSamples (file, r0, (int) (r1 - r0), buf))
            return true;
        for (int i = 0; i < n; ++i)
        {
            const double a = sampleAt (colX (i)), b = sampleAt (colX (i + 1));
            const auto k0 = std::max (r0, (juce::int64) std::floor (a)), k1 = std::min (r1, std::max (k0 + 1, (juce::int64) std::ceil (b)));
            if (k0 >= r1 || b <= 0.0) continue;
            for (int c = 0; c < std::min (fileCh, buf.getNumChannels()); ++c)
            {
                auto* x = buf.getReadPointer (c);
                float lo = x[k0 - r0], hi = lo;
                double sq = 0;
                for (auto k = k0; k < k1; ++k) { const float v = x[k - r0]; lo = std::min (lo, v); hi = std::max (hi, v); sq += (double) v * v; }
                cols[(size_t) (i * fileCh + c)] = { lo, hi, (float) std::sqrt (sq / (double) (k1 - k0)), true, hi >= 0.995f || lo <= -0.995f };
            }
        }
    }

    {
        // the outline drawn from overlapping windows: each column also sees its neighbours (about a pixel each side),
        // so the edge is smooth instead of jumping up and down from one column to the next; the body is averaged
        std::vector<Column> smooth (cols.size());
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < fileCh; ++c)
            {
                Column out;
                double rsum = 0; int rn = 0;
                for (int k = juce::jmax (0, i - radius); k <= juce::jmin (n - 1, i + radius); ++k)
                {
                    auto& o = cols[(size_t) (k * fileCh + c)];
                    if (! o.valid) continue;
                    out.lo = out.valid ? juce::jmin (out.lo, o.lo) : o.lo;
                    out.hi = out.valid ? juce::jmax (out.hi, o.hi) : o.hi;
                    out.valid = true;
                    rsum += (double) o.rms * o.rms; ++rn;
                }
                auto& self = cols[(size_t) (i * fileCh + c)];
                if (! self.valid) continue;                  // (no data here: none drawn, however near the neighbours)
                out.rms = rn > 0 ? (float) std::sqrt (rsum / rn) : 0.0f;
                out.clipped = self.clipped;
                // the outline: between this column's own peak and its neighbours' (a max filter alone makes it fat)
                out.hi = 0.5f * (out.hi + self.hi);
                out.lo = 0.5f * (out.lo + self.lo);
                smooth[(size_t) (i * fileCh + c)] = out;
            }
        cols.swap (smooth);
    }
    const float minThick = 1.0f / scale;                            // silence still shows: one screen pixel
    for (int c = 0; c < ch; ++c)
    {
        auto& b = bands[(size_t) c];
        juce::Path peaksPath, bodyPath;
        juce::RectangleList<float> clips;
        std::vector<juce::Point<float>> top, bottom, bodyTop, bodyBottom;     // one run of columns with sound data
        auto closeRun = [&]
        {
            if (! top.empty())
            {
                auto add = [] (juce::Path& p, const std::vector<juce::Point<float>>& upper, const std::vector<juce::Point<float>>& lower)
                {
                    p.startNewSubPath (upper.front());
                    for (size_t k = 1; k < upper.size(); ++k) p.lineTo (upper[k]);
                    for (size_t k = lower.size(); k-- > 0;) p.lineTo (lower[k]);
                    p.closeSubPath();
                };
                add (peaksPath, top, bottom);
                add (bodyPath, bodyTop, bodyBottom);
            }
            top.clear(); bottom.clear(); bodyTop.clear(); bodyBottom.clear();
        };
        for (int i = 0; i < n; ++i)
        {
            Column col;
            if (st.split) col = cols[(size_t) (i * fileCh + c)];
            else
                for (int k = 0; k < fileCh; ++k)
                {
                    auto& o = cols[(size_t) (i * fileCh + k)];
                    if (! o.valid) continue;
                    col = col.valid ? Column { std::min (col.lo, o.lo), std::max (col.hi, o.hi), std::max (col.rms, o.rms), true, col.clipped || o.clipped } : o;
                }
            if (! col.valid) { closeRun(); continue; }
            const float x0 = (float) colX (i), x1 = (float) colX (i + 1), xm = (x0 + x1) * 0.5f;
            const float fade = fadeAt (xm);
            float yh = yOf (b, col.hi * gain * fade), yl = yOf (b, col.lo * gain * fade);
            if (yl - yh < minThick) { auto m = (yh + yl) * 0.5f; yh = m - minThick * 0.5f; yl = m + minThick * 0.5f; }
            const float r = col.rms * gain * fade;
            float rt = juce::jlimit (yh, yl, yOf (b, r)), rb = juce::jlimit (yh, yl, yOf (b, -r));
            if (rb - rt < minThick) { auto m = juce::jlimit (yh, yl, b.centre); rt = juce::jmax (yh, m - minThick * 0.5f); rb = juce::jmin (yl, m + minThick * 0.5f); }
            if (top.empty())                                        // a run starts at its first column's left edge
            {
                top.push_back ({ x0, yh }); bottom.push_back ({ x0, yl });
                bodyTop.push_back ({ x0, rt }); bodyBottom.push_back ({ x0, rb });
            }
            top.push_back ({ xm, yh }); bottom.push_back ({ xm, yl });
            bodyTop.push_back ({ xm, rt }); bodyBottom.push_back ({ xm, rb });
            if (i == n - 1 || ! cols[(size_t) ((i + 1) * fileCh + (st.split ? c : 0))].valid)   // and ends at its last one's right edge
            {
                top.push_back ({ x1, yh }); bottom.push_back ({ x1, yl });
                bodyTop.push_back ({ x1, rt }); bodyBottom.push_back ({ x1, rb });
            }
            if (col.clipped && fade > 0.98f)
            {
                clips.addWithoutMerging ({ x0, (float) b.r.getY(), (float) colW, 3.0f });
                clips.addWithoutMerging ({ x0, (float) b.r.getBottom() - 3.0f, (float) colW, 3.0f });
            }
        }
        closeRun();
        // the peaks solid (smoothed edges: crisp without an outline), the body of the sound (its average level)
        // lighter on top
        g.setColour (st.wave.withMultipliedAlpha (0.9f));
        g.fillPath (peaksPath);
        g.setColour (st.wave.brighter (0.35f));
        g.fillPath (bodyPath);
        if (! clips.isEmpty())
        {
            g.setColour (juce::Colour (0xffe5484d));
            g.fillRectList (clips);
        }
    }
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
