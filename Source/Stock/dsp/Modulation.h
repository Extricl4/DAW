#pragma once
#include "Core.h"

namespace obs::dsp
{
// Chorus: 2-4 voices per side, each a delay line swept by its own LFO phase; Width spreads the
// voices across the stereo field and offsets the right side's LFOs.
class Chorus
{
public:
    struct Params { float rate = 0.8f, depth = 0.4f, width = 0.8f, mix = 0.5f; int voices = 3; };
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (auto& l : line) l.prepare ((int) (0.04 * sr));
        mixS.prepare (sr, 20); depthS.prepare (sr, 40); widthS.prepare (sr, 30);
        set (p);
        mixS.reset (mixS.target); depthS.reset (depthS.target); widthS.reset (widthS.target);
    }
    void reset() { for (auto& l : line) l.reset(); }
    void set (const Params& np) { p = np; lfo.set (sr, p.rate); mixS.set (p.mix); depthS.set (p.depth); widthS.set (p.width); }
    double lfoPhase() const { return lfo.phase; }

    void process (float* L, float* R, int n)
    {
        const int nv = clampv (p.voices, 1, 4);
        const float base = (float) (0.0075 * sr);
        for (int i = 0; i < n; ++i)
        {
            const float dL = L[i], dR = R[i];
            line[0].push (dL); line[1].push (dR);
            const float depth = depthS.next() * (float) (0.0045 * sr), w = widthS.next();
            float wl = 0, wr = 0;
            for (int v = 0; v < nv; ++v)
            {
                const double ph = lfo.phase + (double) v / nv;
                const float mL = Lfo::shape (ph, 0), mR = Lfo::shape (ph + 0.25 * w, 0);
                const float off = base * (1.0f + 0.18f * v);
                const float a = line[0].read (off + depth * (0.5f + 0.5f * mL));
                const float b = line[1].read (off + depth * (0.5f + 0.5f * mR));
                // pan each voice across the field by Width
                const float pan = nv > 1 ? ((float) v / (nv - 1) - 0.5f) * w : 0.0f;
                wl += a * (1.0f - pan);
                wr += b * (1.0f + pan);
            }
            lfo.advance();
            const float norm = 1.0f / std::sqrt ((float) nv) * 0.85f;
            float dry, wet;
            equalPowerMix (mixS.next(), dry, wet);
            L[i] = dL * dry + wl * norm * wet;
            R[i] = dR * dry + wr * norm * wet;
        }
    }

private:
    double sr = 48000;
    Params p;
    std::array<DelayLine, 2> line;
    Lfo lfo;
    Smoothed mixS, depthS, widthS;
};

//==============================================================================
// Flanger: a short delay swept exponentially (a musical, even sweep), with feedback of either
// polarity. Wide offsets the right side's sweep by a quarter turn.
class Flanger
{
public:
    struct Params { float rate = 0.25f, depth = 0.7f, delayMs = 1.5f, feedback = 0.5f, mix = 0.5f; bool wide = true; };
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (auto& l : line) l.prepare ((int) (0.045 * sr));
        mixS.prepare (sr, 20); fbS.prepare (sr, 20); delS.prepare (sr, 60); depthS.prepare (sr, 40);
        set (p);
        mixS.reset (mixS.target); fbS.reset (fbS.target); delS.reset (delS.target); depthS.reset (depthS.target);
        last[0] = last[1] = 0;
    }
    void reset() { for (auto& l : line) l.reset(); last[0] = last[1] = 0; }
    void set (const Params& np) { p = np; lfo.set (sr, p.rate); mixS.set (p.mix); fbS.set (clampv (p.feedback, -0.95f, 0.95f)); delS.set (p.delayMs); depthS.set (p.depth); }
    double lfoPhase() const { return lfo.phase; }
    float currentDelayMs (double phase) const { return p.delayMs * std::pow (2.0f, p.depth * 1.6f * Lfo::shape (phase, 0)); }

    void process (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float in[2] = { L[i], R[i] };
            const float fb = fbS.next(), dms = delS.next(), dep = depthS.next();
            float out[2];
            for (int c = 0; c < 2; ++c)
            {
                const double ph = lfo.phase + (c == 1 && p.wide ? 0.25 : 0.0);
                const float d = (float) (dms * 0.001 * sr) * std::pow (2.0f, dep * 1.6f * Lfo::shape (ph, 0));
                line[(size_t) c].push (safeLimit (in[c] + fb * last[c]));
                const float y = line[(size_t) c].read (std::max (1.0f, d));
                last[c] = y;
                out[c] = y;
            }
            lfo.advance();
            const float m = mixS.next();
            L[i] = in[0] * (1.0f - 0.5f * m) + out[0] * m * 0.7f;
            R[i] = in[1] * (1.0f - 0.5f * m) + out[1] * m * 0.7f;
        }
    }

