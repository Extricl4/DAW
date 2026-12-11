#pragma once
#include "Core.h"

namespace obs::dsp
{
// Saturation shapers. The plugin runs `shapeBlock` at 4x the sample rate (oversampled, so the
// harmonics don't fold back as aliasing), then `finish` adds the tone tilt, output and mix.
class Saturation
{
public:
    enum Mode { tape, tube, clip };
    struct Params { int mode = tape; float driveDb = 12, tone = 0, outDb = -4, mix = 1; };

    void prepare (double baseRate, double osRate)
    {
        sr = baseRate;
        driveS.prepare (osRate, 30); outS.prepare (sr, 30); mixS.prepare (sr, 20); toneS.prepare (sr, 40);
        for (auto& d : dc) d.prepare (osRate);
        set (p);
        driveS.reset (driveS.target); outS.reset (outS.target); mixS.reset (mixS.target); toneS.reset (toneS.target);
        updateTone (toneS.cur);
    }
    void reset() { for (auto& d : dc) d.reset(); for (auto& f : lo) f.reset(); for (auto& f : hi) f.reset(); }
    void set (const Params& np) { p = np; driveS.set (dbToGain (p.driveDb)); outS.set (dbToGain (p.outDb)); mixS.set (p.mix); toneS.set (p.tone); }

    static float shape (int mode, float x, float k)
    {
        if (mode == tube)
        {
            const float b = 0.3f;
            const float n = std::tanh (k * (1.0f + b)) - std::tanh (k * b);
            return (std::tanh (k * x + k * b) - std::tanh (k * b)) / std::max (n, 1.0e-4f) * 0.8f;
        }
        if (mode == clip)
        {
            const float u = k * x;
            return u / std::pow (1.0f + std::pow (std::abs (u), 10.0f), 0.1f);
        }
        return std::tanh (k * x);
    }
    // keeps quiet parts at about the same level as the drive goes up
    static float makeup (int mode, float k)
    {
        const float ref = 0.25f;
        const float g = std::abs (shape (mode, ref, k)) / ref;
        return 1.0f / std::max (g, 1.0e-3f);
    }

    void shapeBlock (float* const* ch, int numCh, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float k = driveS.next();
            if ((i & 31) == 0) mk = makeup (p.mode, k);
            for (int c = 0; c < std::min (numCh, 2); ++c)
            {
                float y = shape (p.mode, ch[c][i], k) * mk;
                if (p.mode == tube) y = dc[(size_t) c].process (y);
                ch[c][i] = y;
            }
        }
    }

    // wet = shaped signal (base rate), dry = the input, delayed to line up with it
    void finish (float* const* wet, const float* const* dry, int numCh, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            if (toneS.moving() && (i & 15) == 0) updateTone (toneS.cur);
            toneS.next();
            const float o = outS.next(), m = mixS.next();
            for (int c = 0; c < std::min (numCh, 2); ++c)
            {
                const float y = hi[(size_t) c].process (lo[(size_t) c].process (wet[c][i]));
                wet[c][i] = (m * y + (1.0f - m) * dry[c][i]) * o;
            }
        }
    }

private:
    double sr = 48000;
    Params p;
    Smoothed driveS, outS, mixS, toneS;
    float mk = 1;
    std::array<DcBlock, 2> dc;
    std::array<Svf, 2> lo, hi;
    void updateTone (float t)
    {
        for (int c = 0; c < 2; ++c)
        {
            lo[(size_t) c].set (Svf::lowShelf, sr, 900, 0.5, -t * 6.0);
            hi[(size_t) c].set (Svf::highShelf, sr, 900, 0.5, t * 6.0);
        }
    }
};

//==============================================================================
// Resonant filter (low pass, high pass, band pass, notch; 12 or 24 dB per octave) on
// state-variable filters, with drive before it and an LFO that sweeps the cutoff.
class MultiFilter
{
public:
    enum Type { lp, hp, bp, notchType };
    struct Params { int type = lp, slope = 24; float cutoff = 1200, reso = 0.3f, driveDb = 0, mix = 1, lfoRate = 0.5f, lfoDepth = 0; };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        lcut.prepare (sr, 25); resoS.prepare (sr, 25); mixS.prepare (sr, 20); driveS.prepare (sr, 30); depthS.prepare (sr, 40);
        set (p);
        lcut.reset (lcut.target); resoS.reset (resoS.target); mixS.reset (mixS.target); driveS.reset (driveS.target); depthS.reset (depthS.target);
        reset();
        countdown = 0;
    }
    void reset() { for (auto& c : st) for (auto& s : c) s.reset(); }
    void set (const Params& np)
    {
        if (np.type != p.type || np.slope != p.slope) reset();
        p = np;
        lcut.set (std::log2 (clampv (p.cutoff, 20.0f, 20000.0f)));
        resoS.set (p.reso); mixS.set (p.mix); driveS.set (dbToGain (p.driveDb)); depthS.set (p.lfoDepth);
        lfo.set (sr, p.lfoRate);
    }
    double lfoPhase() const { return lfo.phase; }
    float currentCutoff() const { return curCut; }
    static double qFor (float reso, int slope) { return 0.7071 * std::pow (10.0, reso * 27.0 / 20.0 / (slope >= 24 ? 2.0 : 1.0)); }

    void process (float* const* ch, int numCh, int n)
    {
        numCh = std::min (numCh, 2);
        const int ns = p.slope >= 24 ? 2 : 1;
        const auto t = p.type == lp ? Svf::lowPass : p.type == hp ? Svf::highPass : p.type == bp ? Svf::bandPass : Svf::notch;
        for (int i = 0; i < n; ++i)
        {
            const float lc = lcut.next(), r = resoS.next(), dep = depthS.next();
            const float lv = lfo.sine();
            if (countdown-- <= 0)
            {
                countdown = 4;
                curCut = clampv (std::exp2 (lc + dep * 3.0f * lv), 20.0f, (float) (sr * 0.45));
                const double q = qFor (r, p.slope);
                for (int c = 0; c < 2; ++c)
                    for (int s = 0; s < ns; ++s)
                    {
                        Svf tmp;
                        tmp.set (t, sr, curCut, q);
                        auto& d = st[(size_t) c][(size_t) s];
                        d.a1 = tmp.a1; d.a2 = tmp.a2; d.a3 = tmp.a3; d.m0 = tmp.m0; d.m1 = tmp.m1; d.m2 = tmp.m2;
                    }
            }
            const float dk = driveS.next(), m = mixS.next();
            const float dn = dk > 1.001f ? 1.0f / std::pow (dk, 0.6f) : 1.0f;
            for (int c = 0; c < numCh; ++c)
            {
                const float x = ch[c][i];
                float y = dk > 1.001f ? std::tanh (x * dk) * dn : x;
                for (int s = 0; s < ns; ++s) y = st[(size_t) c][(size_t) s].process (y);
                ch[c][i] = m * y + (1.0f - m) * x;
            }
        }
    }

