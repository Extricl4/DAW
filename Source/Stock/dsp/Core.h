#pragma once
// Obsidian stock plugins: the shared building blocks of their sound.
// Plain C++ (no JUCE), so every part can be tested on its own.
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>

namespace obs::dsp
{
constexpr double pi = 3.14159265358979323846;
constexpr float pif = 3.14159265358979323846f;

inline float dbToGain (float db)              { return std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g)               { return 20.0f * std::log10 (std::max (g, 1.0e-9f)); }
template <typename T> inline T clampv (T v, T lo, T hi) { return std::min (hi, std::max (lo, v)); }

// coefficient for a one-pole smoother reaching ~63% of a step in `ms`
inline float onePoleCoef (double sr, double ms)
{
    return ms <= 0.0 ? 0.0f : (float) std::exp (-1.0 / (0.001 * ms * sr));
}

//==============================================================================
// A parameter that glides to new values instead of jumping (no zipper noise or clicks). Two smoothing
// stages in a row, so even the start of a glide is gentle (one stage alone starts with a kink).
// (The glide runs in double precision: in float, a slow glide towards a big value - a delay time in samples -
// stalls a few samples short, when each step becomes smaller than the number's resolution.)
struct Smoothed
{
    float cur = 0.0f, target = 0.0f;
    void prepare (double sr, double ms)   { coef = ms <= 0.0 ? 0.0 : std::exp (-1.0 / (0.001 * ms * 0.5 * sr)); }
    void reset (float v)                  { cur = target = v; c = m = v; }
    void set (float v)                    { target = v; }
    float next()                          { m = target + coef * (m - target); c = m + coef * (c - m); cur = (float) c; return cur; }
    double value() const                  { return c; }      // the current value at full precision
    bool moving() const
    {
        const double tol = 1.0e-6 * (1.0 + std::abs ((double) target));
        return std::abs (c - target) > tol || std::abs (m - target) > tol;
    }
private:
    double c = 0.0, m = 0.0, coef = 0.0;
};

//==============================================================================
// Andrew Simper's trapezoidal state-variable filter (Cytomic, 2013): stable while its
// settings move every sample, and one structure for every shape an EQ needs.
struct Svf
{
    enum Type { lowPass, highPass, bandPass, notch, allPass, bell, lowShelf, highShelf };

    float a1 = 1, a2 = 0, a3 = 0, m0 = 1, m1 = 0, m2 = 0;
    float ic1 = 0, ic2 = 0;
    double g = 0.1, k = 1.4;                                  // the digital filter as built (for drawing)
    double pk = 1.4, pm0 = 1, pm1 = 0, pm2 = 0, pf = 1000;   // the analog filter it stands for: H(s) = pm0 + (pm1 s + pm2) / (s^2 + pk s + 1), s = j f / pf
    Type type = bell;

    void reset() { ic1 = ic2 = 0; }

    void set (Type t, double sr, double freq, double q, double gainDb = 0.0)
    {
        freq = clampv (freq, 5.0, sr * 0.49);
        q = std::max (q, 0.025);
        const double A = std::pow (10.0, gainDb / 40.0);
        double gs = 1.0;
        k = 1.0 / q;
        double M0 = 0, M1 = 0, M2 = 0;
        switch (t)
        {
            case lowPass:   M2 = 1; break;
            case highPass:  M0 = 1; M1 = -k; M2 = -1; break;
            case bandPass:  M1 = 1; break;
            case notch:     M0 = 1; M1 = -k; break;
            case allPass:   M0 = 1; M1 = -2 * k; break;
            case bell:      k = 1.0 / (q * A); M0 = 1; M1 = k * (A * A - 1); break;
            case lowShelf:  gs = 1.0 / std::sqrt (A); M0 = 1; M1 = k * (A - 1); M2 = A * A - 1; break;
            case highShelf: gs = std::sqrt (A); M0 = A * A; M1 = k * (1 - A) * A; M2 = 1 - A * A; break;
        }
        pk = k; pm0 = M0; pm1 = M1; pm2 = M2; pf = freq * gs; type = t;
        g = std::tan (pi * freq / sr) * gs;
        build (M0, M1, M2);
    }

