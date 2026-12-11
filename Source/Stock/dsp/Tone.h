#pragma once
#include "Core.h"

namespace obs::dsp
{
// Saturation shapers. The plugin runs `shapeBlock` at 4x the sample rate (oversampled, so the harmonics
// don't fold back as aliasing), then `finish` adds the tone tilt, output and mix. On top of the oversampling
// each shaper is applied through its antiderivative (ADAA, Parker et al. 2016), which removes most of what
// would still fold back at high drive. Switching the character crossfades.
class Saturation
{
public:
    enum Mode { tape, tube, clip };
    struct Params { int mode = tape; float driveDb = 12, tone = 0, outDb = 0, mix = 1; };

    void prepare (double baseRate, double osRate)
    {
        sr = baseRate;
        driveS.prepare (osRate, 30); outS.prepare (sr, 30); mixS.prepare (sr, 20); toneS.prepare (sr, 40);
        for (auto& w : modeW) w.prepare (osRate, 30);
        for (auto& d : dc) d.prepare (osRate);
        set (p);
        driveS.reset (driveS.target); outS.reset (outS.target); mixS.reset (mixS.target); toneS.reset (toneS.target);
        for (auto& w : modeW) w.reset (w.target);
        for (auto& u : prevU) u = 0.0;
        updateTone (toneS.cur);
    }
    void reset() { for (auto& d : dc) d.reset(); for (auto& f : lo) f.reset(); for (auto& f : hi) f.reset(); for (auto& u : prevU) u = 0.0; }
    void set (const Params& np)
    {
        p = np; driveS.set (dbToGain (p.driveDb)); outS.set (dbToGain (p.outDb)); mixS.set (p.mix); toneS.set (p.tone);
        for (int m = 0; m < 3; ++m) modeW[m].set (m == clampv (p.mode, 0, 2) ? 1.0f : 0.0f);
    }

    // the curves (u = input x drive)
    static constexpr double tubeBias = 0.25, clipA = 0.75, clipB = 1.25;
    static double curve (int mode, double u)
    {
        if (mode == tube)
        {
            // a biased tanh: the positive side saturates sooner than the negative (even harmonics, like a tube)
            const double t = std::tanh (tubeBias);
            return (std::tanh (u + tubeBias) - t) / (1.0 - t);
        }
        if (mode == clip)
        {
            // clean up to 0.75, a short rounded knee, then flat at 1
            const double a = std::abs (u);
            const double y = a <= clipA ? a : a >= clipB ? 1.0 : a - (a - clipA) * (a - clipA) / (2.0 * (clipB - clipA));
            return u < 0 ? -y : y;
        }
        return std::tanh (u);
    }
    // ... and their antiderivatives
    static double logCosh (double x) { const double a = std::abs (x); return a + std::log1p (std::exp (-2.0 * a)) - 0.6931471805599453; }
    static double integral (int mode, double u)
    {
        if (mode == tube)
        {
            const double t = std::tanh (tubeBias);
            return (logCosh (u + tubeBias) - t * u) / (1.0 - t);
        }
        if (mode == clip)
        {
            const double a = std::abs (u);
            if (a <= clipA) return 0.5 * a * a;
            const double Gb = 0.5 * clipB * clipB - (clipB - clipA) * (clipB - clipA) / 6.0;
            if (a >= clipB) return Gb + (a - clipB);
            return 0.5 * a * a - (a - clipA) * (a - clipA) * (a - clipA) / (6.0 * (clipB - clipA));
        }
        return logCosh (u);
    }
    static float shape (int mode, float x, float k) { return (float) curve (mode, (double) k * x); }
    // keeps the level about the same as the drive goes up: a sine at -18 dBFS comes out as loud as it went in
    static float makeup (int mode, float k)
    {
        constexpr int n = 32;
        constexpr double ref = 0.125;
        double in = 0, out = 0;
        for (int i = 0; i < n; ++i)
        {
            const double x = ref * std::sin (2.0 * pi * (i + 0.5) / n), y = curve (mode, k * x) - (mode == tube ? curve (mode, 0.0) : 0.0);
            in += x * x; out += y * y;
        }
        double mean = 0;
        if (mode == tube) { for (int i = 0; i < n; ++i) mean += curve (mode, k * ref * std::sin (2.0 * pi * (i + 0.5) / n)); mean /= n; out -= n * mean * mean; }
        return (float) std::sqrt (in / std::max (out, 1.0e-12));
    }

