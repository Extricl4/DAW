#pragma once
#include "Core.h"

namespace obs::dsp
{
// Algorithmic reverb: pre-delay, early reflections, a 4-step multichannel diffuser and a 16-line feedback delay
// network (Householder matrix) with modulated lines and frequency-dependent decay (Jot absorption filters), so
// the decay time is right at low and high frequencies (and Bass makes the low end ring longer or shorter).
// Room, Chamber, Hall, Cathedral and Plate use different line lengths and reflection patterns. Duck turns the
// reverb down while you play and lets it bloom in the gaps. Every setting glides or crossfades: turning a knob
// while it plays never clicks, and switching the space fades the reverb out, changes it and fades it back in.
class Reverb
{
public:
    enum Mode { room, hall, plate, chamber, cathedral };    // (in this order for saved settings; shown Room, Chamber, Hall, Cathedral, Plate)
    static constexpr int numModes = 5;
    struct Params
    {
        int mode = hall;
        float size = 0.55f, decay = 2.4f, preMs = 12, damp = 7500, mix = 0.3f;
        float depth = 0.25f, rate = 0.6f, diffusion = 0.8f, early = 0.5f, width = 1.0f, lowCut = 120, highCut = 16000;
        float bass = 1.0f, duck = 0.0f;
        bool freeze = false;
    };
    static constexpr int N = 16, steps = 4, erTaps = 10;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        const double maxScale = 1.6;
        for (auto& d : pre) d.prepare ((int) (0.26 * sr) + 8);
        for (auto& d : erLine) d.prepare ((int) (0.12 * maxScale * sr) + 8);
        for (int s = 0; s < steps; ++s)
            for (int j = 0; j < 8; ++j) diff[s][j].prepare ((int) (0.03 * maxScale * sr) + 8);
        for (int j = 0; j < N; ++j) fdn[j].prepare ((int) ((0.19 * maxScale + 0.004) * sr) + 8);
        sizeS.prepare (sr, 120); mixS.prepare (sr, 25); widthS.prepare (sr, 25); earlyS.prepare (sr, 25); diffS.prepare (sr, 25);
        inGainS.prepare (sr, 15); wetGainS.prepare (sr, 40); decayS.prepare (sr, 60); dampS.prepare (sr, 60); depthS.prepare (sr, 80);
        lowS.prepare (sr, 40); highS.prepare (sr, 40); fadeS.prepare (sr, 18); bassS.prepare (sr, 60); duckS.prepare (sr, 40);
        ducker.prepare (sr);
        bassCoef = (float) std::exp (-2.0 * pi * 250.0 / sr);
        activeMode = p.mode;
        switching = false;
        loadMode();
        reset();
        set (p);
        snap();
    }

    void reset()
    {
        for (auto& d : pre) d.reset();
        clearSpace();
        for (auto& f : inLow) f.reset();
        for (auto& f : inHigh) f.reset();
        ducker.reset();
    }

    void set (const Params& np)
    {
        p = np;
        if (p.mode != activeMode && ! switching) { switching = true; fadeS.set (0.0f); }
        sizeS.set (scaleFor (p.size));
        mixS.set (p.mix);
        widthS.set (p.width);
        earlyS.set (activeMode == plate ? 0.0f : p.early * 1.4f);
        diffS.set (activeMode == plate ? 1.0f : p.diffusion);
        inGainS.set (p.freeze ? 0.0f : 1.0f);
        wetGainS.set (wetLevel (p.decay, activeMode));
        decayS.set (std::log (std::max (0.1f, p.decay)));
        dampS.set (std::log (clampv (p.damp, 500.0f, 24000.0f)));
        depthS.set (p.depth);
        lowS.set (std::log (clampv (p.lowCut, 20.0f, 2000.0f)));
        highS.set (std::log (clampv (p.highCut, 500.0f, 20000.0f)));
        bassS.set (std::log (clampv (p.bass, 0.25f, 4.0f)));
        duckS.set (clampv (p.duck, 0.0f, 1.0f));
        preTarget = (int) std::lround (clampv (p.preMs, 0.0f, 250.0f) * 0.001 * sr);
        for (int j = 0; j < N; ++j)
        {
            const double w = 2.0 * pi * p.rate * rateMul (j) / sr;
            rotC[j] = (float) std::cos (w); rotS[j] = (float) std::sin (w);
        }
    }