    // the analog response this filter is designed after
    std::complex<double> analog (double freq) const
    {
        const std::complex<double> s (0.0, freq / pf);
        return pm0 + (pm1 * s + pm2) / (s * s + pk * s + 1.0);
    }
    double analogMag2 (double freq) const { return std::norm (analog (freq)); }

    static bool solve3 (double (&a)[3][3], double (&b)[3], double (&x)[3])
    {
        const double det = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0])
                         + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
        if (! (std::abs (det) > 1.0e-300)) return false;
        for (int c = 0; c < 3; ++c)
        {
            double m[3][3];
            for (int r = 0; r < 3; ++r) for (int k2 = 0; k2 < 3; ++k2) m[r][k2] = k2 == c ? b[r] : a[r][k2];
            x[c] = (m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
                    + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0])) / det;
        }
        return std::isfinite (x[0] + x[1] + x[2]);
    }

    // The same filter, but shaped like the analog one all the way up to the top of the range. The bilinear design
    // above squeezes everything near the top together ("cramping": a 10 kHz bell turns narrow and lopsided at
    // 44.1 kHz). The matched design puts the poles where the analog poles land (impulse invariance) and solves the
    // zeros so the level follows the analog filter's (after
    // M. Vicanek, "Matched Second Order Digital Filters", 2016), here with the zeros fitted over the whole range
    // instead of at three points, which also suits shelves and bands near the top. Both designs are compared with the analog curve across the
    // range and blended towards whichever is closer, so a setting the matched design can't reach (a band hanging
    // over the top of the range) still lands as close as a second-order filter can, and moving a band never jumps.
    void setMatched (Type t, double sr, double freq, double q, double gainDb = 0.0)
    {
        set (t, sr, freq, q, gainDb);
        Biquad bl = bilinearBiquad(), mt;
        if (! matchedBiquad (sr, mt)) return;
        // well below the top of the range the matched design is the closer one anyway
        if (pf < 0.2 * sr && freq < 0.2 * sr) { fromBiquad (mt.b0, mt.b1, mt.b2, mt.a1, mt.a2); return; }
        double eM = 0.0, eB = 0.0;
        auto dB = [] (double m2) { return std::max (-30.0, 10.0 * std::log10 (m2 + 1.0e-30)); };
        for (int i = 0; i <= 18; ++i)
        {
            const double f = i == 18 ? std::min (freq, sr * 0.475) : 20.0 * std::pow (sr * 0.475 / 20.0, i / 17.0);
            const double w = 2.0 * pi * f / sr, a = dB (analogMag2 (f));
            eM = std::max (eM, std::abs (a - dB (mt.mag2 (w))));
            eB = std::max (eB, std::abs (a - dB (bl.mag2 (w))));
        }
        const double wm = eB * eB / (eM * eM + eB * eB + 1.0e-18);
        const Biquad r = Biquad::blend (bl, mt, wm);
        fromBiquad (r.b0, r.b1, r.b2, r.a1, r.a2);
    }

    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double mag2 (double w) const
        {
            const std::complex<double> z1 = std::polar (1.0, -w), z2 = z1 * z1;
            return std::norm ((b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2));
        }
        // (the stable region of a1, a2 is a triangle, so any mix of two stable filters is stable too)
        static Biquad blend (const Biquad& x, const Biquad& y, double wy)
        {
            const double wx = 1.0 - wy;
            return { wx * x.b0 + wy * y.b0, wx * x.b1 + wy * y.b1, wx * x.b2 + wy * y.b2, wx * x.a1 + wy * y.a1, wx * x.a2 + wy * y.a2 };
        }
    };

    Biquad bilinearBiquad() const
    {
        const double n2 = pm0, n1 = pm0 * k + pm1, n0 = pm0 + pm2, D0 = 1.0 + k * g + g * g;
        return { (n2 + n1 * g + n0 * g * g) / D0, (2.0 * n0 * g * g - 2.0 * n2) / D0, (n2 - n1 * g + n0 * g * g) / D0,
                 (2.0 * g * g - 2.0) / D0, (1.0 - k * g + g * g) / D0 };
    }

    bool matchedBiquad (double sr, Biquad& out) const
    {
        const double wc = 2.0 * pi * pf / sr, zeta = 0.5 * pk;
        double a1d, a2d;
        if (zeta < 1.0)
        {
            const double th = wc * std::sqrt (1.0 - zeta * zeta);
            if (th > 0.96 * pi) return false;
            const double r = std::exp (-zeta * wc);
            a1d = -2.0 * r * std::cos (th);
            a2d = r * r;
        }
        else
        {
            const double sq = std::sqrt (zeta * zeta - 1.0);
            a1d = -(std::exp (wc * (-zeta + sq)) + std::exp (wc * (-zeta - sq)));
            a2d = std::exp (-2.0 * zeta * wc);
        }
        out.a1 = a1d; out.a2 = a2d;
        if (type == notch)
        {
            // zeros exactly on the notch frequency (a notch must go all the way down), level right at 0 Hz
            const double w0 = 2.0 * pi * pf / sr, c = (1.0 + a1d + a2d) / (2.0 - 2.0 * std::cos (w0));
            out.b0 = c; out.b1 = -2.0 * c * std::cos (w0); out.b2 = c;
            return std::isfinite (c);
        }
        // zeros: least-squares fit of the squared magnitude (in Vicanek's phi form, where it is linear) to the
        // analog curve at 25 frequencies, 0 Hz and the top held tightly
        const double A0 = (1 + a1d + a2d) * (1 + a1d + a2d), A1 = (1 - a1d + a2d) * (1 - a1d + a2d), A2 = -4.0 * a2d;
        // 0 Hz, 17 points spread over the range, and 6 close around the centre (so narrow bands are followed too)
        constexpr int nSpread = 17, nNear = 6, np = 1 + nSpread + nNear;
        double ph[np][3], T[np], Tmax = 0.0;
        const double ratio = std::pow (sr * 0.5 / 20.0, 1.0 / (nSpread - 1)), fc = std::min (pf, sr * 0.45);
        static constexpr double near[nNear] = { 0.7, 0.82, 0.92, 1.0, 1.1, 1.25 };
        double fNext = 20.0;
        for (int i = 0; i < np; ++i)
        {
            double f = 0.0;
            if (i > 0 && i <= nSpread) { f = fNext; fNext *= ratio; }
            else if (i > nSpread) f = std::min (fc * near[i - nSpread - 1], sr * 0.5);
            const double w = 2.0 * pi * std::min (f, sr * 0.5) / sr, s2 = std::sin (w * 0.5);
            ph[i][1] = s2 * s2; ph[i][0] = 1.0 - ph[i][1]; ph[i][2] = 4.0 * ph[i][0] * ph[i][1];
            T[i] = analogMag2 (f) * (A0 * ph[i][0] + A1 * ph[i][1] + A2 * ph[i][2]);
            Tmax = std::max (Tmax, T[i]);
        }
        double N[3][3] = {}, rhs[3] = {};
        for (int i = 0; i < np; ++i)
        {
            // relative error (so every level counts the same), ignoring what is 30 dB below the loudest part
            double wt = 1.0 / std::max (T[i], 1.0e-3 * Tmax);
            if (i == 0 || i == nSpread) wt *= 30.0;       // 0 Hz and the top held tightly
            wt *= wt;
            for (int r = 0; r < 3; ++r)
            {
                rhs[r] += wt * ph[i][r] * T[i];
                for (int c = 0; c < 3; ++c) N[r][c] += wt * ph[i][r] * ph[i][c];
            }
        }
        double B[3];
        if (type == highPass)
        {
            // nothing at all passes at 0 Hz: solve for the other two only
            const double det = N[1][1] * N[2][2] - N[1][2] * N[2][1];
            if (! (std::abs (det) > 1.0e-300)) return false;
            B[0] = 0.0;
            B[1] = (rhs[1] * N[2][2] - N[1][2] * rhs[2]) / det;
            B[2] = (N[1][1] * rhs[2] - rhs[1] * N[2][1]) / det;
        }
        else if (! solve3 (N, rhs, B)) return false;
        const double B0 = B[0], B1 = B[1], B2 = B[2];
        // the numerator from its squared-magnitude form (a hair below zero = zeros on the unit circle, as in a notch)
        const double r0 = std::sqrt (std::max (B0, 0.0)), r1 = std::sqrt (std::max (B1, 0.0));
        const double W = 0.5 * (r0 + r1);
        double disc = W * W + B2;
        if (disc < 0.0 && disc > -1.0e-7 * W * W) disc = 0.0;
        if (! (disc >= 0.0) || ! (W > 0.0)) return false;
        out.b0 = 0.5 * (W + std::sqrt (disc));
        out.b1 = 0.5 * (r0 - r1);
        out.b2 = -B2 / (4.0 * out.b0);
        return std::isfinite (out.b0 + out.b1 + out.b2);
    }

    // takes any stable digital biquad (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2) into this structure
    bool fromBiquad (double b0, double b1, double b2, double a1d, double a2d)
    {
        const double P = 1.0 + a1d + a2d, M = 1.0 - a1d + a2d;
        if (! (P > 0.0) || ! (M > 0.0) || ! (a2d < 1.0)) return false;
        const double gg = std::sqrt (P / M), kk = 2.0 * (1.0 - a2d) / (M * gg), D0 = 1.0 + kk * gg + gg * gg;
        const double n0 = (b0 + b1 + b2) * D0 / (4.0 * gg * gg), n2 = (b0 - b1 + b2) * D0 * 0.25, n1 = (b0 - b2) * D0 / (2.0 * gg);
        if (! std::isfinite (n0 + n1 + n2 + gg + kk)) return false;
        g = gg; k = kk;
        build (n2, n1 - n2 * kk, n0 - n2);
        return true;
    }

    void build (double M0, double M1, double M2)
    {
        const double A1 = 1.0 / (1.0 + g * (g + k));
        a1 = (float) A1; a2 = (float) (g * A1); a3 = (float) (g * g * A1);
        m0 = (float) M0; m1 = (float) M1; m2 = (float) M2;
    }

    inline float process (float v0)
    {
        const float v3 = v0 - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;
        return m0 * v0 + m1 * v1 + m2 * v2;
    }

    // the exact response of these settings at `freq` (for drawing curves)
    std::complex<double> response (double freq, double sr) const
    {
        const double w = 2.0 * pi * std::min (freq, sr * 0.4999) / sr;
        const std::complex<double> s (0.0, std::tan (w * 0.5) / g);
        const auto den = s * s + k * s + 1.0;
        return (double) m0 + ((double) m1 * s + (double) m2) / den;
    }
};

