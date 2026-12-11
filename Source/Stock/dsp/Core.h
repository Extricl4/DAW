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
// A parameter that glides to new values instead of jumping (no zipper noise or clicks).
struct Smoothed
{
    float cur = 0.0f, target = 0.0f, coef = 0.0f;
    void prepare (double sr, double ms)   { coef = onePoleCoef (sr, ms); }
    void reset (float v)                  { cur = target = v; }
    void set (float v)                    { target = v; }
    float next()                          { cur = target + coef * (cur - target); return cur; }
    bool moving() const                   { return std::abs (cur - target) > 1.0e-6f * (1.0f + std::abs (target)); }
};

//==============================================================================
// Andrew Simper's trapezoidal state-variable filter (Cytomic, 2013): stable while its
// settings move every sample, and one structure for every shape an EQ needs.
struct Svf
{
    enum Type { lowPass, highPass, bandPass, notch, allPass, bell, lowShelf, highShelf };

    float a1 = 1, a2 = 0, a3 = 0, m0 = 1, m1 = 0, m2 = 0;
    float ic1 = 0, ic2 = 0;
    double g = 0.1, k = 1.4;          // kept for drawing the response

    void reset() { ic1 = ic2 = 0; }

    void set (Type t, double sr, double freq, double q, double gainDb = 0.0)
    {
        freq = clampv (freq, 5.0, sr * 0.49);
        q = std::max (q, 0.025);
        const double A = std::pow (10.0, gainDb / 40.0);
        g = std::tan (pi * freq / sr);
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
            case lowShelf:  g /= std::sqrt (A); M0 = 1; M1 = k * (A - 1); M2 = A * A - 1; break;
            case highShelf: g *= std::sqrt (A); M0 = A * A; M1 = k * (1 - A) * A; M2 = 1 - A * A; break;
        }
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

    // d = how many samples ago (>= 1); the newest sample pushed is d = 0
    inline float read (float d) const
    {
        d = std::max (d, 1.0f);
        const float p = (float) (w - 1) - d;
        const float fl = std::floor (p);
        const float f = p - fl;
        const int i = (int) fl;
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
