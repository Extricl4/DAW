#pragma once
#include "Core.h"

namespace obs::dsp
{
// 9-band EQ: low cut, shelves, bells, notch and high cut on state-variable filters, each shaped like its analog
// counterpart right up to the top of the range (see Svf::setMatched). Every setting glides (no zipper noise);
// switching a band on or off fades it, and changing its type or slope fades it out, switches, and fades it back.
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
            b.type = b.target.type; b.slope = b.target.slope; b.switching = false;
            b.dirty = true;
            for (auto& c : b.sec) for (auto& s : c) s.reset();
        }
        out.prepare (sr, 25);
        out.reset (dbToGain (outDb));
        countdown = 0;
    }

    void reset() { for (auto& b : bands) for (auto& c : b.sec) for (auto& s : c) s.reset(); }

    void setBand (int i, const Band& nb)
    {
        auto& b = bands[(size_t) i];
        b.target = nb;
        b.lf.set (std::log2 (clampv (nb.freq, 10.0f, 22000.0f)));
        b.g.set (nb.gain);
        b.lq.set (std::log2 (clampv (nb.q, 0.05f, 24.0f)));
        if (nb.type != b.type || nb.slope != b.slope)
        {
            if (b.amt.cur < 1.0e-3f && b.amt.target < 1.0e-3f) switchNow (b);    // silent anyway
            else b.switching = true;
        }
        b.amt.set (nb.on && ! b.switching ? 1.0f : 0.0f);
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
                countdown = step;
                for (auto& b : bands)
                    if (b.dirty || b.lf.moving() || b.g.moving() || b.lq.moving())
                    {
                        // step the smoothers a few samples at a time and rebuild the filters
                        for (int k = 0; k < step; ++k) { b.lf.next(); b.g.next(); b.lq.next(); }
                        configure (b, std::exp2 (b.lf.cur), b.g.cur, std::exp2 (b.lq.cur));
                        b.dirty = false;
                    }
            }
            const float og = out.next();
            for (auto& b : bands)
            {
                if (b.rampLeft > 0)
                {
                    // glide the filters towards the settings worked out for a few samples ahead
                    for (int s = 0; s < b.numSec; ++s)
                        for (auto& c : b.sec)
                        {
                            auto& f = c[(size_t) s];
                            const auto& d = b.delta[(size_t) s];
                            f.a1 += d[0]; f.a2 += d[1]; f.a3 += d[2]; f.m0 += d[3]; f.m1 += d[4]; f.m2 += d[5];
                        }
                    --b.rampLeft;
                }
                b.amtNow = b.amt.next();
                if (b.switching && b.amtNow < 1.0e-3f)
                {
                    // faded out: now change the type or slope, then fade back in
                    switchNow (b);
                    b.amt.set (b.target.on ? 1.0f : 0.0f);
                }
            }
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
    // what band i is designed to do at `freq` (its analog model), in dB
    double analogDb (int i, double freq) const
    {
        const auto& b = bands[(size_t) i];
        if (! b.target.on) return 0.0;
        Svf tmp[4];
        int ns = 0;
        build (tmp, ns, b.target.type, b.target.slope, b.target.freq, b.target.gain, b.target.q);
        double m = 1.0;
        for (int s = 0; s < ns; ++s) m *= std::abs (tmp[s].analog (freq));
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
        int type = bell, slope = 24;        // what the filters are built as right now
        Smoothed lf, g, lq, amt;
        float amtNow = 1;
        std::array<std::array<Svf, 4>, 2> sec;
        std::array<std::array<float, 6>, 4> delta {};
        int numSec = 1, rampLeft = 0;
        bool dirty = true, switching = false;
    };
    static constexpr int step = 32;     // filters worked out every 32 samples, and glided between
    void switchNow (State& b)
    {
        b.type = b.target.type; b.slope = b.target.slope;
        b.switching = false;
        for (auto& c : b.sec) for (auto& s : c) s.reset();
        b.dirty = true;
        countdown = 0;      // rebuild the filters on the very next sample
    }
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
            case lowShelf:  ns = 1; s[0].setMatched (Svf::lowShelf, sr, f, q, gain); break;
            case highShelf: ns = 1; s[0].setMatched (Svf::highShelf, sr, f, q, gain); break;
            case notchT:    ns = 1; s[0].setMatched (Svf::notch, sr, f, q); break;
            case lowCut:
            case highCut:
            {
                const auto t = type == lowCut ? Svf::highPass : Svf::lowPass;
                if (slope <= 12) { ns = 1; s[0].setMatched (t, sr, f, q); }
                else if (slope <= 24) { ns = 2; for (int i = 0; i < 2; ++i) s[i].setMatched (t, sr, f, q24[i] * (i == 1 ? res : 1.0)); }
                else { ns = 4; for (int i = 0; i < 4; ++i) s[i].setMatched (t, sr, f, q48[i] * (i == 3 ? res : 1.0)); }
                break;
            }
            default: ns = 1; s[0].setMatched (Svf::bell, sr, f, q, gain); break;
        }
    }

    void configure (State& b, double f, double gain, double q)
    {
        Svf tmp[4];
        int ns = 1;
        build (tmp, ns, b.type, b.slope, f, gain, q);
        // a fresh start jumps straight there; a move glides there over the next few samples
        const bool jump = b.dirty || ns != b.numSec;
        b.numSec = ns;
        for (int s = 0; s < ns; ++s)
        {
            const auto& t = tmp[s];
            auto& cur = b.sec[0][(size_t) s];
            const float inv = 1.0f / step;
            b.delta[(size_t) s] = { (t.a1 - cur.a1) * inv, (t.a2 - cur.a2) * inv, (t.a3 - cur.a3) * inv, (t.m0 - cur.m0) * inv, (t.m1 - cur.m1) * inv, (t.m2 - cur.m2) * inv };
            for (auto& c : b.sec)
            {
                auto& d = c[(size_t) s];
                if (jump) { d.a1 = t.a1; d.a2 = t.a2; d.a3 = t.a3; d.m0 = t.m0; d.m1 = t.m1; d.m2 = t.m2; }
                d.g = t.g; d.k = t.k;
            }
        }
        b.rampLeft = jump ? 0 : step;
    }
};
} // namespace obs::dsp
