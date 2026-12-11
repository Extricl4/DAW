#pragma once
#include "Core.h"

namespace obs::dsp
{
// Stereo / ping-pong delay. The time glides like tape when changed (no clicks), the repeats pass
// through a low cut and a tone (high cut), with a soft limit on what is fed back, so even 95% feedback never runs away.
// Wobble adds a slow tape-like pitch drift; Duck turns the echoes down while you play. While the time is
// still, the repeats are read at whole samples, so even the 20th repeat is as bright as the first.
class Delay
{
public:
    struct Params { float timeMs = 375, feedback = 0.38f, toneHz = 6500, lowCutHz = 150, mix = 0.25f, width = 1.0f, wobble = 0, duck = 0; bool pingPong = true; };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (auto& l : line) l.prepare ((int) (2.06 * sr) + 64);
        timeS.prepare (sr, 90); mixS.prepare (sr, 20); widthS.prepare (sr, 20); fbS.prepare (sr, 20); wobS.prepare (sr, 60); duckS.prepare (sr, 40);
        duckF.prepare (sr, 4, 260);
        wob.set (sr, 0.7); drift.set (sr, 0.13);
        reset();
        set (p);
        for (auto* x : { &timeS, &mixS, &widthS, &fbS, &wobS, &duckS }) x->reset (x->target);
    }
    void reset()
    {
        for (auto& l : line) l.reset();
        for (auto& f : lc) f.reset();
        for (auto& f : hc) f.reset();
        duckF.reset();
    }
    void set (const Params& np)
    {
        p = np;
        timeS.set ((float) std::round (clampv (p.timeMs, 1.0f, 2000.0f) * 0.001 * sr));
        mixS.set (p.mix); widthS.set (p.width); fbS.set (clampv (p.feedback, 0.0f, 0.95f));
        wobS.set (clampv (p.wobble, 0.0f, 1.0f)); duckS.set (clampv (p.duck, 0.0f, 1.0f));
        for (int c = 0; c < 2; ++c)
        {
            lc[c].set (Svf::highPass, sr, std::max (20.0f, p.lowCutHz), 0.6);
            hc[c].set (Svf::lowPass, sr, std::min (20000.0f, p.toneHz), 0.6);
        }
    }

    void process (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float dL = L[i], dR = R[i];
            const bool still = ! timeS.moving();
            float d = timeS.next();
            const float wobDepth = wobS.next() * (float) (0.0035 * sr);
            float yL, yR;
            // (this sample isn't written yet, so the newest one in the line is already 1 sample old)
            if (wobDepth > 1.0e-3f)
            {
                d += wobDepth * (0.75f * wob.sine() + 0.25f * drift.sine()) + wobDepth;
                yL = line[0].read (d - 1.0f); yR = line[1].read (d - 1.0f);
            }
            else if (still)
            {
                const int k = (int) std::lround (d) - 1;
                yL = line[0].tap (k); yR = line[1].tap (k);
            }
            else { yL = line[0].read (d - 1.0f); yR = line[1].read (d - 1.0f); }
            const float fb = fbS.next();
            auto shape = [&] (int c, float v) { v = lc[c].process (v); if (p.toneHz < 19900.0f) v = hc[c].process (v); return v; };
            const float fL = shape (0, yL), fR = shape (1, yR);
            if (p.pingPong)
            {
                line[0].push (safeLimit (0.5f * (dL + dR) + fb * fR));
                line[1].push (safeLimit (fb * fL));
            }
            else
            {
                line[0].push (safeLimit (dL + fb * fL));
                line[1].push (safeLimit (dR + fb * fR));
            }
            // what you hear of the echoes: the filtered repeats
            float wl = fL, wr = fR;
            const float w = widthS.next();
            const float mid = 0.5f * (wl + wr), side = 0.5f * (wl - wr) * w;
            wl = mid + side; wr = mid - side;
            float duckG = 1.0f;
            const float duck = duckS.next();
            if (duck > 1.0e-4f)
            {
                const float env = gainToDb (duckF.process (std::max (std::abs (dL), std::abs (dR))));
                duckG = dbToGain (-duck * 24.0f * clampv ((env + 50.0f) / 40.0f, 0.0f, 1.0f));
            }
            float dry, wet;
            equalPowerMix (mixS.next(), dry, wet);
            L[i] = dL * dry + wl * wet * duckG;
            R[i] = dR * dry + wr * wet * duckG;
        }
    }

private:
    double sr = 48000;
    Params p;
    std::array<DelayLine, 2> line;
    std::array<Svf, 2> lc, hc;
    Smoothed timeS, mixS, widthS, fbS, wobS, duckS;
    Follower duckF;
    Lfo wob, drift;
};
} // namespace obs::dsp
