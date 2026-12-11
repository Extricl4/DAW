#pragma once
#include "Core.h"

namespace obs::dsp
{
// Feed-forward compressor: stereo-linked peak detector (with an optional side-chain low cut),
// soft-knee gain computer and smooth attack / release in the log domain (Giannoulis et al. 2012).
// The gain reduction holds its peak for a moment before releasing, so it doesn't ripple inside each
// cycle of a bass note (that ripple is distortion); threshold, ratio and knee glide when moved.
class Compressor
{
public:
    struct Params { float thr = -20, ratio = 4, attMs = 10, relMs = 120, knee = 6, makeup = 0, mix = 1, scHz = 20; bool autoGain = false; };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        makeupS.prepare (sr, 30); mixS.prepare (sr, 20); thrS.prepare (sr, 20); slopeS.prepare (sr, 20); kneeS.prepare (sr, 20);
        hold.assign ((size_t) (0.016 * sr) + 4, { 0, 0.0f });
        hHead = hTail = 0; idx = 0;
        for (auto& f : sc) f.reset();
        gr = held = 0;
        set (p);
        makeupS.reset (makeupDb()); mixS.reset (p.mix); thrS.reset (p.thr); slopeS.reset (1.0f / p.ratio); kneeS.reset (p.knee);
    }
    void reset() { gr = held = 0; hHead = hTail = 0; idx = 0; for (auto& f : sc) f.reset(); }
    void set (const Params& np)
    {
        p = np;
        att = onePoleCoef (sr, std::max (0.05f, p.attMs));
        rel = onePoleCoef (sr, std::max (1.0f, p.relMs));
        holdN = std::max (1, (int) (clampv (p.relMs * 0.4f, 2.0f, 15.0f) * 0.001f * (float) sr));
        for (auto& f : sc) f.set (Svf::highPass, sr, std::max (10.0f, p.scHz), 0.7071);
        makeupS.set (makeupDb());
        mixS.set (p.mix);
        thrS.set (p.thr); slopeS.set (1.0f / std::max (1.0f, p.ratio)); kneeS.set (p.knee);
    }
    float makeupDb() const { return p.autoGain ? clampv (-p.thr * (1.0f - 1.0f / p.ratio) * 0.5f, 0.0f, 24.0f) : p.makeup; }

    // the static curve: output level (dB) for an input level (dB)
    float curve (float x) const { return curve (x, p.thr, 1.0f / std::max (1.0f, p.ratio), p.knee); }
    static float curve (float x, float T, float slope, float K)
    {
        const float d = x - T;
        if (2.0f * d < -K) return x;
        if (K > 0.0f && 2.0f * std::abs (d) <= K) return x + (slope - 1.0f) * (d + K * 0.5f) * (d + K * 0.5f) / (2.0f * K);
        return T + d * slope;
    }

    // grOut (optional): the gain reduction of every sample, in dB
    void process (float* const* ch, int numCh, int n, float* grOut = nullptr)
    {
        numCh = std::min (numCh, 2);
        const bool useSc = p.scHz > 20.5f;
        float peakIn = 0, peakOut = 0, maxGr = 0;
        for (int i = 0; i < n; ++i)
        {
            float det = 0;
            for (int c = 0; c < numCh; ++c)
            {
                const float x = ch[c][i];
                peakIn = std::max (peakIn, std::abs (x));
                det = std::max (det, std::abs (useSc ? sc[(size_t) c].process (x) : x));
            }
            const float xDb = gainToDb (det);
            const float T = thrS.next(), sl = slopeS.next(), K = kneeS.next();
            const float want = std::max (0.0f, xDb - curve (xDb, T, sl, K));
            // the most reduction wanted over the last few ms (a sliding maximum)
            const int cap = (int) hold.size();
            while (hTail != hHead && hold[(size_t) ((hTail - 1 + cap) % cap)].second <= want) hTail = (hTail - 1 + cap) % cap;
            hold[(size_t) hTail] = { idx, want };
            hTail = (hTail + 1) % cap;
            while (hold[(size_t) hHead].first <= idx - holdN) hHead = (hHead + 1) % cap;
            const float w = hold[(size_t) hHead].second;
            ++idx;
            // smooth decoupled peak detector: holds peaks (release), then glides there (attack)
            held = std::max (w, rel * held + (1.0f - rel) * w);
            gr = held + att * (gr - held);
            maxGr = std::max (maxGr, gr);
            if (grOut != nullptr) grOut[i] = gr;
            const float g = dbToGain (makeupS.next() - gr), m = mixS.next();
            const float k = m * g + (1.0f - m);
            for (int c = 0; c < numCh; ++c)
            {
                const float y = ch[c][i] * k;
                ch[c][i] = y;
                peakOut = std::max (peakOut, std::abs (y));
            }
        }
        meterIn = gainToDb (peakIn); meterOut = gainToDb (peakOut); meterGr = maxGr;
    }

