#pragma once
// Hum to MIDI: turns a voice humming or a guitar playing single notes into MIDI notes.
// Plain C++ (no JUCE, no engine), so the self-test can feed it made-up audio and check every note.
//
// How it hears: the input is low-passed and kept at about 12 kHz (plenty for any voice or guitar note), and
// every 8 ms the last 64 ms are measured: how loud, and what pitch (the same detector as the Tuner, accurate to
// a fraction of a cent). A note starts once the pitch has held steady for 40 ms; it ends when the sound stops,
// when the pitch moves to another note and stays there, or when the same note is played again (a new pick or a
// new "da" makes the level jump). Each note's pitch is the middle of what was heard after its first quarter, so
// a voice sliding up into a note, vibrato or a guitar's pick noise don't change which note it is.
// Then the notes are put in place: the first one on the bar you chose, the rest where they came after it, and
// every start and end on the nearest line of the grid you chose (at least one grid step long).
#include "../Stock/dsp/Tone.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace hum
{
struct Frame { double t; float midi; float db; };    // t: seconds since recording started; midi < 0: no clear pitch
struct Note  { double start, end; int midi; float pitch = 0; };   // seconds since recording started; pitch: exact (69 = A4)

// Someone who hums a little flat or sharp all the way through: how far off they are (in semitones, -0.5 to 0.5),
// the middle of how far each note was from the nearest semitone. Taken off before the notes are rounded.
inline float tuningOf (const std::vector<Note>& notes)
{
    if (notes.size() < 3) return 0.0f;
    std::vector<float> off;
    for (auto& n : notes) off.push_back (n.pitch - std::round (n.pitch));
    std::nth_element (off.begin(), off.begin() + (long) (off.size() / 2), off.end());
    return off[off.size() / 2];
}

class Analyzer
{
public:
    void prepare (double sampleRate)
    {
        inRate = sampleRate > 0 ? sampleRate : 48000.0;
        factor = std::max (1, (int) std::lround (inRate / 12000.0));
        rate = inRate / factor;
        win = (int) std::lround (0.064 * rate);
        hop = std::max (1, (int) std::lround (0.008 * rate));
        aa[0].set (obs::dsp::Svf::lowPass, inRate, std::min (2400.0, rate * 0.4), 0.5412);
        aa[1].set (obs::dsp::Svf::lowPass, inRate, std::min (2400.0, rate * 0.4), 1.3066);
        hp.set (obs::dsp::Svf::highPass, inRate, std::min (3000.0, inRate * 0.4), 0.707);
        reset();
    }
    void reset()
    {
        aa[0].reset(); aa[1].reset(); hp.reset(); hfAcc = 0; hfN = 0; recentHf.clear();
        ring.assign ((size_t) win, 0.0f);
        filled = 0; acc = 0; sinceHop = 0; count = 0;
        frames.clear(); notes.clear();
        inNote = false; byAttack = false; cand.clear(); noteFrames.clear(); recent.clear(); moved = 0;
        quiet = 0; voicedSince = -1; holdDb = -120.0f; holdFor = 0; peakDb = -120.0f; recentLow.clear();
        lastDb = -120.0f;
    }

    // Mono input at the sample rate given to prepare(). Analyses as it goes.
    void push (const float* x, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float in = std::isfinite (x[i]) ? x[i] : 0.0f;
            const float h = hp.process (in);                      // the click of a pick lives up here
            hfAcc += (double) h * h; ++hfN;
            const float v = aa[1].process (aa[0].process (in));
            if (++acc < factor) continue;
            acc = 0;
            ring[(size_t) (count % (long long) win)] = v;
            ++count;
            if (filled < win) ++filled;
            if (++sinceHop >= hop && filled == win) { sinceHop = 0; analyse(); }
        }
    }
    // The recording stopped: the note that was still sounding ends now.
    void finish()
    {
        if (inNote) closeNote (nowSec());
        inNote = false;
    }

    double nowSec() const                { return count / rate; }
    bool sounding() const                { return inNote; }
    Note current() const                 { const float p = exactOf (noteFrames); return { noteStart, nowSec(), p < 0 ? -1 : (int) std::lround (p - tuningOf (notes)), p }; }
    float levelDb() const                { return lastDb; }

    std::vector<Frame> frames;           // the pitch heard, every 8 ms (for drawing the line)
    std::vector<Note> notes;             // finished notes

private:
    double inRate = 48000, rate = 12000;
    int factor = 4, win = 768, hop = 96, filled = 0, acc = 0, sinceHop = 0;
    long long count = 0;
    obs::dsp::Svf aa[2], hp;
    double hfAcc = 0;
    int hfN = 0;
    std::vector<float> recentHf;
    std::vector<float> ring, buf;
    float lastDb = -120.0f, holdDb = -120.0f, peakDb = -120.0f;
    int holdFor = 0;
    std::vector<float> recentLow;        // the level over the last few frames (a jump means a new attack)

    bool inNote = false, byAttack = false;
    double noteStart = 0, voicedSince = -1, quietSince = 0;
    std::vector<float> cand, noteFrames, recent;
    int quiet = 0, moved = 0;

    // where the note settled: the middle of what was heard after its first quarter (the last 100 readings at most)
    float settled() const
    {
        const size_t n = noteFrames.size(), skip = n >= 8 ? std::max (n / 4, n > 100 ? n - 100 : 0) : 0;
        return median (std::vector<float> (noteFrames.begin() + (long) skip, noteFrames.end()));
    }

    static float median (std::vector<float> v)
    {
        if (v.empty()) return -1.0f;
        std::nth_element (v.begin(), v.begin() + (long) (v.size() / 2), v.end());
        return v[v.size() / 2];
    }
    // a note's exact pitch, leaving out its start (a voice sliding up into it, a pick's noise): its first quarter,
    // and at least its first 60 ms (up to half of a short note)
    static float exactOf (const std::vector<float>& fr)
    {
        if (fr.empty()) return -1.0f;
        const size_t n = fr.size(), skip = n >= 8 ? std::max (n / 4, std::min (n / 2, (size_t) 7)) : 0;
        return median (std::vector<float> (fr.begin() + (long) skip, fr.end()));
    }
    void closeNote (double end)
    {
        if (end - noteStart >= 0.06)
        {
            const float p = exactOf (noteFrames);
            if (p >= 0 && p < 127.5f) notes.push_back ({ noteStart, end, (int) std::lround (p), p });
        }
        inNote = false;
        noteFrames.clear(); recent.clear(); moved = 0; byAttack = false;
        peakDb = -120.0f;
    }

    void analyse()
    {
        // the window, oldest first
        buf.resize ((size_t) win);
        const long long first = count - win;
        for (int i = 0; i < win; ++i) buf[(size_t) i] = ring[(size_t) ((first + i) % win)];
        double e = 0;
        for (float v : buf) e += (double) v * v;
        const float db = 10.0f * (float) std::log10 (e / win + 1e-20);
        lastDb = db;
        // loud enough to count: within 30 dB of the loudest of the last couple of seconds, and above -50 dBFS
        // (so the room, a fan or mains hum never become notes)
        holdDb = db >= holdDb ? db : (holdFor > 0 ? holdDb : holdDb - 0.05f);
        holdFor = db >= holdDb ? 250 : std::max (0, holdFor - 1);
        const float gate = std::max (-50.0f, holdDb - 30.0f);
        float hz = 0;
        if (db > gate) hz = obs::dsp::detectPitch (buf.data(), win, rate, 45.0f, 1500.0f);
        const float m = hz > 0 ? 69.0f + 12.0f * std::log2 (hz / 440.0f) : -1.0f;
        const double t = nowSec() - 0.5 * win / rate;           // the middle of the window
        frames.push_back ({ t, m, db });

        // the level of just the newest 8 ms: a pick or a new syllable makes it jump
        double eh = 0;
        for (int i = win - hop; i < win; ++i) eh += (double) buf[(size_t) i] * buf[(size_t) i];
        const float hopDb = 10.0f * (float) std::log10 (eh / hop + 1e-20);
        recentLow.push_back (hopDb);
        if (recentLow.size() > 5) recentLow.erase (recentLow.begin());
        const auto dip = std::min_element (recentLow.begin(), recentLow.end() - 1);
        const float before = *dip;
        // the quietest moment just before (where one note let go and the next began)
        const double dipAt = nowSec() - ((double) (recentLow.end() - 1 - dip) + 0.5) * hop / rate;
        // and the highs since the last reading: a pick's click, or a consonant, is a burst of them
        const float hfDb = 10.0f * (float) std::log10 (hfAcc / std::max (1, hfN) + 1e-20);
        hfAcc = 0; hfN = 0;
        recentHf.push_back (hfDb);
        if (recentHf.size() > 5) recentHf.erase (recentHf.begin());
        const float hfBefore = *std::min_element (recentHf.begin(), recentHf.end() - 1);
        const bool attack = recentLow.size() == 5 && hopDb > gate + 6.0f
                            && (hopDb > before + 6.0f || (recentHf.size() == 5 && hfDb > hfBefore + 10.0f && hfDb > hopDb - 40.0f));
        const double attackAt = nowSec() - 0.5 * hop / rate;

        const bool voiced = m >= 0;
        if (! voiced) { voicedSince = -1; cand.clear(); }
        else if (voicedSince < 0) voicedSince = t;

        if (inNote)
        {
            if (attack && nowSec() - noteStart > 0.08)
            {
                // the same note (or the next) played again: a new note from the attack on; the old one ended where
                // it went quiet (or at the quietest moment just before the attack)
                closeNote (quiet > 0 ? std::min (quietSince, dipAt) : dipAt);
                inNote = true; noteStart = attackAt; byAttack = true; noteFrames.clear(); recent.clear(); quiet = 0; peakDb = db;
                if (voiced) { noteFrames.push_back (m); recent.push_back (m); }
                return;
            }
            if (! voiced)
            {
                if (quiet++ == 0) quietSince = t;
                if (quiet >= 4) closeNote (quietSince);                 // the sound stopped (a short drop-out is ignored)
                return;
            }
            quiet = 0;
            peakDb = std::max (peakDb, db);
            noteFrames.push_back (m);
            recent.push_back (m);
            if (recent.size() > 10) recent.erase (recent.begin());
            if (noteFrames.size() < 6) return;
            // the note's own pitch (where it settled), against what's being sung right now (the last 80 ms: vibrato
            // and an odd octave slip are smoothed out)
            const float centre = settled();
            const float now = median (recent);
            if (std::abs (now - centre) <= 0.6f || recent.size() < 5) { moved = 0; return; }
            if (++moved < 4) return;
            // it moved to another note and stayed: the new note begins where the pitch got nearer to it than to the old one
            size_t k = noteFrames.size();
            while (k > 0 && std::abs (noteFrames[k - 1] - now) < std::abs (noteFrames[k - 1] - centre)) --k;
            const size_t back = noteFrames.size() - k;
            const double at = t - (double) (back > 0 ? back - 1 : 0) * hop / rate;
            std::vector<float> carry (noteFrames.begin() + (long) k, noteFrames.end());
            if (byAttack && at - noteStart < 0.12)
            {
                // just after a pick the window still heard the old note: this note is the new pitch from its attack
                noteFrames = carry; moved = 0; byAttack = false;
                return;
            }
            noteFrames.resize (k);
            closeNote (at);
            inNote = true; noteStart = at; byAttack = false; noteFrames = carry; recent = carry; moved = 0; peakDb = db;
            return;
        }

        if (! voiced) return;
        // waiting for a note: the pitch has to hold for 40 ms (or a clear attack, for a picked string)
        cand.push_back (m);
        const float cm = median (cand);
        while (! cand.empty() && std::abs (cand.front() - cm) > 0.6f) cand.erase (cand.begin());
        if (cand.size() >= 5)
        {
            inNote = true;
            // it began where the sound began (a voice sliding into the note counts), never before the last note ended
            const double lastEnd = notes.empty() ? 0.0 : notes.back().end;
            noteStart = std::max ({ lastEnd, voicedSince, 0.0 });
            noteFrames = cand; recent = cand; moved = 0; byAttack = false;
            cand.clear(); quiet = 0; peakDb = db;
        }
    }
};

