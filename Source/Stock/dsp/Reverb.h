#pragma once
#include "Core.h"

namespace obs::dsp
{
// Algorithmic reverb: pre-delay, early reflections, a 4-step multichannel diffuser and an
// 8-line feedback delay network (Householder matrix) with modulated lines and frequency-
// dependent decay (Jot absorption filters), so the decay time is right at low and high
// frequencies. Room, Hall and Plate use different line lengths and reflection patterns.
class Reverb
{
public:
    enum Mode { room, hall, plate };
    struct Params
    {
        int mode = hall;
        float size = 0.55f, decay = 2.4f, preMs = 12, damp = 7500, mix = 0.3f;
        float depth = 0.25f, rate = 0.6f, diffusion = 0.8f, early = 0.5f, width = 1.0f, lowCut = 120, highCut = 16000;
        bool freeze = false;
    };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        modeLoaded = false;
        const double maxScale = 1.6;
        for (auto& d : pre) d.prepare ((int) (0.26 * sr) + 8);
        for (auto& d : erLine) d.prepare ((int) (0.12 * maxScale * sr) + 8);
        for (int s = 0; s < steps; ++s)
            for (int j = 0; j < N; ++j) diff[s][j].prepare ((int) (0.03 * maxScale * sr) + 8);
        for (int j = 0; j < N; ++j) fdn[j].prepare ((int) ((0.12 * maxScale + 0.004) * sr) + 8);
        sizeS.prepare (sr, 120); preS.prepare (sr, 80); mixS.prepare (sr, 25); widthS.prepare (sr, 25);
        earlyS.prepare (sr, 25); diffS.prepare (sr, 25); inGainS.prepare (sr, 15); wetGainS.prepare (sr, 40);
        reset();
        set (p);
        snap();
    }

    void reset()
    {
        for (auto& d : pre) d.reset();
        for (auto& d : erLine) d.reset();
        for (auto& row : diff) for (auto& d : row) d.reset();
        for (auto& d : fdn) d.reset();
        for (auto& s : lpState) s = 0;
        for (auto& f : inLow) f.reset();
        for (auto& f : inHigh) f.reset();
    }

    void set (const Params& np)
    {
        const bool modeChanged = np.mode != p.mode;
        p = np;
        if (modeChanged) loadMode();
        sizeS.set (scaleFor (p.size));
        preS.set ((float) (p.preMs * 0.001 * sr));
        mixS.set (p.mix);
        widthS.set (p.width);
        earlyS.set (p.mode == plate ? 0.0f : p.early * 1.4f);
        diffS.set (p.mode == plate ? 1.0f : p.diffusion);
        inGainS.set (p.freeze ? 0.0f : 1.0f);
        wetGainS.set (0.8f * std::pow (std::max (0.2f, p.decay) / 2.4f, -0.22f));
        for (int c = 0; c < 2; ++c)
        {
            inLow[c].set (Svf::highPass, sr, std::max (20.0f, p.lowCut), 0.7071);
            inHigh[c].set (Svf::lowPass, sr, std::min (20000.0f, p.highCut), 0.7071);
        }
        for (int j = 0; j < N; ++j)
        {
            const double w = 2.0 * pi * p.rate * rateMul[j] / sr;
            rotC[j] = (float) std::cos (w); rotS[j] = (float) std::sin (w);
            if (modC[j] == 0.0f && modS[j] == 0.0f) { modC[j] = (float) std::cos (j * 0.7853); modS[j] = (float) std::sin (j * 0.7853); }
        }
        modDepth = (float) ((0.15 + 1.35 * p.depth) * 0.001 * sr) * (p.depth > 0.001f ? 1.0f : 0.0f);
        updateDecay (sizeS.cur);
    }