    float meterIn = -100, meterOut = -100, meterGr = 0;     // last block: peaks (dBFS) and the most gain reduction (dB)

private:
    double sr = 48000;
    Params p;
    float att = 0, rel = 0, gr = 0, held = 0;
    Smoothed makeupS, mixS, thrS, slopeS, kneeS;
    std::array<Svf, 2> sc;
    std::vector<std::pair<long long, float>> hold;
    int hHead = 0, hTail = 0, holdN = 1;
    long long idx = 0;
};

//==============================================================================
// Look-ahead brickwall limiter: the gain is already down when a peak arrives, so nothing passes
// the ceiling. With true peak on, peaks between samples are found with a 4x interpolator. After a peak
// the gain holds a few ms before releasing, so bass notes aren't distorted by the gain riding each cycle.
class Limiter
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        D = std::max (1, (int) std::lround (0.0015 * sr));
        latency = D + tpDelay;   // (the audio waits D samples for the gain, plus the true-peak window)
        for (auto& l : audio) l.prepare (latency + 4);
        for (auto& l : hist) l.prepare (taps + 4);
        ceilS.prepare (sr, 20); ceilS.reset (ceilS.target > 0.0f ? ceilS.target : ceiling); ceiling = ceilS.cur;
        ceilHist.prepare (latency + 4);
        for (int i = 0; i < latency + 4; ++i) ceilHist.push (ceiling);
        mins.assign ((size_t) (D + 2 + (int) (0.013 * sr)) + 4, { 0, 1.0f });
        head = tail = 0; idx = 0;
        avg.assign ((size_t) D + 1, 1.0f); avgPos = 0; avgSum = (double) (D + 1);
        env = 1.0f;
        gainS.prepare (sr, 20); gainS.reset (dbToGain (gainDb));
        // 8x interpolation kernels (16 taps each, Blackman-windowed sinc)
        for (int ph = 1; ph < phases; ++ph)
        {
            double sum = 0;
            for (int k = 0; k < taps; ++k)
            {
                const double t = tpDelay - k - ph / (double) phases;
                const double sinc = std::abs (t) < 1e-9 ? 1.0 : std::sin (pi * t) / (pi * t);
                const double w = 0.42 + 0.5 * std::cos (pi * t / (tpDelay + 0.5)) + 0.08 * std::cos (2 * pi * t / (tpDelay + 0.5));
                kern[ph - 1][k] = (float) (sinc * w);
                sum += sinc * w;
            }
            for (int k = 0; k < taps; ++k) kern[ph - 1][k] = (float) (kern[ph - 1][k] / sum);
        }
        setRelease (relMs);
    }
    int latencySamples() const { return latency; }
    void reset()
    {
        for (auto& l : audio) l.reset();
        for (auto& l : hist) l.reset();
        ceilHist.reset();
        for (int i = 0; i < latency + 4; ++i) ceilHist.push (ceiling);
        head = tail = 0; idx = 0;
        std::fill (avg.begin(), avg.end(), 1.0f); avgPos = 0; avgSum = (double) avg.size();
        env = 1.0f;
    }
    float gainNowDb() const        { return gainToDb (gainS.cur); }
    void setGainDb (float db)      { gainDb = db; gainS.set (dbToGain (db)); }
    void setCeilingDb (float db)   { ceilS.set (dbToGain (db)); }
    void setRelease (float ms)
    {
        relMs = ms;
        relCoef = onePoleCoef (sr, std::max (1.0f, ms));
        // the window covers the look-ahead, one more sample for the far end of each inter-sample gap, and the hold
        W = D + 2 + (int) (clampv (ms * 0.2f, 0.0f, 12.0f) * 0.001f * (float) sr);
    }
    void setTruePeak (bool on)     { truePeak = on; }

    // grOut (optional): the gain reduction of every sample, in dB
    void process (float* const* ch, int numCh, int n, float* grOut = nullptr)
    {
        numCh = std::min (numCh, 2);
        float minG = 1.0f, peakOut = 0;
        for (int i = 0; i < n; ++i)
        {
            const float pre = gainS.next();
            float peak = 0;
            for (int c = 0; c < numCh; ++c)
            {
                const float x = ch[c][i] * pre;
                hist[(size_t) c].push (x);
                audio[(size_t) c].push (x);
                float pk = std::abs (hist[(size_t) c].tap (tpDelay));
                if (truePeak)
                    for (int ph = 0; ph < phases - 1; ++ph)
                    {
                        float y = 0;
                        for (int k = 0; k < taps; ++k) y += kern[ph][k] * hist[(size_t) c].tap (k);
                        pk = std::max (pk, std::abs (y) * 1.006f);     // a little margin for what 8x can't see
                    }
                peak = std::max (peak, pk);
            }
            ceiling = ceilS.next();
            ceilHist.push (ceiling);
            const float need = peak > ceiling ? ceiling / peak : 1.0f;
            // the smallest gain needed anywhere in the next W samples (monotonic queue)
            while (tail != head && mins[(size_t) ((tail - 1 + (int) mins.size()) % (int) mins.size())].second >= need)
                tail = (tail - 1 + (int) mins.size()) % (int) mins.size();
            mins[(size_t) tail] = { idx, need };
            tail = (tail + 1) % (int) mins.size();
            while (mins[(size_t) head].first <= idx - W) head = (head + 1) % (int) mins.size();
            const float m = mins[(size_t) head].second;
            ++idx;
            env = m < env ? m : m + relCoef * (env - m);
            // average over W samples: a smooth ramp that still reaches the needed gain in time
            avgSum += (double) env - (double) avg[(size_t) avgPos];
            avg[(size_t) avgPos] = env;
            avgPos = (avgPos + 1) % (D + 1);
            const float g = (float) (avgSum / (D + 1));
            minG = std::min (minG, g);
            if (grOut != nullptr) grOut[i] = -gainToDb (g);
            for (int c = 0; c < numCh; ++c)
            {
                // safety net for rounding, at the ceiling this sample was planned for
                const float cl = ceilHist.tap (latency);
                float y = audio[(size_t) c].tap (latency) * g;
                y = clampv (y, -cl, cl);
                ch[c][i] = y;
                peakOut = std::max (peakOut, std::abs (y));
            }
            if ((idx & 4095) == 0) { avgSum = 0; for (auto v : avg) avgSum += v; }   // no drift
        }
        meterGr = -gainToDb (minG);
        meterOut = gainToDb (peakOut);
    }

    float meterGr = 0, meterOut = -100;