    // jump straight to the current settings (first start, no glide)
    void snap()
    {
        for (auto* s : { &sizeS, &mixS, &widthS, &earlyS, &diffS, &inGainS, &wetGainS, &decayS, &dampS, &depthS, &lowS, &highS, &bassS, &duckS }) s->reset (s->target);
        if (! switching) fadeS.reset (1.0f);
        preA = preB = preTarget; preFade = 1.0f;
        updateFilters();
        updateDecay();
    }

    void process (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            if (countdown-- <= 0)
            {
                countdown = 32;
                for (int k = 0; k < 32; ++k) { decayS.next(); dampS.next(); lowS.next(); highS.next(); bassS.next(); }
                updateDecay();
                updateFilters();
            }
            // switching the space: once faded out, change it (and start clean), then fade back in
            const float fade = fadeS.next();
            if (switching && fade < 1.0e-3f)
            {
                activeMode = p.mode;
                loadMode();
                clearSpace();
                earlyS.set (activeMode == plate ? 0.0f : p.early * 1.4f);
                diffS.set (activeMode == plate ? 1.0f : p.diffusion);
                wetGainS.set (wetLevel (p.decay, activeMode));
                updateDecay();
                switching = false;
                fadeS.set (1.0f);
            }
            const bool gliding = sizeS.moving();
            const float scale = sizeS.next();
            const float md = depthS.next() * depthMs * (float) (0.001 * sr);
            modDepthNow = md;
            const float dryIn[2] = { L[i], R[i] };
            const float ing = inGainS.next();
            // pre-delay: a change crossfades to the new time (no pitch sweep)
            if (preFade >= 1.0f && preTarget != preB) { preA = preB; preB = preTarget; preFade = 0.0f; }
            float x[2];
            for (int c = 0; c < 2; ++c)
            {
                pre[c].push (dryIn[c]);
                float v = preB == 0 ? dryIn[c] : pre[c].tap (preB);
                if (preFade < 1.0f)
                {
                    const float a = preA == 0 ? dryIn[c] : pre[c].tap (preA);
                    v = a + preFade * (v - a);
                }
                if (useLow) v = inLow[c].process (v);
                if (useHigh) v = inHigh[c].process (v);
                x[c] = v * ing;
            }
            if (preFade < 1.0f) preFade = std::min (1.0f, preFade + preStep);
            // early reflections
            float er[2] = { 0, 0 };
            const float eg = earlyS.next();
            for (int c = 0; c < 2; ++c)
            {
                erLine[c].push (x[c]);
                if (eg > 0.0001f)
                    for (int t = 0; t < erTaps; ++t)
                        er[c] += erGain[c][t] * (gliding ? erLine[c].read (erTime[c][t] * scale) : erLine[c].tap ((int) (erTime[c][t] * scale)));
                er[c] *= eg;
            }
            // diffusion: spread the input over 8 channels and smear it in time
            float u[8], up[8];
            for (int j = 0; j < 8; ++j) up[j] = u[j] = (j & 1 ? x[1] : x[0]) * (j & 4 ? -1.0f : 1.0f);
            for (int s = 0; s < steps; ++s)
            {
                float t[8];
                for (int j = 0; j < 8; ++j)
                {
                    diff[s][j].push (u[j]);
                    t[j] = (gliding ? diff[s][j].read (diffTime[s][j] * scale) : diff[s][j].tap ((int) (diffTime[s][j] * scale))) * diffSign[s][j];
                }
                for (int j = 0; j < 8; ++j) u[j] = t[(j * 3 + s + 1) & 7];
                hadamard8 (u);
            }
            const float dm = diffS.next();
            // the feedback network
            float y[N];
            for (int j = 0; j < N; ++j)
            {
                const float c = modC[j] * rotC[j] - modS[j] * rotS[j];
                modS[j] = modS[j] * rotC[j] + modC[j] * rotS[j];
                modC[j] = c;
                y[j] = fdn[j].read (lineLen[j] * scale + md * (modS[j] + 1.0f) + 2.0f);
            }
            if ((++renorm & 1023) == 0)
                for (int j = 0; j < N; ++j) { const float m = 1.0f / std::sqrt (modC[j] * modC[j] + modS[j] * modS[j]); modC[j] *= m; modS[j] *= m; }
            float fb[N], sum = 0;
            for (int j = 0; j < N; ++j)
            {
                lpState[j] = (1.0f - dampB[j]) * y[j] + dampB[j] * lpState[j];
                fb[j] = decayG[j] * lpState[j];
                // the low end's own decay (Bass): a low shelf at 250 Hz on what goes round again
                bassState[j] = (1.0f - bassCoef) * fb[j] + bassCoef * bassState[j];
                fb[j] += (bassK[j] - 1.0f) * bassState[j];
                sum += fb[j];
            }
            sum *= -2.0f / N;      // Householder reflection
            for (int j = 0; j < N; ++j)
            {
                const float in = up[j & 7] + dm * (u[j & 7] - up[j & 7]);
                fdn[j].push (fb[j] + sum + (j < 8 ? in : -in) * 0.3535534f);
            }
            float wl = 0, wr = 0;
            for (int j = 0; j < N; ++j) { wl += (j & 1 ? -y[j] : y[j]); wr += (j & 2 ? -y[j] : y[j]); }
            wl = wl * 0.25f + er[0];
            wr = wr * 0.25f + er[1];
            const float w = widthS.next();
            const float mid = 0.5f * (wl + wr), side = 0.5f * (wl - wr) * w;
            float wg = wetGainS.next() * fade;
            const float duck = duckS.next();
            if (duck > 1.0e-4f)
            {
                // Duck: the reverb steps back while you play (up to 18 dB) and blooms when you stop
                wg *= ducker.process (std::max (std::abs (dryIn[0]), std::abs (dryIn[1])), duck, 18.0f);
            }
            float dry, wet;
            equalPowerMix (mixS.next(), dry, wet);
            L[i] = dryIn[0] * dry + (mid + side) * wet * wg;
            R[i] = dryIn[1] * dry + (mid - side) * wet * wg;
        }
    }

    // the early reflections of a space (times in ms at Size 1.0 scale, gains), for drawing
    static void earlyPattern (int mode, int channel, float* ms, float* gains)
    {
        const float erScale = mode == hall ? 1.9f : mode == chamber ? 1.35f : mode == cathedral ? 3.0f : 1.0f;
        for (int t = 0; t < erTaps; ++t)
        {
            ms[t] = (3.1f + 3.6f * t + 2.4f * rnd (t * 7 + channel * 31)) * erScale;
            gains[t] = 0.42f * std::pow (0.84f, (float) t) * (rnd (t + channel * 17 + 900) > 0.4f ? 1.0f : -1.0f);
        }
    }
    static float scaleFor (float size)  { return 0.45f + 1.1f * clampv (size, 0.0f, 1.0f); }
    // how bright the tail stays: high-frequency decay time as a share of the decay time
    static double hfRatioFor (float damp, int mode)
    {
        const double byMode = mode == plate ? 1.2 : mode == chamber ? 1.1 : mode == cathedral ? 0.85 : 1.0;
        return clampv (std::pow (damp / 16000.0, 0.65) * byMode, 0.08, 1.0);
    }