private:
    double sr = 48000;
    Params p;
    std::array<DelayLine, 2> line;
    Lfo lfo;
    float last[2] {};
    Smoothed mixS, fbS, delS, depthS;
};

//==============================================================================
// Phaser: 4-12 first-order all-pass stages (TPT, so the sweep is clean at any speed), swept
// exponentially around 700 Hz, with feedback; the right side runs a quarter turn later.
class Phaser
{
public:
    struct Params { float rate = 0.4f, depth = 0.7f, feedback = 0.4f, mix = 0.5f; int stages = 6; };
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        mixS.prepare (sr, 20); fbS.prepare (sr, 20); depthS.prepare (sr, 40);
        set (p);
        mixS.reset (mixS.target); fbS.reset (fbS.target); depthS.reset (depthS.target);
        reset();
    }
    void reset() { for (auto& c : ap) for (auto& s : c) s.reset(); last[0] = last[1] = 0; }
    void set (const Params& np) { p = np; lfo.set (sr, p.rate); mixS.set (p.mix); fbS.set (clampv (p.feedback, 0.0f, 0.95f)); depthS.set (p.depth); }
    double lfoPhase() const { return lfo.phase; }
    static float sweepHz (double phase, float depth) { return 700.0f * std::pow (2.0f, depth * 2.6f * Lfo::shape (phase, 0)); }

    void process (float* L, float* R, int n)
    {
        const int ns = clampv (p.stages, 2, 12);
        for (int i = 0; i < n; ++i)
        {
            const float in[2] = { L[i], R[i] };
            const float fb = fbS.next(), dep = depthS.next(), m = mixS.next();
            float out[2];
            for (int c = 0; c < 2; ++c)
            {
                const float fc = clampv (sweepHz (lfo.phase + (c ? 0.25 : 0.0), dep), 30.0f, (float) (sr * 0.45));
                const double g = std::tan (pi * fc / sr);
                const float G = (float) (g / (1.0 + g));
                float x = in[c] + fb * last[c];
                for (int s = 0; s < ns; ++s)
                {
                    auto& st = ap[(size_t) c][(size_t) s];
                    st.G = G;
                    x = st.ap (x);
                }
                last[c] = safeLimit (x);
                out[c] = x;
            }
            lfo.advance();
            L[i] = in[0] * (1.0f - 0.5f * m) + out[0] * 0.5f * m;
            R[i] = in[1] * (1.0f - 0.5f * m) + out[1] * 0.5f * m;
        }
    }

private:
    double sr = 48000;
    Params p;
    std::array<std::array<OnePole, 12>, 2> ap;
    Lfo lfo;
    float last[2] {};
    Smoothed mixS, fbS, depthS;
};

//==============================================================================
// Tremolo / auto-pan: sine, triangle or soft square; Stereo offsets the right side up to half a
// turn (100% = auto-pan).
class Tremolo
{
public:
    struct Params { float rate = 5, depth = 0.6f, stereo = 0; int shape = 0; };
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        depthS.prepare (sr, 20); stS.prepare (sr, 30);
        set (p);
        depthS.reset (depthS.target); stS.reset (stS.target);
    }
    void set (const Params& np) { p = np; lfo.set (sr, p.rate); depthS.set (p.depth); stS.set (p.stereo); }
    double lfoPhase() const { return lfo.phase; }

    void process (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float d = depthS.next(), st = stS.next();
            const float l = 0.5f + 0.5f * Lfo::shape (lfo.phase, p.shape);
            const float r = 0.5f + 0.5f * Lfo::shape (lfo.phase + 0.5 * st, p.shape);
            lfo.advance();
            L[i] *= 1.0f - d * (1.0f - l);
            R[i] *= 1.0f - d * (1.0f - r);
        }
    }

private:
    double sr = 48000;
    Params p;
    Lfo lfo;
    Smoothed depthS, stS;
};
} // namespace obs::dsp
