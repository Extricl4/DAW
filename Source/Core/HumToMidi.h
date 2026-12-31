#pragma once
// Hum to MIDI: turns a voice humming or singing, or a guitar or bass playing single notes, into MIDI notes.
// Plain C++ (no JUCE, no engine), so the self-test can feed it made-up audio and check every note.
//
// How it hears. The sound is kept at about 12 kHz, and a hundred times a second three things are written down:
//  - how loud it is (and how loud its highs are: a pick's click, a consonant),
//  - every pitch it could be right now, each with how sure it is (not one answer: an octave above or below often
//    looks just as likely for a moment, and a string still ringing has a say too), and whether its overtones say it
//    is only the echo of a higher note.
// Nothing is decided on the spot. The notes are worked out from everything heard so far, as one whole: the line of
// notes that explains all those readings best, where starting a note, ending one and changing to another each
// cost something. So a pitch only becomes a new note if it stays long enough to be worth it - a slide into a
// note, vibrato, an octave slip or a wobble as a string fades are not - unless there's a new attack right there,
// which makes a change cheap. Then the list is tidied the way a player would: a note starts at its attack, the same
// note picked or sung again is a new note, a blip too short to be played is part of its neighbour or nothing, and
// what is much quieter than the rest of the take (a string buzzing along, a finger lifting) is left out.
// It is done again every time it is asked for, so what you see while recording is the same thing you get at Stop.
//
// A voice and a guitar are not alike, so there are two ways of listening (Mode):
//  - voice: a voice slides, wobbles and is rarely in tune with a piano. A new pitch has to last longer, runs of
//    short in-between notes are slides, how flat or sharp the singer is all the way through is taken off first, and
//    the same note sung again is told by the dip between the syllables.
//  - guitar: frets give exact pitches and a pick gives exact starts. Notes may be short and low (down to a low D
//    on an eight-string or a bass), a new pick on the same note counts, and a hammer-on changes note with no pick.
//
// Then the notes are put in place (place()): the first one on the bar you chose, the rest where they came after
// it, every start and end on the nearest line of the grid you chose (at least one grid step long).
#include "../Stock/dsp/Core.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace hum
{
enum class Mode { voice, guitar };
struct Frame { double t; float midi; float db; float tune = 0; };   // t: seconds since recording started; midi: the pitch heard (< 0: no note
                                                                    // there); tune: how sharp (+) the take is at that moment, in semitones
struct Note  { double start, end; int midi; float pitch = 0; };   // seconds; midi: the note; pitch: exactly what was heard (69 = A4)

class Analyzer
{
public:
    void setMode (Mode m)                { mode = m; }       // (may change at any time, also after the take: decode() again)
    Mode getMode() const                 { return mode; }

    void prepare (double sampleRate)
    {
        inRate = sampleRate > 0 ? sampleRate : 48000.0;
        factor = std::max (1, (int) std::lround (inRate / 12000.0));
        rate = inRate / factor;
        hop = std::max (1, (int) std::lround (0.010 * rate));
        win = (int) std::lround (0.064 * rate);
        lagMin = std::max (2, (int) std::floor (rate / 1600.0));
        lagMax = std::min (win / 2, (int) std::ceil (rate / 36.0));
        sumLen = win - lagMax;
        half = (win / 2 + hop - 1) / hop;
        int size = 1;
        while (size < win + (half + 3) * hop) size <<= 1;
        hist.assign ((size_t) size, 0.0f);
        mask = size - 1;
        aa[0].set (obs::dsp::Svf::lowPass, inRate, std::min (2400.0, rate * 0.4), 0.5412);
        aa[1].set (obs::dsp::Svf::lowPass, inRate, std::min (2400.0, rate * 0.4), 1.3066);
        hf.set (obs::dsp::Svf::highPass, inRate, std::min (3000.0, inRate * 0.4), 0.707);
        rumble.set (obs::dsp::Svf::highPass, rate, 28.0, 0.707);
        dark[0].set (obs::dsp::Svf::lowPass, rate, 500.0, 0.5412);
        dark[1].set (obs::dsp::Svf::lowPass, rate, 500.0, 1.3066);
        lowLagMin = std::max (lagMin, (int) std::floor (rate / 262.0));          // the dark copy: notes up to middle C
        histLow.assign ((size_t) size, 0.0f);
        reset();
    }
    void reset()
    {
        aa[0].reset(); aa[1].reset(); hf.reset(); rumble.reset(); dark[0].reset(); dark[1].reset();
        std::fill (hist.begin(), hist.end(), 0.0f);
        std::fill (histLow.begin(), histLow.end(), 0.0f);
        count = 0; acc = 0; inSlice = 0; sliceE = 0; slicePk = 0; hfAcc = 0; hfN = 0;
        feat.clear(); pitched = 0; lastDb = -120.0f; lastTuning = 0; stillSounding = false;
        frames.clear(); notes.clear();
    }

    // Mono input at the sample rate given to prepare(). Only writes down what it hears (see decode()).
    void push (const float* x, int n)
    {
        if (hist.empty()) return;                                 // (prepare() first)
        for (int i = 0; i < n; ++i)
        {
            const float in = std::isfinite (x[i]) ? x[i] : 0.0f;
            const float h = hf.process (in);                      // the click of a pick lives up here
            hfAcc += (double) h * h; ++hfN;
            const float v = aa[1].process (aa[0].process (in));
            if (++acc < factor) continue;
            acc = 0;
            const float y = rumble.process (v);
            hist[(size_t) (count & mask)] = y;
            histLow[(size_t) (count & mask)] = dark[1].process (dark[0].process (y));
            ++count;
            sliceE += (double) y * y;
            slicePk = std::max (slicePk, std::abs (y));
            if (++inSlice < hop) continue;
            Feat f;
            f.rms = 10.0f * (float) std::log10 (sliceE / hop + 1e-12);
            f.peak = 20.0f * std::log10 (slicePk + 1e-6f);
            f.hf = 10.0f * (float) std::log10 (hfAcc / std::max (1, hfN) + 1e-12);
            feat.push_back (f);
            lastDb = f.rms;
            inSlice = 0; sliceE = 0; slicePk = 0; hfAcc = 0; hfN = 0;
            while (pitched + half < (long long) feat.size()) listen (pitched++);
        }
    }
    // The recording stopped: the last moments are listened to as well, and the notes are final.
    void finish()
    {
        while (pitched < (long long) feat.size()) listen (pitched++);
        decode();
        stillSounding = false;
    }

    double nowSec() const                { return (double) count / rate; }
    bool sounding() const                { return stillSounding; }                  // the last note is still going
    Note current() const                 { return notes.empty() ? Note { 0, 0, -1, -1.0f } : notes.back(); }
    float levelDb() const                { return lastDb; }
    float tuning() const                 { return lastTuning; }                     // how sharp (+) or flat the take is (now), in semitones

    std::vector<Frame> frames;           // the pitch that was followed, a hundred times a second (for drawing the line)
    std::vector<Note> notes;             // the notes, the one still sounding included (after decode() or finish())

    //==============================================================================
    // The notes, from everything heard so far.
    void decode()
    {
        notes.clear(); frames.clear(); stillSounding = false;
        const int F = (int) pitched;
        if (F < 4) return;
        const Tune T = tuneFor (mode);
        const double hopSec = hop / rate;
        const auto N = feat.size();
        auto pk = [&] (int i) { return feat[(size_t) std::clamp (i, 0, (int) N - 1)].peak; };

        // ---- how loud: the highest peak of the last 30 ms (a low note's own wave makes no ripple in that)
        env.resize ((size_t) F);
        for (int i = 0; i < F; ++i) env[(size_t) i] = std::max ({ pk (i), pk (i - 1), pk (i - 2) });
        // the room: the quietest 150 ms of the take. The loud parts: what only a twentieth of it is louder than.
        float floorDb = 0.0f;
        for (int i = 0; i + 15 <= F; i += 3)
            floorDb = std::min (floorDb, *std::max_element (env.begin() + i, env.begin() + i + 15));
        scratch.assign (env.begin(), env.end());
        std::nth_element (scratch.begin(), scratch.begin() + (long) (scratch.size() * 95 / 100), scratch.end());
        const float loudDb = scratch[scratch.size() * 95 / 100];
        // nothing stands out from the room (nobody played: hum, hiss, a fan), or it's all but silent: no notes
        if (loudDb - floorDb < 9.0f || loudDb < -70.0f) return;
        const float gateOn = std::max (floorDb + T.aboveFloor, loudDb - T.range), gateOff = gateOn - 4.0f;

        // ---- attacks. A pick: the level jumps above what it was in the 40 ms before (helped by a click in the
        // highs). A new syllable: the level dips and comes back. Each from 0 (none) to 1 (clear).
        on.assign ((size_t) F, 0.0f);
        for (int i = 2; i < F; ++i)
        {
            const float now = std::max (pk (i), pk (i + 1));
            if (now < gateOn) continue;
            const float before = std::max ({ pk (i - 1), pk (i - 2), pk (i - 3), pk (i - 4) });
            // A note that starts is still there a moment later, louder and brighter than before it. A key on the
            // desk, a knock on the mic or the guitar's body is one reading long: over before it began.
            const float lasts = std::max ({ pk (i + 2), pk (i + 3), pk (i + 4) }) - before + 3.0f;
            const float jump = std::min (now - before, lasts);
            auto highs = [&] (int k) { return feat[(size_t) std::clamp (k, 0, (int) N - 1)].hf; };
            float h[6];
            for (int k = 0; k < 6; ++k) h[k] = highs (i - 1 - k);
            std::nth_element (h, h + 3, h + 6);
            float click = std::max (highs (i), highs (i + 1)) - h[3];
            if (std::max (highs (i + 3), highs (i + 4)) - h[3] < 2.0f) click = std::min (click, 0.0f);
            float s = (jump - T.attackDb * 0.5f) / (T.attackDb * 0.5f);                       // half way there: 0; all the way: 1
            // Two strings ringing together swell and fade many times a second. A swell is no pick: the level was this
            // high a moment ago, and nothing new shows in the highs (the faintest pick or pluck does).
            if (T.swellSec > 0 && click < 4.0f)
            {
                float lately = -200.0f;
                for (int k = 5, n = (int) (T.swellSec / hopSec); k <= n; ++k) lately = std::max (lately, pk (i - k));
                s = std::min (s, (now - lately - T.attackDb * 0.25f) / (T.attackDb * 0.25f));
            }
            if (click >= T.clickDb) s = std::max (s, (jump - T.attackWithClickDb * 0.5f) / (T.attackWithClickDb * 0.5f));
            // (a pick under a string that still rings as loud adds next to nothing to the level: a strong click with
            // the level not falling is enough)
            if (click >= T.clickDb + 3.0f && jump >= 0.0f) s = std::max (s, 0.6f + 0.4f * std::clamp ((click - T.clickDb - 3.0f) / 6.0f, 0.0f, 1.0f));
            on[(size_t) i] = std::clamp (s, 0.0f, 1.0f);
        }
        if (T.dipDb > 0)
            for (int i = 3; i + 3 < F; ++i)
            {
                // the bottom of a dip: quieter than everything 120 ms before and 80 ms after it by dipDb
                const float here = feat[(size_t) i].rms;
                if (here > feat[(size_t) i - 1].rms || here > feat[(size_t) i + 1].rms) continue;
                float before = -200.0f, after = -200.0f;
                for (int k = 1; k <= 12 && i - k >= 0; ++k) before = std::max (before, feat[(size_t) (i - k)].rms);
                int rise = -1;
                for (int k = 1; k <= 8 && i + k < F; ++k)
                {
                    after = std::max (after, feat[(size_t) (i + k)].rms);
                    if (rise < 0 && feat[(size_t) (i + k)].rms >= here + T.dipDb * 0.6f) rise = i + k;
                }
                const float depth = std::min (before, after) - here;
                if (rise >= 0 && depth >= T.dipDb * 0.6f && env[(size_t) rise] >= gateOn)
                    on[(size_t) rise] = std::max (on[(size_t) rise], std::clamp ((depth - T.dipDb * 0.6f) / (T.dipDb * 0.4f), 0.0f, 1.0f));
            }
        if (T.blipAt > 0)
        {
            // A string picked again while it rings need not get louder, but its wave starts over: for the 20 to 70 ms
            // the pick takes to pass through what a reading looks at, the wave matches itself less (and then as
            // well as before), with a little more level or a few more highs at that moment.
            nearOn = on;                                                                         // (the picks seen by their level, so far)
            clear.assign ((size_t) F, 1.0f);
            for (int i = 0; i < F; ++i)
                if (env[(size_t) i] >= gateOff)
                    for (int j = 0; j < feat[(size_t) i].nc; ++j)                                 // (any pitch: the wave itself; but not two notes as one)
                        if (feat[(size_t) i].echo[j] <= 1.5f) clear[(size_t) i] = std::min (clear[(size_t) i], feat[(size_t) i].d[j]);
            for (int i = 8; i + 4 < F; ++i)
            {
                if (env[(size_t) i] < gateOn) continue;
                float b6[6];
                for (int k = 0; k < 6; ++k) b6[k] = clear[(size_t) (i - 3 - k)];
                std::nth_element (b6, b6 + 3, b6 + 6);
                const float base = b6[3];
                if (base > 0.06f || clear[(size_t) i] < base + T.blipAt || clear[(size_t) i - 1] >= base + T.blipAt) continue;
                int e = i;
                float top = clear[(size_t) i];
                while (e + 1 < F && e - i < 8 && clear[(size_t) e + 1] >= base + 0.03f) top = std::max (top, clear[(size_t) ++e]);
                if (e - i + 1 < 2 || e - i + 1 > 7 || e + 3 >= F) continue;
                if (std::min ({ clear[(size_t) e + 1], clear[(size_t) e + 2], clear[(size_t) e + 3] }) > base + 0.03f) continue;
                float more = 0.0f, highs = 0.0f;
                for (int k = std::max (2, i - 1); k <= std::min (F - 1, e + 1); ++k)
                {
                    more = std::max (more, feat[(size_t) k].rms - std::min (feat[(size_t) k - 1].rms, feat[(size_t) k - 2].rms));
                    highs = std::max (highs, feat[(size_t) k].hf - std::min (feat[(size_t) k - 1].hf, feat[(size_t) k - 2].hf));
                }
                if (more < 3.0f && highs < 2.5f) continue;
                // (a pick that did jump in level is already an attack: this is the same one, the string before it
                // still ringing under it)
                if (*std::max_element (nearOn.begin() + (i - 4), nearOn.begin() + (e + 2)) >= T.splitAt) continue;
                const int mid = (i + e + 1) / 2;
                on[(size_t) mid] = std::max (on[(size_t) mid], 0.6f + 0.4f * std::clamp ((top - base - T.blipAt) / 0.1f, 0.0f, 1.0f));
            }
        }
        // only the top of each attack counts (the highest within 30 ms either side)
        peakOn.assign ((size_t) F, 0.0f);
        for (int i = 0; i < F; ++i)
        {
            if (on[(size_t) i] <= 0) continue;
            bool top = true;
            for (int k = std::max (0, i - 3); k <= std::min (F - 1, i + 3) && top; ++k)
                top = on[(size_t) k] < on[(size_t) i] || (on[(size_t) k] == on[(size_t) i] && k >= i);
            if (top) peakOn[(size_t) i] = on[(size_t) i];
        }
        // (the pitch readings look at 64 ms at once, so around an attack they change a few readings early or late)
        nearOn.assign ((size_t) F, 0.0f);
        for (int i = 0; i < F; ++i)
            if (peakOn[(size_t) i] > 0)
                for (int k = std::max (0, i - 3); k <= std::min (F - 1, i + 3); ++k)
                    nearOn[(size_t) k] = std::max (nearOn[(size_t) k], peakOn[(size_t) i]);

        // ---- the room's own pitch: mains hum (50 or 60 Hz and what rides on it) is a steady low note that is always
        // there. What the quietest readings agree on is that; it only counts as a pitch when the sound is well above
        // the room (a real low string is; a note fading into the hum isn't).
        float roomPitch = -100.0f;
        {
            scratch.clear();
            for (int i = 0; i < F; ++i)
                if (env[(size_t) i] <= floorDb + 3.0f)
                    for (int j = 0; j < feat[(size_t) i].nc; ++j)
                        if (feat[(size_t) i].d[j] < 0.35f && feat[(size_t) i].p[j] < 50.0f) { scratch.push_back (feat[(size_t) i].p[j]); break; }
            if (scratch.size() >= 15)
            {
                std::nth_element (scratch.begin(), scratch.begin() + (long) (scratch.size() / 2), scratch.end());
                const float mid = scratch[scratch.size() / 2];
                size_t agree = 0;
                for (float v : scratch) if (std::abs (v - mid) < 0.2f) ++agree;
                if (agree * 2 >= scratch.size()) roomPitch = mid;
            }
        }
        // ---- which pitches are possible in each reading (within this mode's range), the clearest one first
        auto usableAt = [&] (const Feat& f, int j, bool wellAbove)
        {
            if (f.p[j] < T.low - 0.5f || f.p[j] > T.high + 0.5f || f.d[j] >= 0.55f || f.echo[j] > 1.5f) return false;
            // (not only the hum's own pitch: hum and a quiet note together repeat best at some pitch near the hum)
            return wellAbove || std::abs (f.p[j] - roomPitch) >= 2.5f;
        };
        above.assign ((size_t) F, 0);
        for (int i = 0; i < F; ++i) above[(size_t) i] = env[(size_t) i] >= floorDb + 18.0f ? 1 : 0;
        const Feat* first = feat.data();
        auto usable = [&] (const Feat& f, int j) { return usableAt (f, j, above[(size_t) (&f - first)] != 0); };
        best.assign ((size_t) F, -1);
        for (int i = 0; i < F; ++i)
        {
            const auto& f = feat[(size_t) i];
            if (env[(size_t) i] < gateOff) continue;
            for (int j = 0; j < f.nc; ++j)
                if (usable (f, j) && (best[(size_t) i] < 0 || f.d[j] < f.d[best[(size_t) i]])) best[(size_t) i] = (int8_t) j;
        }

        // ---- the take's own tuning: how far its steady, clear pitches sit from the piano's (a singer a little
        // flat, a guitar tuned a little low). Around a circle, so "nearly a semitone sharp" is "a little flat".
        tune.assign ((size_t) F, 0.0f);
        {
            cs.assign ((size_t) F + 1, 0.0); sn.assign ((size_t) F + 1, 0.0); wt.assign ((size_t) F + 1, 0.0);
            auto pitchAt = [&] (int i) { return best[(size_t) i] >= 0 ? feat[(size_t) i].p[best[(size_t) i]] : -1.0f; };
            for (int i = 0; i < F; ++i)
            {
                double c = 0, s = 0, w = 0;
                if (i > 0 && i + 1 < F && env[(size_t) i] >= gateOn && best[(size_t) i] >= 0 && feat[(size_t) i].d[best[(size_t) i]] < 0.2f)
                {
                    const float p = pitchAt (i), a = pitchAt (i - 1), b = pitchAt (i + 1);
                    if (a >= 0 && b >= 0 && std::abs (p - a) < 0.12f && std::abs (b - p) < 0.12f)
                    {
                        const double ang = 6.283185307179586 * (p - std::floor (p));
                        c = std::cos (ang); s = std::sin (ang); w = 1;
                    }
                }
                cs[(size_t) i + 1] = cs[(size_t) i] + c; sn[(size_t) i + 1] = sn[(size_t) i] + s; wt[(size_t) i + 1] = wt[(size_t) i] + w;
            }
            auto offsetOver = [&] (int a, int b, float& out)
            {
                const double c = cs[(size_t) b] - cs[(size_t) a], s = sn[(size_t) b] - sn[(size_t) a], w = wt[(size_t) b] - wt[(size_t) a];
                if (w < 25 || std::hypot (c, s) < 0.3 * w) return false;          // too little to go on, or all over the place
                out = (float) (std::atan2 (s, c) / 6.283185307179586);
                return true;
            };
            float whole = 0.0f;
            const bool any = offsetOver (0, F, whole);
            float prev = any ? whole : 0.0f;
            for (int i = 0; i < F; ++i)
            {
                float v = prev;
                if (any && T.driftSec > 0)
                {
                    const int span = (int) (T.driftSec / hopSec);
                    if (! offsetOver (std::max (0, i - span), std::min (F, i + span), v)) v = prev;
                    while (v - prev > 0.5f) v -= 1.0f;
                    while (v - prev < -0.5f) v += 1.0f;
                }
                tune[(size_t) i] = prev = v;
            }
            lastTuning = tune[(size_t) F - 1];
        }

        // ---- the line of notes that explains the readings best. In each reading: silence, or one of the notes.
        const int lo = (int) T.low, K = (int) T.high - lo + 1, S = K + 1;                     // state 0: silence; 1..K: notes
        const float inf = 1.0e30f;
        cost.assign ((size_t) S, inf); next.assign ((size_t) S, inf);
        cost[0] = 0.0f;
        from.resize ((size_t) F * (size_t) S);
        bestFrom.resize ((size_t) F);
        emit.resize ((size_t) S);
        for (int i = 0; i < F; ++i)
        {
            const auto& f = feat[(size_t) i];
            const bool alive = env[(size_t) i] >= gateOff, loud = env[(size_t) i] >= gateOn;
            const int b = best[(size_t) i];
            // what each note would cost here: no sound at all, sound with no clear pitch, a pitch that isn't this note
            std::fill (emit.begin() + 1, emit.end(), ! alive ? T.quietCost : b < 0 ? T.noPitchCost : T.wrongCost);
            emit[0] = loud && b >= 0 ? T.missCost * std::clamp ((0.5f - f.d[b]) / 0.35f, 0.0f, 1.0f) : 0.0f;
            if (alive && b >= 0)
            {
                for (int j = 0; j < f.nc; ++j)
                {
                    if (! usable (f, j)) continue;
                    // a wave that repeats every so often also repeats every two, three, four times that: a pitch an
                    // octave, a twelfth, two octaves... below another that is just as clear is that one's echo. (Not
                    // when the higher one is less clear: that is the note's own second overtone showing through.)
                    // an echo: its overtones say so (see echoOf), or a pitch an octave, a twelfth... above is just as
                    // clear. But a wave that repeats exactly at this pitch and clearly less well an octave up is the note
                    // itself with a weak first overtone, whatever its overtones look like.
                    float echo = f.echo[j], gap = 1.0f;
                    for (int k = 0; k < f.nc; ++k)
                    {
                        if (k == j || ! usable (f, k) || f.p[k] < f.p[j] + 11.0f) continue;
                        const float up = f.p[k] - f.p[j];
                        bool related = false;
                        for (float steps : { 12.0f, 19.02f, 24.0f, 27.86f, 31.02f, 33.69f, 36.0f }) related = related || std::abs (up - steps) < 0.8f;
                        if (! related) continue;
                        gap = std::min (gap, f.d[k] - f.d[j]);
                        if (f.d[k] <= 1.1f * f.d[j] + 0.04f) echo = 1.0f;
                    }
                    if (f.d[j] <= 0.03f && gap < 1.0f) echo *= std::clamp (1.0f - (gap - 0.02f) / 0.04f, 0.0f, 1.0f);
                    const float own = 1.5f * f.d[j] + T.echoCost * echo;
                    const float p = f.p[j] - tune[(size_t) i];
                    const int c = (int) std::lround (p);
                    for (int n = c - 1; n <= c + 1; ++n)
                    {
                        if (n < lo || n >= lo + K) continue;
                        const float x = p - (float) n;
                        emit[(size_t) (n - lo + 1)] = std::min (emit[(size_t) (n - lo + 1)], T.wrongCost * std::min (x * x, 1.0f) + own);
                    }
                }
            }
            int arg = 1;
            for (int s = 2; s < S; ++s) if (cost[(size_t) s] < cost[(size_t) arg]) arg = s;
            const float bestNote = cost[(size_t) arg];
            const float ease = 1.0f - 0.85f * nearOn[(size_t) i];
            const float startCost = T.onCost * ease, changeCost = T.changeCost * ease;
            auto* bp = &from[(size_t) i * (size_t) S];
            bestFrom[(size_t) i] = (uint8_t) arg;
            // silence: stays, or the note ends
            if (cost[0] <= bestNote + T.offCost) { next[0] = cost[0] + emit[0]; bp[0] = 0; }
            else                                 { next[0] = bestNote + T.offCost + emit[0]; bp[0] = 2; }
            for (int s = 1; s < S; ++s)
            {
                float c = cost[(size_t) s]; uint8_t w = 0;                                    // the note goes on
                if (cost[0] + startCost < c) { c = cost[0] + startCost; w = 1; }              // it starts
                if (bestNote + changeCost < c) { c = bestNote + changeCost; w = 2; }          // another note becomes this one
                next[(size_t) s] = c + emit[(size_t) s];
                bp[s] = w;
            }
            cost.swap (next);
        }
        // back through it: which note each reading belongs to (-1: silence)
        state.assign ((size_t) F, -1);
        {
            int s = 0;
            for (int k = 1; k < S; ++k) if (cost[(size_t) k] < cost[(size_t) s]) s = k;
            for (int i = F - 1; i >= 0; --i)
            {
                state[(size_t) i] = s == 0 ? -1 : lo + s - 1;
                const uint8_t w = from[(size_t) i * (size_t) S + (size_t) s];
                if (w == 1) s = 0; else if (w == 2) s = bestFrom[(size_t) i];
            }
        }

        // ---- tidy it the way a player would
        segs.clear();
        for (int i = 0; i < F;)
        {
            if (state[(size_t) i] < 0) { ++i; continue; }
            int j = i;
            while (j < F && state[(size_t) j] == state[(size_t) i]) ++j;
            segs.push_back ({ i, j, state[(size_t) i], false });
            i = j;
        }
        auto attackNear = [&] (int a, int back, int ahead)
        {
            int at = -1;
            for (int k = std::max (1, a - back); k <= std::min (F - 1, a + ahead); ++k)
                if (peakOn[(size_t) k] >= T.splitAt && (at < 0 || peakOn[(size_t) k] > peakOn[(size_t) at])) at = k;
            return at;
        };
        // a note starts at its attack (the pitch readings are a little late or early around it); with no attack, where
        // the sound began (a voice easing into a note)
        for (size_t k = 0; k < segs.size(); ++k)
        {
            auto& g = segs[k];
            const int floorAt = k > 0 ? segs[k - 1].a + 1 : 0;
            const bool joined = k > 0 && segs[k - 1].b >= g.a;
            // (a low note takes longer to show its pitch: two and a half of its waves must have gone by)
            const double wave = 1.0 / (440.0 * std::pow (2.0, (g.n - 69) / 12.0));
            int at = attackNear (g.a, std::clamp ((int) std::lround (2.5 * wave / hopSec) + 3, 5, 12), 3);
            if (at >= 0 && at < g.b && at >= floorAt) { g.a = at; g.attack = true; }
            else if (! joined)
            {
                int a = g.a;
                const int stop = std::max (k > 0 ? segs[k - 1].b : 0, g.a - 8);
                while (a - 1 >= stop && env[(size_t) (a - 1)] >= gateOn) --a;
                g.a = a;
            }
            if (k > 0 && segs[k - 1].b > g.a) segs[k - 1].b = g.a;
        }
        // the same note played or sung again: a clear attack inside a note splits it
        const int minF = std::max (2, (int) std::lround (T.minNote / hopSec));
        for (size_t k = 0; k < segs.size(); ++k)
        {
            const auto g = segs[k];
            for (int i = g.a + minF; i <= g.b - minF; ++i)
                if (peakOn[(size_t) i] >= T.splitAt)
                {
                    segs[k].b = i;
                    segs.insert (segs.begin() + (long) k + 1, { i, g.b, g.n, true });
                    break;                                                                   // (the rest of it is looked at next)
                }
        }
        // what was really heard in a stretch of readings, for the note n it was taken as: the pitch it sat at, how
        // far it moved, and how loud it got
        struct Heard { float low, mid, high, peak; };
        auto heard = [&] (const Seg& g)
        {
            scratch.clear();
            float peak = -200.0f;
            for (int i = g.a; i < g.b; ++i)
            {
                peak = std::max (peak, env[(size_t) i]);
                const auto& f = feat[(size_t) i];
                float nearest = 1.5f, at = -1.0f;
                for (int j = 0; j < f.nc; ++j)
                    if (usable (f, j) && std::abs (f.p[j] - tune[(size_t) i] - (float) g.n) < nearest)
                    {
                        nearest = std::abs (f.p[j] - tune[(size_t) i] - (float) g.n);
                        at = f.p[j] - tune[(size_t) i];
                    }
                if (at >= 0) scratch.push_back (at);
            }
            if (scratch.empty()) return Heard { (float) g.n, (float) g.n, (float) g.n, peak };
            std::sort (scratch.begin(), scratch.end());
            const size_t m = scratch.size();
            return Heard { scratch[m / 10], scratch[m / 2], scratch[m - 1 - m / 10], peak };
        };
        auto joined = [&] (size_t k) { return k > 0 && k < segs.size() && segs[k].a - segs[k - 1].b <= 2; };     // k follows k-1 with no gap
        auto secs = [&] (const Seg& g) { return (g.b - g.a) * hopSec; };
        for (int pass = 0; pass < 200; ++pass)
        {
            bool changed = false;
            for (size_t k = 0; k < segs.size() && ! changed; ++k)
            {
                const auto g = segs[k];
                const bool hasPrev = joined (k), hasNext = joined (k + 1);
                // an octave (or a twelfth, two octaves) from the note before, with no new attack: the same note. A
                // string's overtone taking over as it rings, a voice breaking, or a reading that slipped; the longer
                // of the two is the note.
                if (hasPrev && ! g.attack)
                {
                    const int up = std::abs (g.n - segs[k - 1].n);
                    if (up == 12 || up == 19 || up == 24)
                    {
                        if (g.b - g.a > segs[k - 1].b - segs[k - 1].a) segs[k - 1].n = g.n;
                        segs[k - 1].b = g.b;
                        segs.erase (segs.begin() + (long) k);
                        changed = true;
                        continue;
                    }
                }
                // on the way from one note to the next (a slide, a bend, a voice gliding): short, never still, in
                // between the two, and no attack at either end. Each neighbour gets half of it.
                if (hasPrev && hasNext && ! g.attack && ! segs[k + 1].attack && secs (g) < T.slideMax
                    && (g.n - segs[k - 1].n) * (segs[k + 1].n - g.n) > 0)
                {
                    const auto h = heard (g);
                    if (h.high - h.low > 0.6f)
                    {
                        const int mid = (g.a + g.b) / 2;
                        segs[k - 1].b = mid; segs[k + 1].a = mid;
                        segs.erase (segs.begin() + (long) k);
                        changed = true;
                        continue;
                    }
                }
                // a voice easing up into a note from a little below (at the start of a phrase or a syllable): that
                // is the note it arrives at
                if (T.scoopMax > 0 && hasNext && ! segs[k + 1].attack && (! hasPrev || g.attack) && secs (g) < T.scoopMax
                    && segs[k + 1].b - segs[k + 1].a > g.b - g.a && segs[k + 1].n > g.n && segs[k + 1].n - g.n <= 2)
                {
                    segs[k + 1].a = g.a;
                    segs[k + 1].attack = g.attack;
                    segs.erase (segs.begin() + (long) k);
                    changed = true;
                    continue;
                }
                // a pick while the string before still rings: for a moment the two blur into a pitch between the frets,
                // then the new note stands clear. That moment is the start of the new note.
                if (T.blurMax > 0 && hasNext && g.attack && ! segs[k + 1].attack && secs (g) < T.blurMax
                    && segs[k + 1].b - segs[k + 1].a > g.b - g.a && std::abs (segs[k + 1].n - g.n) <= 2)
                {
                    const auto h = heard (g);
                    if (std::abs (h.mid - (float) g.n) > 0.2f || h.high - h.low > 0.5f)
                    {
                        segs[k + 1].a = g.a;
                        segs[k + 1].attack = true;
                        segs.erase (segs.begin() + (long) k);
                        changed = true;
                        continue;
                    }
                }
                // the end of a note falling away: after it with no attack, short, much quieter, then nothing
                if (hasPrev && ! hasNext && ! g.attack && secs (g) < 0.25 && heard (g).peak <= heard (segs[k - 1]).peak - T.tailDb)
                {
                    segs.erase (segs.begin() + (long) k);
                    changed = true;
                    continue;
                }
                // too short to be a note: part of the note beside it (the one it leads into, if it began with an
                // attack or nothing came before; else the nearer in pitch), or nothing at all if it stands alone
                if (! g.kept && g.b - g.a < minF)
                {
                    if (hasNext && (! hasPrev || g.attack || std::abs (segs[k + 1].n - g.n) < std::abs (segs[k - 1].n - g.n)))
                    {
                        segs[k + 1].a = g.a;
                        segs[k + 1].attack = segs[k + 1].attack || g.attack;
                    }
                    else if (hasPrev)
                        segs[k - 1].b = g.b;
                    else if (secs (g) >= T.minAlone)
                    {
                        segs[k].kept = true;                                                 // short, but a note of its own
                        changed = true;
                        continue;
                    }
                    segs.erase (segs.begin() + (long) k);
                    changed = true;
                    continue;
                }
                // the same note twice with no attack: one note. Its pitch wandered off for a moment, or (a longer gap,
                // the sound never dropping) another string rang along and blurred it.
                bool same = k > 0 && g.n == segs[k - 1].n && ! g.attack && g.a - segs[k - 1].b <= 30;
                for (int i = same ? segs[k - 1].b + 5 : g.a; same && i < g.a; ++i)
                    same = env[(size_t) i] >= gateOn && peakOn[(size_t) i] < T.splitAt;
                if (same)
                {
                    segs[k - 1].b = g.b;
                    segs.erase (segs.begin() + (long) k);
                    changed = true;
                    continue;
                }
            }
            if (! changed) break;
        }
        // much quieter than the take's notes: a string buzzing along, a finger lifting off, the room
        if (segs.size() >= 3)
        {
            scratch.clear();
            for (auto& g : segs) scratch.push_back (*std::max_element (env.begin() + g.a, env.begin() + g.b));
            auto sorted = scratch;
            std::nth_element (sorted.begin(), sorted.begin() + (long) (sorted.size() / 2), sorted.end());
            const float usual = sorted[sorted.size() / 2];
            size_t w = 0;
            for (size_t k = 0; k < segs.size(); ++k)
                if (scratch[k] >= usual - T.weakDb) segs[w++] = segs[k];
            segs.resize (w);
        }

        // ---- the notes, and the line that was followed
        frames.reserve ((size_t) F);
        size_t g = 0;
        for (int i = 0; i < F; ++i)
        {
            while (g < segs.size() && segs[g].b <= i) ++g;
            float m = -1.0f;
            if (g < segs.size() && segs[g].a <= i)
            {
                const auto& f = feat[(size_t) i];
                float nearest = 1.5f;
                for (int j = 0; j < f.nc; ++j)
                    if (usable (f, j) && std::abs (f.p[j] - tune[(size_t) i] - (float) segs[g].n) < nearest)
                    {
                        nearest = std::abs (f.p[j] - tune[(size_t) i] - (float) segs[g].n);
                        m = f.p[j];
                    }
            }
            frames.push_back ({ (i + 0.5) * hopSec, m, feat[(size_t) i].rms, tune[(size_t) i] });
        }
        for (auto& s : segs)
        {
            // exactly what was heard: the middle of its readings, leaving out its first and last fifth
            scratch.clear();
            const int trim = (s.b - s.a) / 5;
            for (int i = s.a + trim; i < s.b - trim; ++i)
                if (frames[(size_t) i].midi >= 0) scratch.push_back (frames[(size_t) i].midi);
            float p = (float) s.n + tune[(size_t) std::min (F - 1, (s.a + s.b) / 2)];
            if (! scratch.empty())
            {
                std::nth_element (scratch.begin(), scratch.begin() + (long) (scratch.size() / 2), scratch.end());
                p = scratch[scratch.size() / 2];
            }
            notes.push_back ({ s.a * hopSec, s.b * hopSec, std::clamp (s.n, 0, 127), p });
        }
        stillSounding = ! segs.empty() && segs.back().b >= F;
    }

private:
    friend struct Debug;                 // (a test tool prints the readings)
    // What differs between listening to a voice and to a guitar.
    struct Tune
    {
        float low, high;            // the notes it can be (MIDI)
        float onCost, offCost;      // what starting and ending a note cost, in readings' worth of evidence
        float changeCost;           // and changing to another note with no new attack
        float wrongCost;            // a reading with a clear pitch that isn't the note's (also: per semitone off, squared)
        float noPitchCost;          // a reading with sound but no clear pitch, inside a note
        float quietCost;            // a reading with no sound, inside a note
        float missCost;             // a clear, loud pitch that no note accounts for
        float minNote, minAlone;    // seconds: shorter is part of its neighbour; alone and shorter than minAlone is nothing
        float attackDb;             // the level jump that is a new attack
        float attackWithClickDb;    // ... when there's a click in the highs at the same moment
        float clickDb;              // how much the highs must jump to be a click
        float dipDb;                // the dip between two syllables on one note (0: not looked for)
        float splitAt;              // how clear an attack must be to start a new note
        float range, aboveFloor;    // dB: how far below the loud parts still counts, and how far above the room it must be
        float weakDb;               // notes this much quieter than the usual note are left out
        float driftSec;             // the tuning is followed over this long either side (0: one tuning for the take)
        float echoCost;             // a pitch that is another one's echo an octave or more below
        float blipAt;               // a pick with no jump in level: how much less the wave must match itself for a moment (0: not looked for)
        float slideMax;             // seconds: a note on the way between two others, shorter than this, is the slide
        float scoopMax;             // seconds: a note leading up into the next from just below, shorter than this, is part of it (0: no)
        float tailDb;               // a short last bit this much quieter than the note before it is that note falling away
        float blurMax;              // seconds: a pick's first moment between the frets (the last note still ringing) is part of the note (0: no)
        float swellSec;             // a rise in level with nothing in the highs is no attack if it was this loud within so long (0: not looked at)
    };
    static Tune tuneFor (Mode m)
    {
        if (m == Mode::guitar)
            return { 26, 91, 3.5f, 2.5f, 4.0f, 2.0f, 1.2f, 1.5f, 2.0f, 0.05f, 0.05f, 6.0f, 2.5f, 9.0f, 0.0f, 0.5f, 36.0f, 6.0f, 24.0f, 0.0f, 0.8f, 0.035f, 0.10f, 0.0f, 12.0f, 0.10f, 0.25f };
        return { 36, 86, 4.0f, 2.5f, 9.0f, 2.0f, 1.2f, 1.5f, 2.0f, 0.09f, 0.10f, 9.0f, 9.0f, 99.0f, 10.0f, 0.5f, 30.0f, 6.0f, 20.0f, 8.0f, 0.8f, 0.0f, 0.20f, 0.20f, 10.0f, 0.0f, 0.0f };
    }

    Mode mode = Mode::voice;
    double inRate = 48000, rate = 12000;
    int factor = 4, hop = 120, win = 768, lagMin = 7, lagMax = 334, sumLen = 434, half = 4, mask = 2047;
    int acc = 0, inSlice = 0, hfN = 0;
    long long count = 0, pitched = 0;
    double sliceE = 0, hfAcc = 0;
    float slicePk = 0, lastDb = -120.0f, lastTuning = 0;
    bool stillSounding = false;
    obs::dsp::Svf aa[2], hf, rumble, dark[2];
    std::vector<float> hist, histLow;
    int lowLagMin = 46;

    // one reading (10 ms): the level, and the pitches it could be (d: how unsure, 0 = certain; echo: how much it looks
    // like the echo of a higher one)
    struct Feat { float rms = -120, peak = -120, hf = -120; float p[6] {}, d[6] {}, echo[6] {}; int8_t nc = 0; };
    std::vector<Feat> feat;
    struct Seg { int a, b, n; bool attack; bool kept = false; };

    // (kept between calls so that decoding ten times a second allocates nothing)
    std::vector<float> buf, cm, env, on, peakOn, nearOn, tune, cost, next, emit, scratch, clear, hann;
    std::vector<double> diff, cs, sn, wt;
    std::vector<int8_t> best, above;
    std::vector<uint8_t> from, bestFrom;
    std::vector<int> state;
    std::vector<Seg> segs;
    struct Dip { float p, d; };
    std::vector<Dip> dips;

    // The pitches reading i could be: the dips of the "how unlike itself, shifted" curve (YIN, de Cheveigne &
    // Kawahara 2002), each refined between samples. The 64 ms it looks at are centred on the reading.
    // It is done twice: on the sound as it is, and for low notes on a darker copy (nothing above 500 Hz). A thick
    // low string's overtones are a little sharp of where they should be, more the higher they are, so with all of
    // them in, the wave never quite repeats; without the high ones it does.
    void listen (long long i)
    {
        auto& f = feat[(size_t) i];
        f.nc = 0;
        dips.clear();
        const long long start = i * hop + hop / 2 - win / 2;
        if (! dipsOf (hist, start, lagMin, false)) return;
        dipsOf (histLow, start, lowLagMin, true);
        // the four to keep: of those about as deep as the deepest, the shortest periods. (A note also repeats after
        // two, three, four... of its periods, and those dips are just as deep: the note itself is the first of
        // them, or now and then the second.)
        float deepest = 1.0f;
        for (auto& dip : dips) deepest = std::min (deepest, dip.d);
        std::sort (dips.begin(), dips.end(), [] (const Dip& a, const Dip& b) { return a.p > b.p; });
        for (auto& dip : dips)
            if (dip.d <= deepest + 0.25f && f.nc < 4) { f.p[f.nc] = dip.p; f.d[f.nc] = dip.d; ++f.nc; }
        if (f.nc == 0) return;
        // which of them are echoes (by their overtones). And an echo gives its note away: if that note isn't among
        // the pitches yet (two strings a tone apart blur into one dip, but their echoes an octave down don't), it is
        // added, as clear as its echo.
        loadWindow (hist, start);
        const int found = f.nc;
        for (int j = 0; j < found; ++j)
        {
            int every = 0;
            f.echo[j] = echoOf (f.p[j], every);
            if (f.echo[j] < 0.7f || every < 2 || f.nc >= 6) continue;
            const float source = f.p[j] + 12.0f * std::log2 ((float) every);
            bool had = false;
            for (int k = 0; k < f.nc; ++k) had = had || std::abs (f.p[k] - source) < 0.4f;
            if (had) continue;
            int none = 0;
            f.p[f.nc] = source; f.d[f.nc] = f.d[j] + 0.02f; f.echo[f.nc] = echoOf (source, none);
            ++f.nc;
        }
        // The clearest "pitch" was two notes sounding as one (see echoOf): each of them alone is much less clear,
        // too little to have been kept above, but they are what is really there.
        bool together = false;
        for (int j = 0; j < found; ++j) together = together || f.echo[j] > 1.5f;
        for (size_t k = 0; together && k < dips.size() && f.nc < 6; ++k)
        {
            bool had = false;
            for (int j = 0; j < f.nc; ++j) had = had || std::abs (f.p[j] - dips[k].p) < 0.4f;
            if (had || dips[k].d >= 0.55f) continue;
            int none = 0;
            f.p[f.nc] = dips[k].p; f.d[f.nc] = dips[k].d; f.echo[f.nc] = echoOf (dips[k].p, none);
            ++f.nc;
        }
    }
    // How much a pitch looks like the echo of a higher one (0: not at all, 1: surely). A real note has overtones at
    // once, twice, three times... its pitch. The echo an octave below a note only has the even ones (they are the
    // note's own), the echo a twelfth below only every third, and so on: nothing at all in between.
    float echoOf (float pitch, int& every)
    {
        every = 0;
        const double hz = 440.0 * std::pow (2.0, (pitch - 69.0) / 12.0);
        const int H = std::min (12, (int) (2000.0 / hz));
        if (H < 4) return 0.0f;
        float power[13] {};
        for (int h = 1; h <= H; ++h) power[h] = powerAt (hz * h);
        float worst = 0.0f;
        for (int m = 2; m <= 4 && 2 * m <= H; ++m)
        {
            float with = 0.0f, between = 0.0f;
            const int top = std::min (H, std::max (6, 2 * m));
            for (int h = 1; h <= top; ++h) (h % m == 0 ? with : between) += power[h];
            const float is = with > 0.0f ? std::clamp ((0.15f - between / with) / 0.12f, 0.0f, 1.0f) : 0.0f;
            if (is > worst) { worst = is; every = m; }
        }
        // Two strings ringing together (a fourth apart, say) repeat as one wave far below both: a "note" with
        // nothing at its own pitch nor an octave above it, only higher up. No string and no voice sounds like that.
        float all = 0.0f;
        for (int h = 1; h <= H; ++h) all += power[h];
        if (all > 0.0f)
        {
            if ((power[1] + power[2]) / all < 0.01f) { every = 0; return 2.0f; }          // (2: not a note at all)
        }
        return worst;
    }
    // how much of one frequency there is in the 64 ms being looked at (buf), through a smooth window
    float powerAt (double hz)
    {
        if (hann.size() != (size_t) win)
        {
            hann.resize ((size_t) win);
            for (int k = 0; k < win; ++k) hann[(size_t) k] = 0.5f - 0.5f * (float) std::cos (6.283185307179586 * (k + 0.5) / win);
        }
        const double w = 6.283185307179586 * hz / rate;
        const float c = (float) (2.0 * std::cos (w));
        float s1 = 0.0f, s2 = 0.0f;                                   // (Goertzel)
        for (int k = 0; k < win; ++k)
        {
            const float s0 = hann[(size_t) k] * buf[(size_t) k] + c * s1 - s2;
            s2 = s1; s1 = s0;
        }
        return s1 * s1 + s2 * s2 - c * s1 * s2;
    }
    double loadWindow (const std::vector<float>& from, long long start)
    {
        buf.resize ((size_t) win);
        double e = 0;
        for (int k = 0; k < win; ++k)
        {
            const long long at = start + k;
            const float v = at < 0 || at >= count || count - at > (long long) from.size() ? 0.0f : from[(size_t) (at & mask)];
            buf[(size_t) k] = v;
            e += (double) v * v;
        }
        return e;
    }
    bool dipsOf (const std::vector<float>& from, long long start, int firstLag, bool lowCopy)
    {
        if (loadWindow (from, start) / win < 1.0e-9) return false;
        diff.assign ((size_t) lagMax + 2, 0.0);
        for (int tau = 1; tau <= lagMax; ++tau)
        {
            const float* a = buf.data() + (lagMax - tau) / 2;
            const float* b = a + tau;
            float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
            int k = 0;
            for (; k + 4 <= sumLen; k += 4)
            {
                const float d0 = a[k] - b[k], d1 = a[k + 1] - b[k + 1], d2 = a[k + 2] - b[k + 2], d3 = a[k + 3] - b[k + 3];
                s0 += d0 * d0; s1 += d1 * d1; s2 += d2 * d2; s3 += d3 * d3;
            }
            for (; k < sumLen; ++k) { const float d0 = a[k] - b[k]; s0 += d0 * d0; }
            diff[(size_t) tau] = (double) s0 + s1 + s2 + s3;
        }
        cm.assign ((size_t) lagMax + 2, 1.0f);
        double run = 0;
        for (int tau = 1; tau <= lagMax; ++tau)
        {
            run += diff[(size_t) tau];
            cm[(size_t) tau] = run > 0 ? (float) (diff[(size_t) tau] * tau / run) : 1.0f;
        }
        for (int tau = firstLag; tau < lagMax; ++tau)
        {
            const float c = cm[(size_t) tau], l = cm[(size_t) tau - 1], r = cm[(size_t) tau + 1];
            if (c >= 0.6f || c >= l || c > r) continue;
            const float den = l - 2.0f * c + r;
            const float off = den > 1.0e-9f ? std::clamp (0.5f * (l - r) / den, -0.5f, 0.5f) : 0.0f;
            const float depth = std::max (0.0f, c - 0.25f * (l - r) * off);
            const float pitch = 69.0f + 12.0f * std::log2 ((float) (rate / ((double) tau + off)) / 440.0f);
            if (lowCopy)
            {
                // the same pitch as one already found: the clearer reading of the two; else a pitch of its own
                bool had = false;
                for (auto& dip : dips)
                    if (std::abs (dip.p - pitch) < 0.4f) { if (depth < dip.d) dip.d = depth; had = true; }
                if (had) continue;
            }
            dips.push_back ({ pitch, depth });
        }
        return true;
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
    auto snapB = [grid] (double b) { return std::round (b / grid) * grid; };
    for (auto& n : notes)
    {
        const int midi = clampNote (n.midi);
        const double s = snapB ((n.start - t0) * perSec);
        double e = snapB ((n.end - t0) * perSec);
        if (e < s + grid) e = s + grid;
        if (! out.empty())
        {
            auto& prev = out.back();
            if (s <= prev.beat - firstBeat + 1e-9)
            {
                // two notes landed on the same grid line: keep the longer one
                if (e - s > prev.length) { prev.midi = midi; prev.length = e - s; }
                continue;
            }
            const double prevEnd = prev.beat + prev.length - firstBeat;
            if (prevEnd > s + 1e-9) prev.length = s - (prev.beat - firstBeat);    // one note at a time
        }
        out.push_back ({ firstBeat + s, e - s, midi });
    }
    return out;
}
} // namespace hum