    void shapeBlock (float* const* ch, int numCh, int n)
    {
        numCh = std::min (numCh, 2);
        for (int i = 0; i < n; ++i)
        {
            const float k = driveS.next();
            float w[3];
            for (int m = 0; m < 3; ++m) w[m] = modeW[m].next();
            if ((i & 31) == 0)
                for (int m = 0; m < 3; ++m)
                    if (w[m] > 1.0e-5f && k != mkFor[m]) { mk[m] = makeup (m, k); mkFor[m] = k; }
            for (int c = 0; c < numCh; ++c)
            {
                const double u = (double) k * ch[c][i], u1 = prevU[c], du = u - u1;
                prevU[c] = u;
                float y = 0, yTube = 0;
                for (int m = 0; m < 3; ++m)
                {
                    if (w[m] <= 1.0e-5f) continue;
                    const double v = std::abs (du) > 1.0e-5 ? (integral (m, u) - integral (m, u1)) / du : curve (m, 0.5 * (u + u1));
                    if (m == tube) yTube = (float) v * mk[m] * w[m];
                    else y += (float) v * mk[m] * w[m];
                }
                ch[c][i] = y + dc[(size_t) c].process (yTube);
            }
        }
    }

    // wet = shaped signal (base rate), dry = the input, delayed to line up with it
    void finish (float* const* wet, const float* const* dry, int numCh, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            if (toneS.moving() && (i & 1) == 0) updateTone (toneS.cur);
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
    Smoothed modeW[3];
    float mk[3] = { 1, 1, 1 }, mkFor[3] = { -1, -1, -1 };
    double prevU[2] = { 0, 0 };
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
// state-variable filters, with drive before it and an LFO that sweeps the cutoff. Like an analog filter, the
// resonance saturates softly when it gets loud (so full resonance can't jump 24 dB), and changing the type or
// slope fades the filter out, switches, and fades it back in.
class MultiFilter
{
public:
    enum Type { lp, hp, bp, notchType };
    struct Params { int type = lp, slope = 24; float cutoff = 1200, reso = 0.3f, driveDb = 0, mix = 1, lfoRate = 0.5f, lfoDepth = 0; };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        lcut.prepare (sr, 25); resoS.prepare (sr, 25); mixS.prepare (sr, 20); driveS.prepare (sr, 30); depthS.prepare (sr, 40); fadeS.prepare (sr, 12);
        set (p);
        lcut.reset (lcut.target); resoS.reset (resoS.target); mixS.reset (mixS.target); driveS.reset (driveS.target); depthS.reset (depthS.target);
        type = p.type; slope = p.slope; switching = false; fadeS.reset (1.0f);
        reset();
        countdown = 0;
    }
    void reset() { for (auto& c : st) for (auto& s : c) s.reset(); }
    void set (const Params& np)
    {
        p = np;
        if ((p.type != type || p.slope != slope) && ! switching) { switching = true; fadeS.set (0.0f); }
        lcut.set (std::log2 (clampv (p.cutoff, 20.0f, 20000.0f)));
        resoS.set (p.reso); mixS.set (p.mix); driveS.set (dbToGain (p.driveDb)); depthS.set (p.lfoDepth);
        lfo.set (sr, p.lfoRate);
    }
    double lfoPhase() const { return lfo.phase; }
    float currentCutoff() const { return curCut; }
    static double qFor (float reso, int slope) { return 0.7071 * std::pow (10.0, reso * 27.0 / 20.0 / (slope >= 24 ? 2.0 : 1.0)); }
    // the Q of each section: 24 dB low / high pass is a Butterworth pair (-3 dB at the cutoff) with the resonance
    // on its second section, so full resonance peaks as high as the 12 dB one
    static double sectionQ (int type, int slope, float reso, int section)
    {
        if (slope < 24) return qFor (reso, 12);
        if (type == lp || type == hp) return section == 0 ? 0.5412 : 1.3066 * std::pow (10.0, reso * 27.0 / 20.0);
        return qFor (reso, 24);
    }

    void process (float* const* ch, int numCh, int n)
    {
        numCh = std::min (numCh, 2);
        for (int i = 0; i < n; ++i)
        {
            const float fade = fadeS.next();
            if (switching && fade < 1.0e-3f)
            {
                type = p.type; slope = p.slope;
                reset();
                switching = false;
                countdown = 0;
                fadeS.set (1.0f);
            }
            const int ns = slope >= 24 ? 2 : 1;
            const auto t = type == lp ? Svf::lowPass : type == hp ? Svf::highPass : type == bp ? Svf::bandPass : Svf::notch;
            const float lc = lcut.next(), r = resoS.next(), dep = depthS.next();
            const float lv = lfo.sine();
            if (countdown-- <= 0)
            {
                countdown = 4;
                curCut = clampv (std::exp2 (lc + dep * 3.0f * lv), 20.0f, (float) (sr * 0.45));
                for (int c = 0; c < 2; ++c)
                    for (int s = 0; s < ns; ++s)
                    {
                        Svf tmp;
                        tmp.set (t, sr, curCut, sectionQ (type, slope, r, s));
                        auto& d = st[(size_t) c][(size_t) s];
                        d.a1 = tmp.a1; d.a2 = tmp.a2; d.a3 = tmp.a3; d.m0 = tmp.m0; d.m1 = tmp.m1; d.m2 = tmp.m2;
                    }
            }
            const float dk = driveS.next(), m = mixS.next() * fade;
            const float dn = dk > 1.001f ? 1.0f / std::pow (dk, 0.6f) : 1.0f;
            for (int c = 0; c < numCh; ++c)
            {
                const float x = ch[c][i];
                float y = dk > 1.001f ? std::tanh (x * dk) * dn : x;
                for (int s = 0; s < ns; ++s)
                {
                    auto& f = st[(size_t) c][(size_t) s];
                    y = f.process (y);
                    f.ic1 = saturate (f.ic1);      // the resonance (band-pass state) rounds off when it gets loud
                }
                ch[c][i] = m * y + (1.0f - m) * x;
            }
        }
    }

private:
    double sr = 48000;
    Params p;
    std::array<std::array<Svf, 2>, 2> st;
    Smoothed lcut, resoS, mixS, driveS, depthS, fadeS;
    Lfo lfo;
    float curCut = 1200;
    int countdown = 0, type = lp, slope = 24;
    bool switching = false;
    static float saturate (float v)
    {
        constexpr float knee = 1.6f, room = 0.8f;
        const float a = std::abs (v);
        if (a <= knee) return v;
        const float y = knee + room * std::tanh ((a - knee) / room);
        return v < 0 ? -y : y;
    }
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
        // balance: the side you pan towards stays as it is, the other fades out
        const float pan = clampv (p.pan, -1.0f, 1.0f);
        const float pl = pan <= 0.0f ? 1.0f : std::cos (pan * pif * 0.5f), pr = pan >= 0.0f ? 1.0f : std::cos (-pan * pif * 0.5f);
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
// Pitch detection (YIN, de Cheveigne & Kawahara 2002), then the period is refined to a fraction of a sample by
// finding where the signal correlates best with itself shifted, normalized by the energy of both parts (so a note
// fading away doesn't pull the reading sharp), with cubic interpolation and a golden-section search: accurate to a
// fraction of a cent. Returns 0 when nothing clear is playing.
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
    // how unlike itself shifted by tau (fractional) the signal is: 1 - normalized correlation
    const int Wr = n - tauMax - 3;
    auto diffAt = [&] (double tau)
    {
        const int k = (int) std::floor (tau);
        const float f = (float) (tau - k);
        double xy = 0, xx = 0, yy = 0;
        for (int i = 1; i < Wr; ++i)
        {
            const float xm1 = x[i + k - 1], x0 = x[i + k], x1 = x[i + k + 1], x2 = x[i + k + 2];
            const float c1 = 0.5f * (x1 - xm1), c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
            const double y = ((c3 * f + c2) * f + c1) * f + x0;
            xy += x[i] * y; xx += (double) x[i] * x[i]; yy += y * y;
        }
        return 1.0 - xy / std::sqrt (std::max (xx * yy, 1.0e-30));
    };
    double lo = best - 1.0, hi = best + 1.0;
    const double gr = 0.6180339887498949;
    double ta = hi - gr * (hi - lo), tb = lo + gr * (hi - lo), fa = diffAt (ta), fb = diffAt (tb);
    for (int it = 0; it < 28; ++it)
    {
        if (fa < fb) { hi = tb; tb = ta; fb = fa; ta = hi - gr * (hi - lo); fa = diffAt (ta); }
        else         { lo = ta; ta = tb; fa = fb; tb = lo + gr * (hi - lo); fb = diffAt (tb); }
    }
    return (float) (sr / (0.5 * (lo + hi)));
}
//==============================================================================
// What the tuner shows, from pitch readings 30 times a second: a new note must hold for a few readings before
// it is shown (a pick attack can fool any detector for a moment), the frequency is smoothed, and in Guitar or
// Bass mode the note is the nearest open string. Plain C++ so it can be tested on its own.
struct NoteTracker
{
    float hz = 0, cents = 0, shown = 0;
    int midi = -1, stringIndex = -1;      // stringIndex: which string (0 = lowest), in Guitar / Bass mode
    float refHz = 110;                    // the target note's frequency (for the reference tone)