//==============================================================================
// TPT one-pole (low pass, high pass and all pass outputs)
struct OnePole
{
    float G = 0.5f, s = 0.0f;
    void set (double sr, double freq)  { const double g = std::tan (pi * clampv (freq, 1.0, sr * 0.49) / sr); G = (float) (g / (1.0 + g)); }
    void reset()                       { s = 0; }
    inline float lp (float x)          { const float v = (x - s) * G; const float y = v + s; s = y + v; return y; }
    inline float hp (float x)          { return x - lp (x); }
    inline float ap (float x)          { return 2.0f * lp (x) - x; }
};

// removes DC (needed after anything asymmetric)
struct DcBlock
{
    float x1 = 0, y1 = 0, R = 0.9995f;
    void prepare (double sr)          { R = (float) std::exp (-2.0 * pi * 8.0 / sr); }
    void reset()                      { x1 = y1 = 0; }
    inline float process (float x)    { const float y = x - x1 + R * y1; x1 = x; y1 = y; return y; }
};

//==============================================================================
// A delay line read at any fractional position, with 4-point Hermite interpolation
// (clean when the delay time moves, unlike linear interpolation).
struct DelayLine
{
    std::vector<float> buf;
    int mask = 0, w = 0;

    void prepare (int maxDelaySamples)
    {
        int size = 16;
        while (size < maxDelaySamples + 8) size <<= 1;
        buf.assign ((size_t) size, 0.0f);
        mask = size - 1;
        w = 0;
    }
    void reset()                       { std::fill (buf.begin(), buf.end(), 0.0f); }
    inline void push (float x)         { buf[(size_t) w] = x; w = (w + 1) & mask; }
    inline float tap (int d) const     { return buf[(size_t) ((w - 1 - d) & mask)]; }