private:
    static constexpr int tpDelay = 8, taps = 16, phases = 8;
    double sr = 48000;
    int D = 72, W = 73, latency = 80;
    std::array<DelayLine, 2> audio, hist;
    DelayLine ceilHist;
    std::vector<std::pair<long long, float>> mins;
    int head = 0, tail = 0;
    long long idx = 0;
    std::vector<float> avg;
    int avgPos = 0;
    double avgSum = 0;
    float env = 1, ceiling = 0.966f, relCoef = 0, relMs = 60, gainDb = 0;
    bool truePeak = true;
    float kern[phases - 1][taps] {};
    Smoothed gainS, ceilS;
};

//==============================================================================
// Noise gate with hysteresis (opens at the threshold, closes 4 dB below it), hold time and
// smooth fades in the dB domain; `range` is how far it turns down when closed.
class Gate
{
public:
    struct Params { float thr = -45, range = -60, attMs = 0.5f, holdMs = 30, relMs = 150; };
    void prepare (double sampleRate) { sr = sampleRate; det.prepare (sr, 0.05, 25); set (p); soft = onePoleCoef (sr, 0.4); reset(); }
    void reset() { det.reset(); gDb = p.range <= -79.5f ? -120.0f : p.range; holdLeft = 0; open = false; gLin = 0; }
    void set (const Params& np)
    {
        p = np;
        att = onePoleCoef (sr, std::max (0.01f, p.attMs));
        rel = onePoleCoef (sr, std::max (1.0f, p.relMs));
    }
    // gainOut (optional): how far every sample was turned down, in dB (>= 0)
    void process (float* const* ch, int numCh, int n, float* gainOut = nullptr)
    {
        numCh = std::min (numCh, 2);
        const float floorDb = p.range <= -79.5f ? -120.0f : p.range;
        float peakIn = 0;
        for (int i = 0; i < n; ++i)
        {
            float x = 0;
            for (int c = 0; c < numCh; ++c) x = std::max (x, std::abs (ch[c][i]));
            peakIn = std::max (peakIn, x);
            const float lvl = gainToDb (det.process (x));
            if (lvl > p.thr) { open = true; holdLeft = (int) (p.holdMs * 0.001 * sr); }
            else if (lvl < p.thr - 4.0f)
            {
                if (holdLeft > 0) --holdLeft;
                else open = false;
            }
            const float target = open ? 0.0f : floorDb;
            gDb = target > gDb ? target + att * (gDb - target) : target + rel * (gDb - target);
            // (a last gentle smoothing, so even the start of a fade has no corner)
            gLin = (gDb <= -119.0f ? 0.0f : dbToGain (gDb)) + soft * (gLin - (gDb <= -119.0f ? 0.0f : dbToGain (gDb)));
            const float g = gLin;
            if (gainOut != nullptr) gainOut[i] = -gDb;
            for (int c = 0; c < numCh; ++c) ch[c][i] *= g;
        }
        meterIn = gainToDb (peakIn);
        meterGain = gDb;
        meterOpen = open;
    }
    float meterIn = -100, meterGain = 0;
    bool meterOpen = false;

private:
    double sr = 48000;
    Params p;
    Follower det;
    float att = 0, rel = 0, gDb = -60, soft = 0, gLin = 0;
    int holdLeft = 0;
    bool open = false;
};
} // namespace obs::dsp
