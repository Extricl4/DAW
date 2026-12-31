#pragma once
#include <cmath>
#include <random>
#include <vector>
#include <algorithm>

// Made-up recordings for the Hum to MIDI tests: a hummed melody (harmonics, vibrato, a scoop up into each note,
// noise and mains hum) and a plucked guitar (each note ringing until the next is picked); then the harder ones,
// with what makes real takes go wrong: picks that click, strings ringing over each other, low strings with a weak
// fundamental, a voice that glides, wobbles and is flat, consonants, breaths, thumps, hum.
namespace hum::test
{
    struct Want { double start, len, midi; };     // seconds, seconds, pitch

    inline std::vector<float> humming (const std::vector<Want>& w, double sr, double total, unsigned seed, float level = 0.25f)
    {
        constexpr double pi = 3.14159265358979;
        std::vector<float> x ((size_t) (total * sr), 0.0f);
        std::mt19937 rng (seed);
        std::normal_distribution<float> noise (0.0f, 1.0f);
        double ph = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double t = (double) i / sr;
            double f = 0, a = 0;
            for (auto& n : w)
            {
                if (t < n.start || t > n.start + n.len) continue;
                const double u = t - n.start;
                const double m = n.midi - 0.6 * std::exp (-u / 0.07) + 0.2 * std::sin (2 * pi * 5.5 * u) * std::min (1.0, u / 0.3);
                f = 440.0 * std::pow (2.0, (m - 69) / 12.0);
                a = std::min (1.0, u / 0.04) * std::min (1.0, (n.start + n.len - t) / 0.06);
            }
            if (f > 0) ph += f / sr;
            const double v = a * (std::sin (2 * pi * ph) + 0.5 * std::sin (4 * pi * ph) + 0.25 * std::sin (6 * pi * ph + 0.3));
            x[i] = (float) (level * v + 0.001 * noise (rng) + 0.0005 * std::sin (2 * pi * 50 * t));
        }
        return x;
    }

    inline std::vector<float> guitar (const std::vector<Want>& w, double sr, double total, unsigned seed)
    {
        std::vector<float> x ((size_t) (total * sr), 0.0f);
        std::mt19937 rng (seed);
        std::uniform_real_distribution<float> u (-1.0f, 1.0f);
        for (size_t k = 0; k < w.size(); ++k)
        {
            const double f = 440.0 * std::pow (2.0, (w[k].midi - 69) / 12.0);
            const int N = (int) std::lround (sr / f - 0.5);
            std::vector<float> line ((size_t) N);
            float sm = 0, mx = 1e-9f;
            for (auto& v : line) { sm += 0.35f * (u (rng) - sm); v = 0.7f * sm + 0.3f * u (rng); mx = std::max (mx, std::abs (v)); }
            for (auto& v : line) v /= mx;
            const size_t s0 = (size_t) (w[k].start * sr);
            const double stop = k + 1 < w.size() ? w[k + 1].start : w[k].start + w[k].len;
            const size_t s1 = std::min (x.size(), (size_t) (std::max (stop, w[k].start + w[k].len) * sr));
            float prev = 0;
            for (size_t i = s0, j = 0; i < s1; ++i, ++j)
            {
                const size_t p = j % (size_t) N;
                const float v = line[p];
                line[p] = 0.997f * (0.5f * v + 0.5f * prev);
                prev = v;
                const double fade = i + 200 > s1 ? (double) (s1 - i) / 200.0 : 1.0;
                x[i] += (float) (0.3 * v * fade);
            }
        }
        for (auto& v : x) v += 0.0007f * u (rng);
        return x;
    }

    // What every take has under it: hiss, and mains hum with what rides on it.
    inline void room (std::vector<float>& x, double sr, std::mt19937& rng, float hiss = 0.0007f, float mains = 0.0012f)
    {
        constexpr double pi = 3.14159265358979;
        std::uniform_real_distribution<float> u (-1.0f, 1.0f);
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double t = (double) i / sr;
            x[i] += hiss * u (rng) + mains * (float) (std::sin (2 * pi * 50 * t) + 0.5 * std::sin (2 * pi * 100 * t + 1.0) + 0.7 * std::sin (2 * pi * 150 * t + 2.0));
        }
    }

    // A guitar or bass the way it comes out of a pickup: every pick clicks (a burst of highs), a note rings on under
    // the next one for `ring` seconds, its level wobbles as it rings, its lowest overtone is weak (`thin`: a thick
    // low string through a small pickup), and the room is there all the way through.
    inline std::vector<float> plucked (const std::vector<Want>& w, double sr, double total, unsigned seed, double ring = 0.0, bool thin = false, float level = 0.3f)
    {
        constexpr double pi = 3.14159265358979;
        std::vector<float> x ((size_t) (total * sr), 0.0f);
        std::mt19937 rng (seed);
        std::uniform_real_distribution<float> u (-1.0f, 1.0f);
        for (size_t k = 0; k < w.size(); ++k)
        {
            const double f = 440.0 * std::pow (2.0, (w[k].midi - 69) / 12.0);
            const int N = std::max (2, (int) std::lround (sr / f - 0.5));
            // the string as the pick leaves it: pulled to a point a seventh of the way along (so every overtone is
            // there, as on a real string), never quite the same twice
            std::vector<float> line ((size_t) N);
            const float at = (float) N * (0.143f + 0.03f * u (rng));
            for (int p = 0; p < N; ++p)
                line[(size_t) p] = ((float) p < at ? (float) p / at : 1.0f - ((float) p - at) / ((float) N - at)) * 2.0f - 1.0f + 0.08f * u (rng);
            const size_t s0 = (size_t) (w[k].start * sr);
            const size_t s1 = std::min (x.size(), (size_t) ((w[k].start + w[k].len + ring) * sr));
            const size_t fade = (size_t) (0.02 * sr), click = (size_t) (0.004 * sr);
            const double keep = std::pow (0.997, 48000.0 / sr);          // (the same ring-out at every sample rate)
            float prev = 0, last = 0;
            for (size_t i = s0, j = 0; i < s1; ++i, ++j)
            {
                const size_t p = j % (size_t) N;
                const float v = line[p];
                line[p] = (float) keep * (0.5f * v + 0.5f * prev);
                prev = v;
                float out = thin ? v - 0.97f * last : v;
                last = v;
                const double sec = (double) j / sr;
                out *= (float) (1.0 + 0.2 * std::sin (2 * pi * 2.7 * sec));
                if (j < click) out += 0.8f * u (rng) * (1.0f - (float) j / (float) click);
                if (i + fade > s1) out *= (float) (s1 - i) / (float) fade;
                x[i] += level * (thin ? 2.5f : 1.0f) * out;
            }
        }
        room (x, sr, rng);
        for (auto& v : x) v = std::clamp (v, -1.0f, 1.0f);
        return x;
    }

    // A voice the way people really hum and sing: `off` semitones flat or sharp all the way through, easing up into
    // the first note of a phrase from more than a semitone below, gliding from one note into the next when they
    // touch, vibrato once a note is held, the level moving with it, a breath before each phrase; `syllables`: every
    // note begins with a consonant ("da da da": the sound all but stops for a moment).
    inline std::vector<float> sung (const std::vector<Want>& w, double sr, double total, unsigned seed, double off = 0.0, bool syllables = false, float level = 0.25f)
    {
        constexpr double pi = 3.14159265358979;
        std::vector<float> x ((size_t) (total * sr), 0.0f);
        std::mt19937 rng (seed);
        std::uniform_real_distribution<float> u (-1.0f, 1.0f);
        double ph = 0, lp = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double t = (double) i / sr;
            double m = -1, a = 0, breath = 0;
            for (size_t k = 0; k < w.size(); ++k)
            {
                const auto& n = w[k];
                const bool afterGap = k == 0 || n.start - (w[k - 1].start + w[k - 1].len) > 0.05;
                if (afterGap && t >= n.start - 0.30 && t < n.start - 0.06) breath = std::sin (pi * (t - (n.start - 0.30)) / 0.24);
                if (t < n.start || t >= n.start + n.len) continue;
                const double v = t - n.start, left = n.start + n.len - t;
                const bool beforeGap = k + 1 == w.size() || w[k + 1].start - (n.start + n.len) > 0.05;
                m = n.midi + off + 0.35 * std::sin (2 * pi * 5.6 * v) * std::clamp ((v - 0.25) / 0.2, 0.0, 1.0) + 0.08 * std::sin (2 * pi * 0.4 * t);
                if (afterGap) m -= 1.3 * std::exp (-v / 0.035);                                  // easing up into it
                else m += (w[k - 1].midi - n.midi) * std::exp (-v / 0.02);                     // gliding from the note before
                a = (afterGap ? std::min (1.0, v / 0.04) : 1.0) * (beforeGap ? std::min (1.0, left / 0.07) : 1.0);
                a *= 1.0 + 0.12 * std::sin (2 * pi * 5.6 * v + 1.0) * std::clamp ((v - 0.25) / 0.2, 0.0, 1.0);
                if (syllables && v < 0.06) a *= 0.04 + 0.96 * std::pow (std::abs (v - 0.025) / 0.035, 2.0) * (v > 0.025 ? 1.0 : 0.3);
            }
            float s = 0.0f;
            if (m > 0)
            {
                const double f = 440.0 * std::pow (2.0, (m - 69) / 12.0);
                ph += f / sr;
                if (ph > 1e6) ph -= 1e6;
                // the overtones as a throat shapes them: two broad peaks (near 550 and 1100 Hz) over a steady fall
                for (int h = 1; h <= 14 && f * h < 3500.0; ++h)
                {
                    const double hz = f * h;
                    const double shape = 1.0 / h * (0.35 + std::exp (-std::pow ((hz - 550.0) / 220.0, 2.0)) + 0.6 * std::exp (-std::pow ((hz - 1100.0) / 260.0, 2.0)));
                    s += (float) (shape * std::sin (2 * pi * ph * h + 0.7 * h));
                }
                s *= (float) a * 0.6f;
            }
            lp += 0.2 * ((double) u (rng) - lp);
            x[i] = level * (s + 0.05f * (float) (breath * lp));
        }
        room (x, sr, rng);
        return x;
    }

    // Nobody playing or singing: the room, a hand thumping the strings or the mic (low, dull, no pitch), and clicks.
    inline std::vector<float> nobody (double sr, double total, unsigned seed)
    {
        std::vector<float> x ((size_t) (total * sr), 0.0f);
        std::mt19937 rng (seed);
        std::uniform_real_distribution<float> u (-1.0f, 1.0f);
        for (double at = 0.4; at + 0.3 < total; at += 0.55)
        {
            const size_t s0 = (size_t) (at * sr);
            const bool thump = ((int) (at / 0.55)) % 2 == 0;
            double lp = 0;
            for (size_t j = 0; j < (size_t) ((thump ? 0.09 : 0.003) * sr) && s0 + j < x.size(); ++j)
            {
                const double sec = (double) j / sr;
                lp += (thump ? 0.02 : 1.0) * 48000.0 / sr * ((double) u (rng) - lp);
                x[s0 + j] += (float) ((thump ? 2.5 * std::exp (-sec / 0.02) : 0.5) * lp);
            }
        }
        room (x, sr, rng, 0.001f, 0.002f);
        for (auto& v : x) v = std::clamp (v, -1.0f, 1.0f);
        return x;
    }
}