    // d = how many samples ago (>= 1); the newest sample pushed is d = 0. (The whole and fractional parts are
    // kept apart, so even seconds into a long line the position is exact, not rounded to 1/32 of a sample.)
    inline float read (double d) const
    {
        d = std::max (d, 1.0);
        const double whole = std::floor (d);
        const float frac = (float) (d - whole);
        int i = w - 1 - (int) whole;
        float f = 0.0f;
        if (frac > 0.0f) { --i; f = 1.0f - frac; }
        const float xm1 = buf[(size_t) ((i - 1) & mask)], x0 = buf[(size_t) (i & mask)];
        const float x1 = buf[(size_t) ((i + 1) & mask)], x2 = buf[(size_t) ((i + 2) & mask)];
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * f + c2) * f + c1) * f + x0;
    }
};

//==============================================================================
struct Lfo
{
    double phase = 0.0, inc = 0.0;
    void set (double sr, double hz)        { inc = hz / sr; }
    inline float sine()                    { const float v = (float) std::sin (2.0 * pi * phase); advance(); return v; }
    inline void advance()                  { phase += inc; if (phase >= 1.0) phase -= 1.0; }
    static float shape (double p, int kind) // 0 sine, 1 triangle, 2 soft square; returns -1..1
    {
        p -= std::floor (p);
        if (kind == 1) return (float) (1.0 - 4.0 * std::abs (p - 0.5));
        const double s = std::sin (2.0 * pi * p);
        if (kind == 2) return (float) (std::tanh (6.0 * s) / std::tanh (6.0));
        return (float) s;
    }
};