    // jump straight to the current settings (first start, no glide)
    void snap()
    {
        sizeS.reset (sizeS.target); preS.reset (preS.target); mixS.reset (mixS.target); widthS.reset (widthS.target);
        earlyS.reset (earlyS.target); diffS.reset (diffS.target); inGainS.reset (inGainS.target); wetGainS.reset (wetGainS.target);
        updateDecay (sizeS.cur);
    }

    void process (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            if (countdown-- <= 0) { countdown = 32; updateDecay (sizeS.cur); }
            const bool gliding = sizeS.moving();
            const float scale = sizeS.next();
            const float preD = preS.next();
            const float dryIn[2] = { L[i], R[i] };
            const float ing = inGainS.next();
            float x[2];
            for (int c = 0; c < 2; ++c)
            {
                pre[c].push (dryIn[c]);
                float v = preD < 1.0f ? dryIn[c] : pre[c].read (preD);
                if (p.lowCut > 20.5f) v = inLow[c].process (v);
                if (p.highCut < 19900.0f) v = inHigh[c].process (v);
                x[c] = v * ing;
            }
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
            float u[N], up[N];
            for (int j = 0; j < N; ++j) up[j] = u[j] = (j & 1 ? x[1] : x[0]) * (j & 4 ? -1.0f : 1.0f);
            for (int s = 0; s < steps; ++s)
            {
                float t[N];
                for (int j = 0; j < N; ++j)
                {
                    diff[s][j].push (u[j]);
                    t[j] = (gliding ? diff[s][j].read (diffTime[s][j] * scale) : diff[s][j].tap ((int) (diffTime[s][j] * scale))) * diffSign[s][j];
                }
                for (int j = 0; j < N; ++j) u[j] = t[(j * 3 + s + 1) & 7];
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
                y[j] = fdn[j].read (lineLen[j] * scale + modDepth * modS[j] + modDepth + 2.0f);
            }
            if ((++renorm & 1023) == 0)
                for (int j = 0; j < N; ++j) { const float m = 1.0f / std::sqrt (modC[j] * modC[j] + modS[j] * modS[j]); modC[j] *= m; modS[j] *= m; }
            float fb[N];
            for (int j = 0; j < N; ++j)
            {
                lpState[j] = (1.0f - dampB[j]) * y[j] + dampB[j] * lpState[j];
                fb[j] = decayG[j] * lpState[j];
            }
            householder8 (fb);
            for (int j = 0; j < N; ++j)
                fdn[j].push (fb[j] + (up[j] + dm * (u[j] - up[j])) * 0.5f);
            float wl = 0, wr = 0;
            for (int j = 0; j < N; ++j) { wl += outL[j] * y[j]; wr += outR[j] * y[j]; }
            wl = wl * 0.35355339f + er[0];
            wr = wr * 0.35355339f + er[1];
            const float w = widthS.next();
            const float mid = 0.5f * (wl + wr), side = 0.5f * (wl - wr) * w;
            const float wg = wetGainS.next();
            float dry, wet;
            equalPowerMix (mixS.next(), dry, wet);
            L[i] = dryIn[0] * dry + (mid + side) * wet * wg;
            R[i] = dryIn[1] * dry + (mid - side) * wet * wg;
        }
    }

