#pragma once
#include "Core.h"

namespace obs::dsp
{
// Delay with four characters and three stereo setups.
//   Digital: clean repeats.  Tape: warm saturation, wow and flutter, each repeat a little darker.
//   Analog: a bucket-brigade sound - dark, gritty, with a slow chorus-like sway.  Reverse: each repeat plays backwards.
//   Stereo: each side echoes itself.  Ping-pong: the echoes bounce left, right, left.  Dual: the right side has its
//   own time (Offset), so the two sides weave around each other.
// The repeats pass through a low cut and a tone (high cut); Drive saturates what is fed back (so long feedback
// grows crunchier, never louder), Diffusion smears the echoes into a wash, Mod adds pitch drift, Duck turns the
// echoes down while you play. Times glide like tape when changed, the character crossfades, and while the time is
// still the repeats are read at whole samples, so even the 20th repeat is as bright as the first.
class Delay
{
public:
    enum Mode { digital, tape, analog, reverse };
    enum Routing { stereo, pingPong, dual };
    struct Params
    {
        float timeMs = 375, feedback = 0.38f, toneHz = 6500, lowCutHz = 150, mix = 0.25f, width = 1.0f, wobble = 0, duck = 0;
        int mode = digital, routing = pingPong;
        float offset = 0.25f, drive = 0, diffuse = 0;
    };
    static constexpr double maxTimeSec = 2.0;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        // room for the longest time, Dual's longer right side and Reverse's double-length reading
        for (auto& l : line) l.prepare ((int) (maxTimeSec * 2.0 * 1.5 * sr) + 64);
        for (auto& c : diff) for (auto& d : c) d.prepare ((int) (0.012 * sr) + 8);
        timeL.prepare (sr, 90); timeR.prepare (sr, 90); mixS.prepare (sr, 20); widthS.prepare (sr, 20); fbS.prepare (sr, 20);
        wobS.prepare (sr, 60); duckS.prepare (sr, 40); driveS.prepare (sr, 40); diffS.prepare (sr, 40); fadeS.prepare (sr, 15);
        ducker.prepare (sr);
        wob.set (sr, 0.7); drift.set (sr, 0.13); wow.set (sr, 0.55); flutter.set (sr, 6.3); sway.set (sr, 0.9);
        for (int c = 0; c < 2; ++c)
        {
            diffTotal[c] = 0;
            for (int k = 0; k < 4; ++k)
            {
                diffLen[c][k] = (int) (sr * 0.001 * (c == 0 ? diffMsL[k] : diffMsR[k]));
                diffTotal[c] += diffLen[c][k];
            }
        }
        active = p.mode; switching = false;
        reset();
        set (p);
        for (auto* x : { &timeL, &timeR, &mixS, &widthS, &fbS, &wobS, &duckS, &driveS, &diffS }) x->reset (x->target);
        fadeS.reset (1.0f);
    }
    void reset()
    {
        for (auto& l : line) l.reset();
        for (auto& c : diff) for (auto& d : c) d.reset();
        for (auto* f : { &lc, &hc, &charLo, &charHi }) for (auto& x : *f) x.reset();
        ducker.reset();
        revPhase[0] = revPhase[1] = 0.0;
    }
    void set (const Params& np)
    {
        p = np;
        const double t = std::round (clampv (p.timeMs, 1.0f, (float) (maxTimeSec * 1000.0)) * 0.001 * sr);
        timeL.set ((float) t);
        timeR.set ((float) (p.routing == dual ? std::round (t * (1.0 + clampv (p.offset, -0.5f, 0.5f))) : t));
        mixS.set (p.mix); widthS.set (p.width); fbS.set (clampv (p.feedback, 0.0f, 0.95f));
        wobS.set (clampv (p.wobble, 0.0f, 1.0f)); duckS.set (clampv (p.duck, 0.0f, 1.0f));
        driveS.set (clampv (p.drive, 0.0f, 1.0f)); diffS.set (clampv (p.diffuse, 0.0f, 1.0f));
        if (p.mode != active && ! switching) { switching = true; fadeS.set (0.0f); }
        for (int c = 0; c < 2; ++c)
        {
            lc[(size_t) c].set (Svf::highPass, sr, std::max (20.0f, p.lowCutHz), 0.6);
            hc[(size_t) c].set (Svf::lowPass, sr, std::min (20000.0f, p.toneHz), 0.6);
        }
        setCharacter();
    }