private:
    static constexpr float depthMs = 1.5f;
    double sr = 48000;
    Params p;
    int activeMode = hall;
    bool switching = false;
    std::array<DelayLine, 2> pre, erLine;
    DelayLine diff[steps][8];
    DelayLine fdn[N];
    float lineLen[N] {}, decayG[N] {}, dampB[N] {}, lpState[N] {}, bassK[N] {}, bassState[N] {};
    float bassCoef = 0.97f;
    Ducker ducker;
    float diffTime[steps][8] {}, diffSign[steps][8] {};
    float erTime[2][erTaps] {}, erGain[2][erTaps] {};
    float modC[N] {}, modS[N] {}, rotC[N] {}, rotS[N] {};
    unsigned renorm = 0;
    float modDepthNow = 0;
    int countdown = 0;
    int preA = 0, preB = 0, preTarget = 0;
    float preFade = 1.0f, preStep = 0.001f;
    bool useLow = true, useHigh = true;
    Smoothed sizeS, mixS, widthS, earlyS, diffS, inGainS, wetGainS, decayS, dampS, depthS, lowS, highS, fadeS, bassS, duckS;
    std::array<Svf, 2> inLow, inHigh;

    static float rateMul (int j)    { return 0.78f + 0.5f * rnd (j + 300); }
    static float rnd (int i)        { const double s = std::sin (i * 12.9898 + 78.233) * 43758.5453; return (float) (s - std::floor (s)); }
    static float wetLevel (float decay, int mode)
    {
        static const float byMode[numModes] = { 0.817f, 0.93f, 0.773f, 0.847f, 0.998f };
        // (a plate's level grows faster with its decay than a room's, so it is evened out more)
        const int m = clampv (mode, 0, numModes - 1);
        return byMode[m] * std::pow (std::max (0.2f, decay) / 2.4f, m == plate ? -0.42f : -0.2f);
    }

    void clearSpace()
    {
        for (auto& d : erLine) d.reset();
        for (auto& row : diff) for (auto& d : row) d.reset();
        for (auto& d : fdn) d.reset();
        for (auto& s : lpState) s = 0;
        for (auto& s : bassState) s = 0;
        for (int j = 0; j < N; ++j) { modC[j] = (float) std::cos (j * 0.3927); modS[j] = (float) std::sin (j * 0.3927); }
    }

    void loadMode()
    {
        // line lengths (ms at Size 1.0): spread evenly in log between the shortest and longest, nudged off any pattern
        static const float lo[numModes] = { 17.3f, 39.1f, 11.9f, 23.3f, 61.3f }, hi[numModes] = { 53.9f, 117.7f, 41.3f, 71.9f, 181.7f };
        static const float diffTimes[numModes][steps] = { { 9.3f, 6.1f, 3.9f, 2.3f }, { 16.9f, 11.3f, 7.1f, 4.3f }, { 7.9f, 5.3f, 3.4f, 2.1f },
                                                          { 11.7f, 7.9f, 5.1f, 3.1f }, { 23.9f, 15.7f, 9.9f, 6.1f } };
        const int m = clampv (activeMode, 0, numModes - 1);
        for (int j = 0; j < N; ++j)
        {
            const float ms = lo[m] * std::pow (hi[m] / lo[m], (float) j / (N - 1)) * (1.0f + 0.045f * (rnd (j * 5 + m * 97) - 0.5f));
            lineLen[j] = (float) (ms * 0.001 * sr);
        }
        const float* dr = diffTimes[m];
        for (int s = 0; s < steps; ++s)
            for (int j = 0; j < 8; ++j)
            {
                diffTime[s][j] = (float) (dr[s] * (0.25 + 0.75 * rnd (s * 8 + j + m * 64)) * 0.001 * sr) + 2.0f;
                diffSign[s][j] = rnd (s * 8 + j + 500) > 0.5f ? 1.0f : -1.0f;
            }
        for (int c = 0; c < 2; ++c)
        {
            float ms[erTaps];
            earlyPattern (m, c, ms, erGain[c]);
            for (int t = 0; t < erTaps; ++t) erTime[c][t] = (float) (ms[t] * 0.001 * sr);
        }
    }

    void updateFilters()
    {
        const float lc = std::exp (lowS.cur), hc = std::exp (highS.cur);
        useLow = lc > 20.5f;
        useHigh = hc < 19900.0f;
        for (int c = 0; c < 2; ++c)
        {
            inLow[c].set (Svf::highPass, sr, std::max (20.0f, lc), 0.7071);
            inHigh[c].set (Svf::lowPass, sr, std::min (20000.0f, hc), 0.7071);
        }
        preStep = (float) (1.0 / (0.03 * sr));
    }

    void updateDecay()
    {
        if (p.freeze)
        {
            for (int j = 0; j < N; ++j) { decayG[j] = 0.99995f; dampB[j] = 0.0f; bassK[j] = 1.0f; }
            return;
        }
        const double rt = std::exp (decayS.cur) * rtCorrection;
        const double hfRatio = hfRatioFor (std::exp (dampS.cur), activeMode);
        const float scale = sizeS.cur;
        for (int j = 0; j < N; ++j)
        {
            const double len = (lineLen[j] * scale + modDepthNow + 2.0) / sr;
            const double gDc = std::pow (10.0, -3.0 * len / rt);
            const double gHf = std::pow (10.0, -3.0 * len / (rt * hfRatio));
            const double r = gHf / gDc;
            decayG[j] = (float) gDc;
            dampB[j] = (float) ((1.0 - r) / (1.0 + r));
            // the low end decays over Bass x the decay time
            const double gLow = std::pow (10.0, -3.0 * len / (rt * std::exp (bassS.cur)));
            bassK[j] = (float) (gLow / gDc);
        }
    }
    static constexpr double rtCorrection = 1.065;   // (interpolation and modulation take a little energy each pass)
};
} // namespace obs::dsp