private:
    static constexpr int N = 8, steps = 4, erTaps = 10;
    double sr = 48000;
    Params p;
    std::array<DelayLine, 2> pre, erLine;
    DelayLine diff[steps][N];
    DelayLine fdn[N];
    float lineLen[N] {}, decayG[N] {}, dampB[N] {}, lpState[N] {};
    float diffTime[steps][N] {}, diffSign[steps][N] {};
    float erTime[2][erTaps] {}, erGain[2][erTaps] {};
    float modC[N] {}, modS[N] {}, rotC[N] {}, rotS[N] {};
    unsigned renorm = 0;
    float modDepth = 0;
    int countdown = 0;
    Smoothed sizeS, preS, mixS, widthS, earlyS, diffS, inGainS, wetGainS;
    std::array<Svf, 2> inLow, inHigh;
    bool modeLoaded = false;
    static constexpr float rateMul[N] = { 1.0f, 1.13f, 0.87f, 1.27f, 0.79f, 1.07f, 0.93f, 1.19f };
    static constexpr float outL[N] = { 1, -1, 1, -1, 1, -1, 1, -1 };
    static constexpr float outR[N] = { 1, 1, -1, -1, 1, 1, -1, -1 };

    static float scaleFor (float size) { return 0.45f + 1.1f * clampv (size, 0.0f, 1.0f); }
    static float rnd (int i)           { const double s = std::sin (i * 12.9898 + 78.233) * 43758.5453; return (float) (s - std::floor (s)); }

    void loadMode()
    {
        static const float roomMs[N]  = { 19.1f, 23.3f, 27.7f, 31.9f, 36.7f, 41.3f, 46.1f, 51.7f };
        static const float hallMs[N]  = { 43.7f, 51.1f, 59.3f, 67.9f, 77.1f, 87.7f, 99.1f, 112.3f };
        static const float plateMs[N] = { 13.3f, 16.7f, 19.9f, 23.9f, 27.1f, 31.3f, 35.9f, 39.1f };
        static const float diffRoom[steps] = { 9.3f, 6.1f, 3.9f, 2.3f }, diffHall[steps] = { 16.9f, 11.3f, 7.1f, 4.3f }, diffPlate[steps] = { 7.9f, 5.3f, 3.4f, 2.1f };
        const float* ms = p.mode == room ? roomMs : p.mode == hall ? hallMs : plateMs;
        const float* dr = p.mode == room ? diffRoom : p.mode == hall ? diffHall : diffPlate;
        for (int j = 0; j < N; ++j) lineLen[j] = (float) (ms[j] * 0.001 * sr);
        for (int s = 0; s < steps; ++s)
            for (int j = 0; j < N; ++j)
            {
                diffTime[s][j] = (float) (dr[s] * (0.25 + 0.75 * rnd (s * 8 + j + p.mode * 64)) * 0.001 * sr) + 2.0f;
                diffSign[s][j] = rnd (s * 8 + j + 500) > 0.5f ? 1.0f : -1.0f;
            }
        const float erScale = p.mode == hall ? 1.9f : 1.0f;
        for (int c = 0; c < 2; ++c)
            for (int t = 0; t < erTaps; ++t)
            {
                const float ms0 = (3.1f + 3.6f * t + 2.4f * rnd (t * 7 + c * 31)) * erScale;
                erTime[c][t] = (float) (ms0 * 0.001 * sr);
                erGain[c][t] = 0.42f * std::pow (0.84f, (float) t) * (rnd (t + c * 17 + 900) > 0.4f ? 1.0f : -1.0f);
            }
        for (auto& s : lpState) s = 0;
        modeLoaded = true;
    }

    void updateDecay (float scale)
    {
        if (! modeLoaded) loadMode();
        if (p.freeze)
        {
            for (int j = 0; j < N; ++j) { decayG[j] = 0.99995f; dampB[j] = 0.0f; }
            return;
        }
        const double rt = std::max (0.1f, p.decay) * 1.065;   // (interpolation and modulation take a little energy each pass)
        const double hfRatio = clampv (std::pow (p.damp / 16000.0, 0.65) * (p.mode == plate ? 1.2 : 1.0), 0.08, 1.0);
        for (int j = 0; j < N; ++j)
        {
            const double len = (lineLen[j] * scale + modDepth + 2.0) / sr;
            const double gDc = std::pow (10.0, -3.0 * len / rt);
            const double gHf = std::pow (10.0, -3.0 * len / (rt * hfRatio));
            const double r = gHf / gDc;
            decayG[j] = (float) gDc;
            dampB[j] = (float) ((1.0 - r) / (1.0 + r));
        }
    }
};
} // namespace obs::dsp