// level follower (peak, in linear gain) with separate attack and release
struct Follower
{
    float env = 0, att = 0, rel = 0;
    void prepare (double sr, double attackMs, double releaseMs) { att = onePoleCoef (sr, attackMs); rel = onePoleCoef (sr, releaseMs); }
    void reset()                     { env = 0; }
    inline float process (float x)
    {
        x = std::abs (x);
        env = x > env ? x + att * (env - x) : x + rel * (env - x);
        return env;
    }
};

// Ducking: turns something down while the input plays, and lets it come back soon after it stops.
// Full ducking from about -15 dBFS peaks up, none below -45; the turn-down takes ~15 ms, the way back ~200 ms.
struct Ducker
{
    Follower env;
    float gDb = 0, aDown = 0, aUp = 0;
    void prepare (double sr)
    {
        env.prepare (sr, 5, 90);
        aDown = (float) std::exp (-1.0 / (0.015 * sr));
        aUp = (float) std::exp (-1.0 / (0.2 * sr));
        reset();
    }
    void reset() { env.reset(); gDb = 0; }
    float process (float inAbs, float amount, float maxDb)
    {
        const float e = gainToDb (env.process (inAbs));
        const float target = -amount * maxDb * clampv ((e + 45.0f) / 30.0f, 0.0f, 1.0f);
        gDb = target + (target < gDb ? aDown : aUp) * (gDb - target);
        return dbToGain (gDb);
    }
};

// equal-power dry / wet
inline void equalPowerMix (float mix, float& dry, float& wet)
{
    dry = std::cos (mix * pif * 0.5f);
    wet = std::sin (mix * pif * 0.5f);
}

// a soft limit used inside feedback loops so nothing can run away
inline float softClip (float x)
{
    if (x > 1.5f) return 1.0f;
    if (x < -1.5f) return -1.0f;
    return x - (4.0f / 27.0f) * x * x * x;
}

// clean up to -1 dBFS, then rounds off smoothly (never above 1.15) - for feedback paths
inline float safeLimit (float x)
{
    const float a = std::abs (x);
    if (a <= 0.9f) return x;
    const float y = 0.9f + 0.25f * std::tanh ((a - 0.9f) / 0.25f);
    return x < 0 ? -y : y;
}

// 8 x 8 Hadamard (orthogonal, energy preserving), in place
inline void hadamard8 (float* v)
{
    for (int h = 1; h < 8; h <<= 1)
        for (int i = 0; i < 8; i += h * 2)
            for (int j = i; j < i + h; ++j)
            {
                const float a = v[j], b = v[j + h];
                v[j] = a + b;
                v[j + h] = a - b;
            }
    const float s = 0.35355339f;
    for (int i = 0; i < 8; ++i) v[i] *= s;
}

// Householder reflection (orthogonal): v - 2/N * sum(v)
inline void householder8 (float* v)
{
    float sum = 0;
    for (int i = 0; i < 8; ++i) sum += v[i];
    sum *= -0.25f;
    for (int i = 0; i < 8; ++i) v[i] += sum;
}
} // namespace obs::dsp
