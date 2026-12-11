#pragma once
#include "Core.h"

namespace obs::dsp
{
// 9-band EQ: low cut, shelves, bells, notch and high cut on state-variable filters.
// Every setting glides (no zipper noise), and switching a band on or off fades it in or out.
class Eq
{
public:
    enum Type { lowCut, lowShelf, bell, notchT, highShelf, highCut };
    struct Band { int type = bell; float freq = 1000, gain = 0, q = 0.71f; int slope = 24; bool on = true; };
    static constexpr int numBands = 9;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (auto& b : bands)
        {
            b.lf.prepare (sr, 25); b.g.prepare (sr, 25); b.lq.prepare (sr, 25); b.amt.prepare (sr, 12);
            b.lf.reset (std::log2 (b.target.freq)); b.g.reset (b.target.gain); b.lq.reset (std::log2 (b.target.q));
            b.amt.reset (b.target.on ? 1.0f : 0.0f);
            b.dirty = true;
            for (auto& c : b.sec) for (auto& s : c) s.reset();
        }
        out.prepare (sr, 25);
        out.reset (dbToGain (outDb));
        countdown = 0;
    }

    void setBand (int i, const Band& nb)
    {
        auto& b = bands[(size_t) i];
        if (nb.type != b.target.type || nb.slope != b.target.slope)
        {
            for (auto& c : b.sec) for (auto& s : c) s.reset();
            b.dirty = true;
        }
        b.target = nb;
        b.lf.set (std::log2 (clampv (nb.freq, 10.0f, 22000.0f)));
        b.g.set (nb.gain);
        b.lq.set (std::log2 (clampv (nb.q, 0.05f, 24.0f)));
        b.amt.set (nb.on ? 1.0f : 0.0f);
    }
    const Band& getBand (int i) const     { return bands[(size_t) i].target; }
    void setOutputDb (float db)           { outDb = db; out.set (dbToGain (db)); }

    void process (float* const* ch, int numCh, int n)
    {
        numCh = std::min (numCh, 2);
        for (int i = 0; i < n; ++i)
        {
            if (countdown-- <= 0)
            {
                countdown = 16;
                for (auto& b : bands)
                    if (b.dirty || b.lf.moving() || b.g.moving() || b.lq.moving())
                    {
                        // step the smoothers 16 samples at a time and rebuild the filters
                        for (int k = 0; k < 16; ++k) { b.lf.next(); b.g.next(); b.lq.next(); }
                        configure (b, std::exp2 (b.lf.cur), b.g.cur, std::exp2 (b.lq.cur));
                        b.dirty = false;
                    }
            }
            const float og = out.next();
            for (auto& b : bands) b.amtNow = b.amt.next();
            for (int c = 0; c < numCh; ++c)
            {
                float x = ch[c][i];
                for (auto& b : bands)
                {
                    if (b.amtNow <= 0.0f) continue;
                    float y = x;
                    for (int s = 0; s < b.numSec; ++s) y = b.sec[(size_t) c][(size_t) s].process (y);
                    x = b.amtNow >= 1.0f ? y : x + b.amtNow * (y - x);
                }
                ch[c][i] = x * og;
            }
        }
    }

    // what band i does at `freq`, in dB (for drawing)
    double bandDb (int i, double freq) const
    {
        const auto& b = bands[(size_t) i];
        if (! b.target.on) return 0.0;
        Svf tmp[4];
        int ns = 0;
        build (tmp, ns, b.target.type, b.target.slope, b.target.freq, b.target.gain, b.target.q);
        double m = 1.0;
        for (int s = 0; s < ns; ++s) m *= std::abs (tmp[s].response (freq, sr));
        return 20.0 * std::log10 (std::max (m, 1.0e-9));
    }
    double totalDb (double freq) const
    {
        double d = outDb;
        for (int i = 0; i < numBands; ++i) d += bandDb (i, freq);
        return d;
    }
    double sampleRate() const { return sr; }

private:
    struct State
    {
        Band target;
        Smoothed lf, g, lq, amt;
        float amtNow = 1;
        std::array<std::array<Svf, 4>, 2> sec;
        int numSec = 1;
        bool dirty = true;
    };
    std::array<State, numBands> bands;
    Smoothed out;
    float outDb = 0;
    double sr = 48000;
    int countdown = 0;

    void build (Svf* s, int& ns, int type, int slope, double f, double gain, double q) const
    {
        static const double q24[] = { 0.5412, 1.3066 }, q48[] = { 0.5098, 0.6013, 0.9000, 2.5629 };
        const double res = q / 0.7071;
        switch (type)
        {
            case lowShelf:  ns = 1; s[0].set (Svf::lowShelf, sr, f, q, gain); break;
            case highShelf: ns = 1; s[0].set (Svf::highShelf, sr, f, q, gain); break;
            case notchT:    ns = 1; s[0].set (Svf::notch, sr, f, q); break;
            case lowCut:
            case highCut:
            {
                const auto t = type == lowCut ? Svf::highPass : Svf::lowPass;
                if (slope <= 12) { ns = 1; s[0].set (t, sr, f, q); }
                else if (slope <= 24) { ns = 2; for (int i = 0; i < 2; ++i) s[i].set (t, sr, f, q24[i] * (i == 1 ? res : 1.0)); }
                else { ns = 4; for (int i = 0; i < 4; ++i) s[i].set (t, sr, f, q48[i] * (i == 3 ? res : 1.0)); }
                break;
            }
            default: ns = 1; s[0].set (Svf::bell, sr, f, q, gain); break;
        }
    }

    void configure (State& b, double f, double gain, double q)
    {
        Svf tmp[4];
        int ns = 1;
        build (tmp, ns, b.target.type, b.target.slope, f, gain, q);
        b.numSec = ns;
        for (auto& c : b.sec)
            for (int s = 0; s < ns; ++s)
            {
                auto& d = c[(size_t) s];
                d.a1 = tmp[s].a1; d.a2 = tmp[s].a2; d.a3 = tmp[s].a3;
                d.m0 = tmp[s].m0; d.m1 = tmp[s].m1; d.m2 = tmp[s].m2; d.g = tmp[s].g; d.k = tmp[s].k;
            }
    }
};
} // namespace obs::dsp
