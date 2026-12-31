#pragma once
#include <cmath>
#include <random>
#include <vector>
#include <algorithm>

// Made-up recordings for the Hum to MIDI tests: a hummed melody (harmonics, vibrato, a scoop up into each note,
// noise and mains hum) and a plucked guitar (each note ringing until the next is picked).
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
}