    static const int* strings (int mode, int& count)
    {
        static const int guitar[] = { 40, 45, 50, 55, 59, 64 }, bass[] = { 28, 33, 38, 43 };
        count = mode == 1 ? 6 : mode == 2 ? 4 : 0;
        return mode == 1 ? guitar : bass;
    }

    // f: this reading (0 = nothing clear), a4: the A4 reference, mode: 0 chromatic, 1 guitar, 2 bass
    void update (float f, float a4, int mode)
    {
        bool accept = false;
        if (f > 0)
        {
            quiet = 0;
            if (hz > 0 && std::abs (1200.0f * std::log2 (f / hz)) < 60) { accept = true; candidateCount = 0; }
            else
            {
                candidateCount = candidate > 0 && std::abs (1200.0f * std::log2 (f / candidate)) < 40 ? candidateCount + 1 : 1;
                candidate = f;
                if (candidateCount >= 3 || hz <= 0) { accept = true; hz = 0; candidateCount = 0; }
            }
        }
        if (accept)
        {
            hz = hz > 0 ? hz + 0.4f * (f - hz) : f;
            const float m = 69.0f + 12.0f * std::log2 (hz / a4);
            int target = (int) std::lround (m);
            stringIndex = -1;
            int count = 0;
            const int* s = strings (mode, count);
            if (count > 0)
            {
                int best = 0;
                for (int i = 1; i < count; ++i) if (std::abs (m - s[i]) < std::abs (m - s[best])) best = i;
                target = s[best];
                stringIndex = best;
            }
            if (midi != target) shown = clampv ((m - target) * 100.0f, -50.0f, 50.0f);   // a new note: no glide across
            midi = target;
            cents = clampv ((m - target) * 100.0f, -50.0f, 50.0f);
            refHz = a4 * std::pow (2.0f, (target - 69) / 12.0f);
        }
        else if (f <= 0 && ++quiet > 20) { midi = -1; hz = 0; stringIndex = -1; }
        shown += (cents - shown) * 0.35f;
    }

private:
    float candidate = 0;
    int quiet = 0, candidateCount = 0;
};
} // namespace obs::dsp