// Where the notes go: in beats (of the part), the first note on `firstBeat`, the rest after it at `bpm`, every
// start and end on the nearest line of `grid` (beats), each at least one grid step long and none overlapping.
struct Placed { double beat, length; int midi; };
inline int clampNote (int m) { return m < 0 ? 0 : m > 127 ? 127 : m; }
inline std::vector<Placed> place (const std::vector<Note>& notes, double firstBeat, double bpm, double grid)
{
    std::vector<Placed> out;
    if (notes.empty() || bpm <= 0 || grid <= 0) return out;
    const double t0 = notes.front().start, perSec = bpm / 60.0;
    const float tune = tuningOf (notes);
    auto snapB = [grid] (double b) { return std::round (b / grid) * grid; };
    for (auto& n0 : notes)
    {
        auto n = n0;
        n.midi = clampNote ((int) std::lround (n.pitch - tune));
        const double s = snapB ((n.start - t0) * perSec);
        double e = snapB ((n.end - t0) * perSec);
        if (e < s + grid) e = s + grid;
        if (! out.empty())
        {
            auto& prev = out.back();
            if (s <= prev.beat - firstBeat + 1e-9)
            {
                // two notes landed on the same grid line: keep the longer one
                if (e - s > prev.length) { prev.midi = n.midi; prev.length = e - s; }
                continue;
            }
            const double prevEnd = prev.beat + prev.length - firstBeat;
            if (prevEnd > s + 1e-9) prev.length = s - (prev.beat - firstBeat);    // one note at a time
        }
        out.push_back ({ firstBeat + s, e - s, n.midi });
    }
    return out;
}
} // namespace hum