    void process (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float dL = L[i], dR = R[i];
            // switching the character: once faded out, change it, then fade back in
            const float fade = fadeS.next();
            if (switching && fade < 1.0e-3f)
            {
                active = p.mode;
                setCharacter();
                for (auto* f : { &charLo, &charHi }) for (auto& x : *f) x.reset();
                switching = false;
                fadeS.set (1.0f);
            }
            const bool still = ! timeL.moving() && ! timeR.moving();
            timeL.next(); timeR.next();
            const double T[2] = { timeL.value(), timeR.value() };
            // pitch movement: Mod, plus what the character brings
            const float wobAmt = wobS.next();
            double mod = 0.0;
            if (wobAmt > 1.0e-4f) mod += wobAmt * 0.0035 * sr * (1.0 + 0.75 * wob.sine() + 0.25 * drift.sine());
            if (active == tape) mod += 0.0011 * sr * (1.0 + wow.sine()) + 0.00005 * sr * (1.0 + flutter.sine());
            if (active == analog)
            {
                mod += 0.0004 * sr * (1.0 + Lfo::shape (sway.phase, 1));
                sway.advance();
            }
            // the repeats (this sample isn't written yet, so the newest one in the line is already 1 sample old).
            // Diffusion's allpasses hold the sound back by `diffTotal` samples, so when they are in use the line is read
            // that much earlier and the echoes stay exactly on time; they always run, so turning Diffusion up never jumps.
            auto readAt = [&] (int c, double ago)
            {
                const auto& l = line[(size_t) c];
                if (active == reverse)
                {
                    // two readers, each running backwards through the last stretch, crossfaded so the seams never show
                    const double len = std::max (64.0, T[c]);
                    const double ph = revPhase[c], ph2 = ph + 0.5 * len >= len ? ph - 0.5 * len : ph + 0.5 * len;
                    const float w1 = (float) std::pow (std::sin (pi * ph / len), 2.0);
                    return w1 * l.read (std::max (1.0, 2.0 * ph + 1.0 - (T[c] - ago)))
                         + (1.0f - w1) * l.read (std::max (1.0, 2.0 * ph2 + 1.0 - (T[c] - ago)));
                }
                if (mod > 1.0e-6) return l.read (std::max (1.0, ago + mod - 1.0));
                if (still) return l.tap (std::max (0, (int) std::lround (ago) - 1));
                return l.read (std::max (1.0, ago - 1.0));
            };
            if (active == reverse)
                for (int c = 0; c < 2; ++c)
                {
                    const double len = std::max (64.0, T[c]);
                    revPhase[c] += 1.0;
                    if (revPhase[c] >= len) revPhase[c] -= len;
                }
            const float dfs = diffS.next();
            float f[2];
            for (int c = 0; c < 2; ++c)
            {
                const int D = diffTotal[c];
                const bool room = T[c] >= D + 2.0;           // (a very short time has no room for it)
                const float clean = room ? 0.0f : readAt (c, T[c]);
                float v = readAt (c, room ? T[c] - D : 1.0);
                const float g = room ? 0.62f * dfs * (float) clampv ((T[c] - D - 2.0) / (0.5 * D), 0.0, 1.0) : 0.0f;
                for (int k = 0; k < 4; ++k)
                {
                    auto& d = diff[(size_t) c][(size_t) k];
                    const float delayed = d.tap (diffLen[c][k] - 1);
                    const float u = v + g * delayed;
                    d.push (u);
                    v = delayed - g * u;
                }
                if (! room) v = clean;
                // the repeats' sound: low cut, tone, the character's own colour
                v = lc[(size_t) c].process (v);
                if (p.toneHz < 19900.0f) v = hc[(size_t) c].process (v);
                if (useChar) v = charHi[(size_t) c].process (charLo[(size_t) c].process (v));
                f[c] = v;
            }
            // what goes back in: saturated by Drive (and the character), so repeats grow crunchier, never louder
            const float fb = fbS.next();
            const float drv = driveS.next() * 0.75f + (active == tape ? 0.2f : active == analog ? 0.3f : 0.0f);
            auto write = [&] (float x)
            {
                if (drv < 0.01f) return safeLimit (x);
                // (quiet repeats pass at exactly their level; loud ones are rounded off)
                const float k = 0.6f + 3.4f * drv;
                return std::tanh (k * x) / k;
            };
            if (p.routing == pingPong)
            {
                line[0].push (write (0.5f * (dL + dR) + fb * f[1]));
                line[1].push (write (fb * f[0]));
            }
            else
            {
                line[0].push (write (dL + fb * f[0]));
                line[1].push (write (dR + fb * f[1]));
            }
            // what you hear of the echoes
            float wl = f[0], wr = f[1];
            const float w = widthS.next();
            const float mid = 0.5f * (wl + wr), side = 0.5f * (wl - wr) * w;
            wl = mid + side; wr = mid - side;
            float duckG = 1.0f;
            const float duck = duckS.next();
            if (duck > 1.0e-4f)
            {
                duckG = ducker.process (std::max (std::abs (dL), std::abs (dR)), duck, 24.0f);
            }
            float dry, wet;
            equalPowerMix (mixS.next(), dry, wet);
            L[i] = dL * dry + wl * wet * duckG * fade;
            R[i] = dR * dry + wr * wet * duckG * fade;
        }
    }

private:
    static constexpr float diffMsL[4] = { 4.73f, 3.61f, 2.57f, 1.87f }, diffMsR[4] = { 4.97f, 3.39f, 2.71f, 1.73f };
    double sr = 48000;
    Params p;
    int active = digital;
    bool switching = false, useChar = false;
    std::array<DelayLine, 2> line;
    std::array<std::array<DelayLine, 4>, 2> diff;
    int diffLen[2][4] {}, diffTotal[2] {};
    std::array<Svf, 2> lc, hc, charLo, charHi;
    Smoothed timeL, timeR, mixS, widthS, fbS, wobS, duckS, driveS, diffS, fadeS;
    Ducker ducker;
    Lfo wob, drift, wow, flutter, sway;
    double revPhase[2] = { 0, 0 };

    // each character's own colour on every repeat
    void setCharacter()
    {
        useChar = active == tape || active == analog;
        const float hi = active == tape ? 9000.0f : 4200.0f, lo = active == tape ? 35.0f : 70.0f;
        for (int c = 0; c < 2; ++c)
        {
            charLo[(size_t) c].set (Svf::lowPass, sr, std::min ((double) hi, sr * 0.45), active == tape ? 0.6 : 0.75);
            charHi[(size_t) c].set (Svf::highPass, sr, lo, 0.6);
        }
    }
};
} // namespace obs::dsp