private:
    double sr = 48000;
    Params p;
    std::array<std::array<Svf, 2>, 2> st;
    Smoothed lcut, resoS, mixS, driveS, depthS;
    Lfo lfo;
    float curCut = 1200;
    int countdown = 0;
};

//==============================================================================
// Utility: gain, constant-power pan, mid/side width, phase flips, mono and swap. Everything is
// one smoothed 2x2 matrix, so even the switches fade instead of clicking.
class Utility
{
public:
    struct Params { float gainDb = 0, pan = 0, width = 1; bool phaseL = false, phaseR = false, mono = false, swap = false; };
    void prepare (double sampleRate) { sr = sampleRate; for (auto& m : mat) m.prepare (sr, 12); set (p); for (auto& m : mat) m.reset (m.target); }
    void set (const Params& np)
    {
        p = np;
        // start from identity, then: swap, phase, width (M/S), mono, pan, gain
        float a = 1, b = 0, c = 0, d = 1;
        if (p.swap) { a = 0; b = 1; c = 1; d = 0; }
        if (p.phaseL) { a = -a; b = -b; }
        if (p.phaseR) { c = -c; d = -d; }
        const float w = p.mono ? 0.0f : clampv (p.width, 0.0f, 2.0f);
        // L' = M + wS, R' = M - wS with M = (L+R)/2, S = (L-R)/2
        const float mL = 0.5f * (1 + w), mR = 0.5f * (1 - w);
        const float A = mL * a + mR * c, B = mL * b + mR * d, C = mR * a + mL * c, D = mR * b + mL * d;
        const float pl = std::cos ((p.pan + 1.0f) * pif * 0.25f) * 1.41421356f, pr = std::sin ((p.pan + 1.0f) * pif * 0.25f) * 1.41421356f;
        const float g = dbToGain (p.gainDb);
        mat[0].set (A * pl * g); mat[1].set (B * pl * g); mat[2].set (C * pr * g); mat[3].set (D * pr * g);
    }
    void process (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float l = L[i], r = R[i];
            const float a = mat[0].next(), b = mat[1].next(), c = mat[2].next(), d = mat[3].next();
            L[i] = a * l + b * r;
            R[i] = c * l + d * r;
        }
    }
private:
    double sr = 48000;
    Params p;
    std::array<Smoothed, 4> mat;
};

//==============================================================================
// Pitch detection (YIN, de Cheveigne & Kawahara 2002) with parabolic refinement.
// Returns 0 when nothing clear is playing.
inline float detectPitch (const float* x, int n, double sr, float minHz = 25, float maxHz = 1500)
{
    const int tauMin = std::max (2, (int) (sr / maxHz)), tauMax = std::min (n / 2, (int) (sr / minHz));
    if (tauMax <= tauMin + 2) return 0;
    const int W = n - tauMax;
    double energy = 0;
    for (int i = 0; i < n; ++i) energy += (double) x[i] * x[i];
    if (energy / n < 1.0e-7) return 0;
    std::vector<float> d ((size_t) tauMax + 1, 0.0f);
    for (int tau = 1; tau <= tauMax; ++tau)
    {
        double s = 0;
        for (int i = 0; i < W; ++i) { const double v = x[i] - x[i + tau]; s += v * v; }
        d[(size_t) tau] = (float) s;
    }
    // cumulative mean normalised difference
    double run = 0;
    std::vector<float> cm ((size_t) tauMax + 1, 1.0f);
    for (int tau = 1; tau <= tauMax; ++tau)
    {
        run += d[(size_t) tau];
        cm[(size_t) tau] = run > 0 ? (float) (d[(size_t) tau] * tau / run) : 1.0f;
    }
    int best = -1;
    for (int tau = tauMin; tau < tauMax; ++tau)
        if (cm[(size_t) tau] < 0.15f)
        {
            while (tau + 1 < tauMax && cm[(size_t) tau + 1] < cm[(size_t) tau]) ++tau;
            best = tau;
            break;
        }
    if (best < 0) return 0;
    const float a = cm[(size_t) best - 1], b = cm[(size_t) best], c = cm[(size_t) best + 1];
    const float den = a - 2 * b + c;
    const float shift = std::abs (den) > 1.0e-9f ? 0.5f * (a - c) / den : 0.0f;
    return (float) (sr / (best + clampv (shift, -0.5f, 0.5f)));
}
} // namespace obs::dsp
