#pragma once
#include "Core.h"

namespace obs::dsp
{
// Feed-forward compressor: stereo-linked peak detector (with an optional side-chain low cut),
// soft-knee gain computer and smooth attack / release in the log domain (Giannoulis et al. 2012).
class Compressor
{
public:
    struct Params { float thr = -20, ratio = 4, attMs = 10, relMs = 120, knee = 6, makeup = 0, mix = 1, scHz = 20; bool autoGain = false; };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        makeupS.prepare (sr, 30); mixS.prepare (sr, 20);
        makeupS.reset (makeupDb()); mixS.reset (p.mix);
        for (auto& f : sc) f.reset();
        gr = held = 0;
        set (p);
    }
    void set (const Params& np)
    {
        p = np;
        att = onePoleCoef (sr, std::max (0.05f, p.attMs));
        rel = onePoleCoef (sr, std::max (1.0f, p.relMs));
        for (auto& f : sc) f.set (Svf::highPass, sr, std::max (10.0f, p.scHz), 0.7071);
        makeupS.set (makeupDb());
        mixS.set (p.mix);
    }
    float makeupDb() const { return p.autoGain ? clampv (-p.thr * (1.0f - 1.0f / p.ratio) * 0.5f, 0.0f, 24.0f) : p.makeup; }

    // the static curve: output level (dB) for an input level (dB)
    float curve (float x) const
    {
        const float T = p.thr, R = p.ratio, K = p.knee, d = x - T;
        if (2.0f * d < -K) return x;
        if (K > 0.0f && 2.0f * std::abs (d) <= K) return x + (1.0f / R - 1.0f) * (d + K * 0.5f) * (d + K * 0.5f) / (2.0f * K);
        return T + d / R;
    }

    void process (float* const* ch, int numCh, int n)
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
            const float want = std::max (0.0f, xDb - curve (xDb));
            // smooth decoupled peak detector: holds peaks (release), then glides there (attack)
            held = std::max (want, rel * held + (1.0f - rel) * want);
            gr = held + att * (gr - held);
            maxGr = std::max (maxGr, gr);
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
    Smoothed makeupS, mixS;
    std::array<Svf, 2> sc;
};

//==============================================================================
// Look-ahead brickwall limiter: the gain is already down when a peak arrives, so nothing passes
// the ceiling. With true peak on, peaks between samples are found with a 4x interpolator.
class Limiter
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        D = std::max (1, (int) std::lround (0.0015 * sr));
        W = D + 2;      // one more than the average, so the far end of each inter-sample gap is covered too
        latency = D + tpDelay;   // (the audio waits D samples for the gain, plus the true-peak window)
        for (auto& l : audio) l.prepare (latency + 4);
        for (auto& l : hist) l.prepare (taps + 4);
        mins.assign ((size_t) W + 2, { 0, 1.0f });
        head = tail = 0; idx = 0;
        avg.assign ((size_t) D + 1, 1.0f); avgPos = 0; avgSum = (double) (D + 1);
        env = 1.0f;
        gainS.prepare (sr, 20); gainS.reset (dbToGain (gainDb));
        // 4x interpolation kernels (16 taps each, Blackman-windowed sinc)
        for (int ph = 1; ph < 4; ++ph)
        {
            double sum = 0;
            for (int k = 0; k < taps; ++k)
            {
                const double t = tpDelay - k - ph / 4.0;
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
    void setGainDb (float db)      { gainDb = db; gainS.set (dbToGain (db)); }
    void setCeilingDb (float db)   { ceiling = dbToGain (db); }
    void setRelease (float ms)     { relMs = ms; relCoef = onePoleCoef (sr, std::max (1.0f, ms)); }
    void setTruePeak (bool on)     { truePeak = on; }

    void process (float* const* ch, int numCh, int n)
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
                    for (int ph = 0; ph < 3; ++ph)
                    {
                        float y = 0;
                        for (int k = 0; k < taps; ++k) y += kern[ph][k] * hist[(size_t) c].tap (k);
                        pk = std::max (pk, std::abs (y) * 1.012f);     // a little margin for what 4x can't see
                    }
                peak = std::max (peak, pk);
            }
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
            for (int c = 0; c < numCh; ++c)
            {
                float y = audio[(size_t) c].tap (latency) * g;
                y = clampv (y, -ceiling, ceiling);              // safety net for rounding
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
    static constexpr int tpDelay = 8, taps = 16;
    double sr = 48000;
    int D = 72, W = 73, latency = 80;
    std::array<DelayLine, 2> audio, hist;
    std::vector<std::pair<long long, float>> mins;
    int head = 0, tail = 0;
    long long idx = 0;
    std::vector<float> avg;
    int avgPos = 0;
    double avgSum = 0;
    float env = 1, ceiling = 0.966f, relCoef = 0, relMs = 60, gainDb = 0;
    bool truePeak = true;
    float kern[3][16] {};
    Smoothed gainS;
};

//==============================================================================
// Noise gate with hysteresis (opens at the threshold, closes 4 dB below it), hold time and
// smooth fades in the dB domain; `range` is how far it turns down when closed.
class Gate
{
public:
    struct Params { float thr = -45, range = -60, attMs = 0.5f, holdMs = 30, relMs = 150; };
    void prepare (double sampleRate) { sr = sampleRate; det.prepare (sr, 0.05, 25); gDb = p.range; holdLeft = 0; open = false; set (p); }
    void set (const Params& np)
    {
        p = np;
        att = onePoleCoef (sr, std::max (0.01f, p.attMs));
        rel = onePoleCoef (sr, std::max (1.0f, p.relMs));
    }
    void process (float* const* ch, int numCh, int n)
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
            const float g = gDb <= -119.0f ? 0.0f : dbToGain (gDb);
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
    float att = 0, rel = 0, gDb = -60;
    int holdLeft = 0;
    bool open = false;
};
} // namespace obs::dsp
