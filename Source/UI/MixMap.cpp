#include "MixMap.h"
#include <thread>
#include "Browser.h"
#include "../Core/Headroom.h"
#include "../Core/MixProbe.h"
#include "../Stock/StockPlugins.h"

namespace MixMap
{
namespace
{
    const juce::Colour noColour { 0xff8a8e94 };          // a track or folder without a colour (as the mixer draws it)
    const juce::Colour orange { 0xffffb870 }, orangeText { 0xffffcf9e }, selBg { 0xff28394d }, selFg { 0xff9fd0ff };
    const juce::String dash = juce::String::fromUTF8 ("\xe2\x80\x93"), dot = juce::String::fromUTF8 (" \xc2\xb7 "),
                       minus = juce::String::fromUTF8 ("\xe2\x88\x92");

    float log2Hz (float hz)                         { return std::log2 (juce::jmax (1.0f, hz)); }
    constexpr int brandH = 52;                      // the "Mix Map" row with the gem, above the track list
    juce::String hzText (float hz)
    {
        if (hz >= 10000.0f) return juce::String (juce::roundToInt (hz / 1000.0f)) + "k";
        if (hz >= 1000.0f)  return juce::String (std::round (hz / 100.0f) / 10.0f) + "k";
        return juce::String (juce::roundToInt (hz));
    }
    juce::String rangeText (int lo, int hi)
    {
        return hzText (juce::jmax (20.0f, bandHz[lo] / juce::MathConstants<float>::sqrt2)) + dash
             + hzText (juce::jmin (20000.0f, bandHz[hi] * juce::MathConstants<float>::sqrt2)) + " Hz";
    }
    juce::String dbText (float db)                  { return db <= -99.0f ? juce::String ("Silent") : (db < 0 ? minus : juce::String()) + juce::String (std::abs (db), 1) + " dB"; }
    juce::String depthName (float d)                { return d < 0.34f ? "Front" : d < 0.62f ? "Middle" : "Back"; }
    float gainOf (float db)                         { return db <= -99.0f ? 0.0f : juce::Decibels::decibelsToGain (db); }

    // How much of a track is reverb or echo: its reverb and delay plugins (their mix), and its sends.
    // (what kind each plugin is: worked out once per plugin, not twice a second)
    float wetOf (te::AudioTrack& t, std::map<te::EditItemID, int>& kinds)
    {
        float dry = 1.0f;
        auto take = [&dry] (float w) { dry *= 1.0f - juce::jlimit (0.0f, 1.0f, w); };
        for (auto* p : t.pluginList.getPlugins())
        {
            if (p == nullptr || ! p->isEnabled()) continue;
            if (auto* send = dynamic_cast<te::AuxSendPlugin*> (p))
            {
                take (0.8f * juce::jlimit (0.0f, 1.0f, gainOf (send->getGainDb())));
                continue;
            }
            auto* ext = dynamic_cast<te::ExternalPlugin*> (p);
            auto known = kinds.find (p->itemID);
            if (known == kinds.end())
            {
                bool space = false, echo = false;
                if (ext != nullptr)
                {
                    const auto kind = PluginKinds::of (ext->desc);
                    space = kind.group == "Reverb";
                    echo = kind.group == "Delay";
                }
                else
                {
                    const auto n = p->getName().toLowerCase();
                    space = n.contains ("reverb");
                    echo = n.contains ("delay") || n.contains ("echo");
                }
                if (kinds.size() > 4000) kinds.clear();
                known = kinds.emplace (p->itemID, space ? 1 : echo ? 2 : 0).first;
            }
            if (known->second == 0) continue;
            const bool space = known->second == 1;
            // its mix: "Mix", "Dry/Wet" or "Blend" first, else a "...Mix" or "Wet..." setting (an external plugin's own
            // "Wet Level" / "Dry Level" are the engine's output levels, not the plugin's mix)
            float mix = -1.0f;
            int found = 0;
            for (auto* ap : p->getAutomatableParameters())
            {
                const auto n = ap->getParameterName().toLowerCase().trim();
                if (ext != nullptr && (n == "wet level" || n == "dry level")) continue;
                const int rank = (n == "mix" || n == "dry/wet" || n == "wet/dry" || n == "blend") ? 3
                               : (n.endsWith (" mix") || n.startsWith ("mix ")) ? 2
                               : (n.contains ("wet") && ! n.contains ("dry")) ? 1 : 0;
                if (rank <= found) continue;
                found = rank;
                const auto range = ap->getValueRange();
                mix = range.getLength() > 0.0f ? (ap->getCurrentValue() - range.getStart()) / range.getLength() : ap->getCurrentValue();
            }
            take ((space ? 1.0f : 0.55f) * (mix < 0.0f ? 0.35f : juce::jlimit (0.0f, 1.0f, mix)));
        }
        return 1.0f - dry;
    }

    HeadroomPlugin* headroomOf (te::AudioTrack& t)
    {
        for (auto* p : t.pluginList.getPlugins())
            if (auto* h = dynamic_cast<HeadroomPlugin*> (p))
                return h;
        return nullptr;
    }
}

//==============================================================================
Analyser::Analyser() : window ((size_t) length), work ((size_t) length * 2)
{
    for (int i = 0; i < length; ++i)
        window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) (length - 1));
}

Frame Analyser::analyse (const float* l, const float* r, double sampleRate)
{
    Frame f;
    double el = 0.0, er = 0.0, elr = 0.0;
    for (int i = 0; i < length; ++i)
    {
        const double a = l[i], b = r[i];
        el += a * a;
        er += b * b;
        elr += a * b;
        work[(size_t) i] = 0.5f * (l[i] + r[i]) * window[(size_t) i];
    }
    std::fill (work.begin() + length, work.end(), 0.0f);
    const double mean = (el + er) / (2.0 * length);
    f.energyDb = mean > 1.0e-12 ? (float) (10.0 * std::log10 (mean)) : -100.0f;
    if (f.energyDb <= -100.0f)
        return f;

    f.balance = (float) ((er - el) / juce::jmax (1.0e-20, el + er));
    const double small = juce::jmin (el, er), big = juce::jmax (el, er);
    if (small > big * 0.001)                                 // both sides play (one side 30 dB below: just one side)
    {
        const double corr = elr / std::sqrt (el * er);
        f.width = (float) juce::jlimit (0.0, 1.0, 1.0 - corr);
    }

    fft.performFrequencyOnlyForwardTransform (work.data(), true);
    const double binHz = sampleRate / length;
    const double firstEdge = bandHz[0] / juce::MathConstants<double>::sqrt2;   // ~22 Hz
    for (int k = 1; k <= length / 2; ++k)
    {
        const double hz = k * binHz;
        if (hz < firstEdge) continue;
        const int b = (int) std::floor (std::log2 (hz / firstEdge));
        if (b < 0 || b >= numBands) continue;
        const float m = work[(size_t) k];
        f.band[b] += m * m;
    }
    return f;
}

//==============================================================================
Track::Track()
{
    std::fill (std::begin (fast), std::end (fast), -100.0f);
    std::fill (std::begin (slow), std::end (slow), 0.0f);
}

//==============================================================================
class Model
{
public:
    Model (ViewState& v, State& s) : view (v), state (s), bufL ((size_t) Analyser::length), bufR ((size_t) Analyser::length) {}

    ViewState& view;
    State& state;
    std::vector<std::unique_ptr<Group>> groups;          // folders and the tracks in no folder, in the track list's order
    // the track list row by row, exactly as it is (a folder: track = nullptr). Usually a folder's tracks follow it,
    // but wherever a track really is, that's where the map's list shows it
    std::vector<std::pair<Group*, Track*>> order;
    std::vector<std::unique_ptr<Track>> tracks;          // every track (no folders), in the track list's order
    std::vector<Clash> clashes;                          // fighting pairs (worked out a few times a second)
    te::EditItemID hover;                                // under the mouse (map or list)

    void release()
    {
        if (! tracks.empty()) state.heard.clear();          // only the tracks there are now
        for (auto& t : tracks) keep (*t);
        clashes.clear();
        order.clear();                                   // (before the groups and tracks it points at go)
        groups.clear();
        tracks.clear();
        hover = {};
    }

    void rebuild()
    {
        std::map<te::EditItemID, std::unique_ptr<Track>> old;
        for (auto& t : tracks) old[t->id] = std::move (t);
        tracks.clear();
        groups.clear();
        order.clear();
        clashes.clear();
        auto& s = view.session;
        if (! s.hasEdit()) return;

        // the folders first (a track can sit above its folder in the list), then everything in order
        std::map<te::EditItemID, std::unique_ptr<Group>> made;
        std::map<te::EditItemID, Group*> folders;
        for (auto* at : s.tracks())
            if (Session::isFolder (*at))
            {
                auto g = std::make_unique<Group>();
                g->id = at->itemID;
                g->folder = true;
                folders[at->itemID] = g.get();
                made[at->itemID] = std::move (g);
            }
        int number = 0;
        for (auto* at : s.tracks())
        {
            ++number;                                    // numbered as the track list numbers them (folders count)
            if (Session::isFolder (*at))
            {
                auto& g = made[at->itemID];
                if (g == nullptr) continue;
                g->number = number;
                order.push_back ({ g.get(), nullptr });
                groups.push_back (std::move (g));
                // a folder the list hasn't met yet starts open or closed as it is in the project
                if (state.seenFolders.insert (at->itemID).second)
                {
                    if (s.isFolded (*at)) state.open.erase (at->itemID);
                    else                  state.open.insert (at->itemID);
                }
                continue;
            }
            std::unique_ptr<Track> tr;
            if (auto it = old.find (at->itemID); it != old.end() && it->second != nullptr)
                tr = std::move (it->second);
            else
            {
                tr = std::make_unique<Track>();
                if (auto h = state.heard.find (at->itemID); h != state.heard.end() && h->second.name == at->getName())   // heard before the map was closed
                {
                    std::copy (std::begin (h->second.fast), std::end (h->second.fast), tr->fast);
                    std::copy (std::begin (h->second.slow), std::end (h->second.slow), tr->slow);
                    tr->width = h->second.width;
                    tr->balance = h->second.balance;
                    tr->loudPre = h->second.loudPre;
                    tr->frames = h->second.frames;
                    tr->analysed = h->second.analysed;
                    tr->heard = h->second.heard;
                }
            }
            tr->track = at;
            tr->id = at->itemID;
            tr->number = number;
            auto* hp = headroomOf (*at);
            if (tr->headroom.get() != hp)
            {
                tr->headroom = hp;
                tr->seen = hp != nullptr ? hp->probe.totalWritten() : 0;
            }
            if (auto* lm = at->getLevelMeterPlugin())
                tr->meter.attach (*lm);
            Group* g = nullptr;
            if (auto* f = s.folderOf (*at))
                if (auto it = folders.find (f->itemID); it != folders.end())
                    g = it->second;
            if (g == nullptr)
            {
                auto ng = std::make_unique<Group>();
                ng->id = at->itemID;
                g = ng.get();
                groups.push_back (std::move (ng));
            }
            tr->group = g->id;
            g->tracks.push_back (tr.get());
            order.push_back ({ g, tr.get() });
            tracks.push_back (std::move (tr));
        }
        cursor = 0;
        refreshFacts();
        place (0.0f, true);
    }

    // remember what was measured of it (for when the map opens again)
    void keep (const Track& t)
    {
        if (! t.analysed && ! t.heard) return;
        auto& h = state.heard[t.id];
        std::copy (std::begin (t.fast), std::end (t.fast), h.fast);
        std::copy (std::begin (t.slow), std::end (t.slow), h.slow);
        h.width = t.width;
        h.balance = t.balance;
        h.loudPre = t.loudPre;
        h.frames = t.frames;
        h.analysed = t.analysed;
        h.heard = t.heard;
        h.name = t.name;
    }

    // muted in the project: by its own M, its folder's, or another track's solo
    static bool mutedNow (const te::AudioTrack& t)   { return t.isMuted (true) || ! t.shouldBePlayed(); }

    // names, colours (the track's own, else its folder's, as the track list shows them), pans, faders, reverb
    void refreshFacts()
    {
        auto& s = view.session;
        for (auto& tr : tracks)
        {
            auto* t = tr->track.get();
            if (t == nullptr) continue;
            tr->name = t->getName();
            tr->muted = mutedNow (*t);
            if (tr->heard) tr->loud = juce::jmax (-100.0f, tr->loudPre + s.volumeDb (t));
            auto* f = s.folderOf (*t);
            tr->colour = Theme::hasColour (*t) ? t->getColour() : (f != nullptr && Theme::hasColour (*f) ? f->getColour() : noColour);
            if (auto* vp = t->getVolumePlugin()) tr->pan = vp->getPan();
            tr->faderDb = s.volumeDb (t);
            tr->wet = wetOf (*t, pluginKinds);
        }
        for (auto& g : groups)
        {
            if (g->folder)
            {
                if (auto* f = dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.edit(), g->id)))
                {
                    g->name = f->getName();
                    g->colour = Theme::hasColour (*f) ? f->getColour() : noColour;
                }
            }
            else if (! g->tracks.empty())
            {
                g->name = g->tracks.front()->name;
                g->colour = g->tracks.front()->colour;
            }
        }
    }

    // every frame: the meters, and a ring for each hit
    void live (float dt)
    {
        for (auto& tr : tracks)
        {
            tr->meter.update();
            if (tr->track != nullptr)                    // the fader and pan, every frame: the orb follows a fader as it moves
            {
                if (auto* vp = tr->track->getVolumePlugin())
                {
                    tr->pan = vp->getPan();
                    tr->faderDb = Headroom::shownFromEngine (vp->getVolumeDb());
                }
                tr->muted = mutedNow (*tr->track);
            }
            const float lv = juce::jmax (tr->meter.level[0], tr->meter.level[1]);
            if (lv > tr->levelDb + 4.0f && lv > -40.0f && tr->ring > 0.25f)
                tr->ring = 0.0f;                         // a hit: a ring goes out (animate() grows it)
            tr->levelDb = lv;
            if (lv > -60.0f)
            {
                // its usual level is kept before the fader, so moving the fader (even stopped) resizes it at once
                const float pre = lv - tr->faderDb;
                tr->loudPre = tr->heard ? tr->loudPre + (pre - tr->loudPre) * juce::jmin (1.0f, dt * 0.35f) : pre;
                tr->heard = true;
            }
            if (tr->heard)
                tr->loud = juce::jmax (-100.0f, tr->loudPre + tr->faderDb);
        }
    }

    // every drawn frame (up to 60 a second): the level as drawn eases to the meter's, so an orb pumps smoothly
    // between meter readings (which come ~30 times a second); rings grow
    void animate (float dt)
    {
        const float up = juce::jmin (1.0f, dt * 45.0f), down = juce::jmin (1.0f, dt * 14.0f);
        for (auto& tr : tracks)
        {
            const float target = tr->levelDb;
            tr->showDb += (target - tr->showDb) * (target > tr->showDb ? up : down);
            if (tr->showDb < -99.0f || (target <= -100.0f && tr->showDb < -70.0f)) tr->showDb = target;
            tr->amp = juce::jlimit (0.0f, 1.0f, (tr->showDb + 48.0f) / 48.0f);
            tr->ring = juce::jmin (1.0f, tr->ring + dt * 2.1f);
        }
    }

    // the octave levels, width and balance from the probes (a few tracks per frame)
    void analyse (int maxTracks)
    {
        const size_t n = tracks.size();
        if (n == 0) return;
        int done = 0;
        size_t visited = 0;
        for (; visited < n && done < maxTracks; ++visited)
        {
            auto& tr = *tracks[(cursor + visited) % n];
            auto* hp = dynamic_cast<HeadroomPlugin*> (tr.headroom.get());
            if (hp == nullptr) continue;
            if (hp->probe.readNewest (bufL.data(), bufR.data(), Analyser::length, tr.seen) == 0)
            {
                for (auto& f : tr.fast) f = juce::jmax (-100.0f, f - 3.0f);       // nothing new (stopped): it fades
                continue;
            }
            ++done;
            take (tr, analyser.analyse (bufL.data(), bufR.data(), hp->probe.sampleRate.load()));
        }
        cursor = (cursor + visited) % n;
    }

    // one measured stretch of a track's sound (the test feeds these in too)
    void take (Track& tr, const Frame& fr)
    {
        // a frame that isn't all real numbers (it can't come from the probe, which only gets checked sound) is let
        // go of, so it can never get into the averages and stick there
        bool sane = std::isfinite (fr.energyDb) && std::isfinite (fr.width) && std::isfinite (fr.balance);
        for (auto v : fr.band) sane = sane && std::isfinite (v);
        if (! sane) return;
        tr.probeDb = fr.energyDb;
        double total = 0.0;
        for (auto b : fr.band) total += b;
        if (fr.energyDb < -75.0f || total <= 0.0)
        {
            for (auto& f : tr.fast) f = juce::jmax (-100.0f, f - 3.0f);
            return;
        }
        for (int i = 0; i < numBands; ++i)
        {
            const float rel = (float) (fr.band[i] / total);
            const float db = 10.0f * std::log10 (rel + 1.0e-9f);
            tr.fast[i] = juce::jmax (db, tr.fast[i] - 3.0f);
        }
        // its usual shape: quick at first, then steady (it doesn't jump about with every note)
        tr.frames = juce::jmin (tr.frames + 1, 1000);
        const float a = juce::jmax (0.03f, 1.0f / (float) tr.frames);
        for (int i = 0; i < numBands; ++i)
            tr.slow[i] += ((float) (fr.band[i] / total) - tr.slow[i]) * a;
        tr.width += (fr.width - tr.width) * a;
        tr.balance += (fr.balance - tr.balance) * a;
        tr.analysed = true;
    }

    // where each one goes, and moving them there smoothly (snap: straight there)
    void place (float dt, bool snap)
    {
        const float k = snap ? 1.0f : 1.0f - std::exp (-dt * 2.5f);
        for (auto& p : tracks)
        {
            auto& tr = *p;
            float fc = log2Hz (1000.0f), spread = 1.0f;
            if (tr.analysed)
            {
                float mx = 0.0f;
                for (auto v : tr.slow) mx = juce::jmax (mx, v);
                if (mx > 0.0f)
                {
                    double sw = 0.0, sm = 0.0;
                    float w[numBands];
                    tr.lo = numBands - 1; tr.hi = 0;
                    for (int i = 0; i < numBands; ++i)
                    {
                        const float rel = tr.slow[i] / mx;
                        w[i] = std::pow (rel, 1.67f);
                        sw += w[i];
                        sm += w[i] * log2Hz (bandHz[i]);
                        if (rel > 0.063f) { tr.lo = juce::jmin (tr.lo, i); tr.hi = juce::jmax (tr.hi, i); }
                    }
                    fc = (float) (sm / juce::jmax (1.0e-12, sw));
                    double v = 0.0;
                    for (int i = 0; i < numBands; ++i) v += w[i] * juce::square (log2Hz (bandHz[i]) - fc);
                    spread = (float) std::sqrt (v / juce::jmax (1.0e-12, sw));
                    if (tr.hi < tr.lo) { tr.lo = 0; tr.hi = numBands - 1; }
                }
            }
            tr.fc = fc;
            tr.spread = spread;
            // where it sounds: its pan, moved by how lopsided its sound is (a small lean, like a reverb's, doesn't move it)
            const float lean = std::copysign (juce::jmax (0.0f, std::abs (tr.balance) - 0.12f) / 0.88f, tr.balance);
            tr.x = juce::jlimit (-1.0f, 1.0f, tr.pan + lean * (1.0f - std::abs (tr.pan)) * 0.8f);
            tr.spreadX = juce::jlimit (0.0f, 1.0f, tr.width) * (1.0f - std::abs (tr.pan) * 0.85f);
            const float usual = usualDb (tr);
            tr.depth = juce::jlimit (0.03f, 0.97f, 0.08f + 0.62f * tr.wet + 0.30f * juce::jlimit (0.0f, 1.0f, (-usual - 6.0f) / 24.0f));
            if (snap || ! tr.placed)
            {
                tr.sx = tr.x;
                tr.sfc = tr.fc;
                tr.sdepth = tr.depth;
                tr.placed = true;
            }
            else
            {
                tr.sx += (tr.x - tr.sx) * k;
                tr.sfc += (tr.fc - tr.sfc) * k;
                tr.sdepth += (tr.depth - tr.sdepth) * k;
            }
        }
    }

    bool settled() const
    {
        for (auto& t : tracks)
            if (std::abs (t->sx - t->x) > 0.002f || std::abs (t->sfc - t->fc) > 0.004f || std::abs (t->sdepth - t->depth) > 0.002f || t->ring < 1.0f)
                return false;
        return true;
    }

    // how loud it usually is (dB): measured while it played, else a guess from its fader
    static float usualDb (const Track& t)            { return t.heard ? t.loud : juce::jmax (-60.0f, t.faderDb - 12.0f); }

    // its level now (playing) or its usual level (stopped), as a gain
    float gainNow (const Track& t) const
    {
        if (playing()) return gainOf (t.levelDb);
        return t.heard ? gainOf (t.loud) : 0.0f;
    }
    // its sound's shape (each octave's share of it): the newest while playing, the usual one when stopped
    void shapeNow (const Track& t, float* out) const
    {
        double tot = 0.0;
        for (int i = 0; i < numBands; ++i)
        {
            out[i] = playing() ? std::pow (10.0f, t.fast[i] / 10.0f) : t.slow[i];
            tot += out[i];
        }
        for (int i = 0; i < numBands; ++i) out[i] = tot > 0.0 ? (float) (out[i] / tot) : 0.0f;
    }

    // tracks fighting for the same spot: close in pan and depth, both strong in the same octaves
    void findClashes()
    {
        clashes.clear();
        std::vector<Track*> list;
        for (auto& t : tracks) if (t->analysed && visible (*t)) list.push_back (t.get());
        auto eff = [] (const Track& t, int i, float mx)
        {
            const float hw = 0.07f + t.spreadX * 0.5f;
            return 10.0f * std::log10 (t.slow[i] / mx + 1.0e-9f) + usualDb (t) - 7.0f * std::log10 (hw / 0.07f);
        };
        for (size_t a = 0; a < list.size(); ++a)
            for (size_t b = a + 1; b < list.size(); ++b)
            {
                auto& A = *list[a];
                auto& B = *list[b];
                const float wa = 0.07f + A.spreadX * 0.5f, wb = 0.07f + B.spreadX * 0.5f;
                const float ov = juce::jmin (A.x + wa, B.x + wb) - juce::jmax (A.x - wa, B.x - wb);
                if (ov <= 0.0f) continue;
                const float dz = std::abs (A.depth - B.depth);
                if (dz > 0.5f) continue;
                const float fx = juce::jmin (1.0f, ov / juce::jmin (2.0f * wa, 2.0f * wb));
                float mxA = 0.0f, mxB = 0.0f;
                for (int i = 0; i < numBands; ++i) { mxA = juce::jmax (mxA, A.slow[i]); mxB = juce::jmax (mxB, B.slow[i]); }
                if (mxA <= 0.0f || mxB <= 0.0f) continue;
                float sc[numBands], best = 0.0f;
                for (int i = 0; i < numBands; ++i)
                {
                    const float m = juce::jmin (eff (A, i, mxA), eff (B, i, mxB));
                    sc[i] = m < -18.0f ? 0.0f : ((m + 18.0f) / 18.0f) * fx * (1.0f - dz / 0.5f);
                    best = juce::jmax (best, sc[i]);
                }
                if (best <= 0.22f) continue;
                int lo = numBands - 1, hi = 0;
                for (int i = 0; i < numBands; ++i)
                    if (sc[i] >= best * 0.6f) { lo = juce::jmin (lo, i); hi = juce::jmax (hi, i); }
                clashes.push_back ({ &A, &B, best, lo, hi });
            }
        std::sort (clashes.begin(), clashes.end(), [] (const Clash& x, const Clash& y) { return x.score > y.score; });
    }

    bool visible (const Track& t) const
    {
        if (state.hidden.count (t.id) > 0 || state.hidden.count (t.group) > 0) return false;
        return state.solo.empty() || state.solo.count (t.group) > 0 || state.solo.count (t.id) > 0;
    }
    Track* trackOf (te::EditItemID id) const        { for (auto& t : tracks) if (t->id == id) return t.get(); return nullptr; }
    Group* groupOf (te::EditItemID id) const        { for (auto& g : groups) if (g->id == id) return g.get(); return nullptr; }
    bool playing() const                            { return forcePlaying || (view.session.hasEdit() && (view.session.transport().isPlaying() || view.session.transport().isRecording())); }
    bool forcePlaying = false;                       // (the test's pictures of it playing)
    std::map<te::EditItemID, int> pluginKinds;       // each plugin: 0 neither, 1 reverb, 2 delay

    // the selected track's tracks: the track, or every track of the selected folder
    bool isSelected (const Track& t) const          { return t.id == view.selectedTrack || (t.group == view.selectedTrack && t.group != t.id); }

private:
    Analyser analyser;
    std::vector<float> bufL, bufR;
    size_t cursor = 0;
};

//==============================================================================
// The list down the left: folders (open / close, S, eye) and their tracks, as the track list has them
class TreeList : public juce::Component, public juce::TooltipClient
{
public:
    explicit TreeList (Content& c) : owner (c)      { setRepaintsOnMouseActivity (true); }

    struct Row
    {
        enum class Kind { folder, loose, child } kind;
        Group* group = nullptr;
        Track* track = nullptr;
        juce::Rectangle<int> box, solo, eye, chevron;
        juce::Rectangle<int> meterBox;           // where its meter is drawn (known after the first paint)
        int drawnFill = -1;                      // the meter as last drawn (pixels)
        bool drawnMuted = false;                 // muted in the project, as last drawn
    };
    std::vector<Row> rows;

    // the meter: the track's level, or its folder's tracks together, in pixels of 26
    static int meterPx (const Row& r)
    {
        float sum = 0.0f;
        if (r.track != nullptr) sum = juce::square (gainOf (r.track->levelDb));
        else for (auto* t : r.group->tracks) sum += juce::square (gainOf (t->levelDb));
        const float db = sum > 1.0e-10f ? 10.0f * std::log10 (sum) : -100.0f;
        return juce::roundToInt (26.0f * juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f));
    }
    // muted in the project: the track, or every track of the folder
    static bool rowMuted (const Row& r)
    {
        if (r.track != nullptr) return r.track->muted;
        if (r.group->tracks.empty()) return false;
        for (auto* t : r.group->tracks) if (! t->muted) return false;
        return true;
    }

    // each frame: only the meters that moved (and rows whose mute changed) are drawn again, not the whole list
    void tickMeters()
    {
        for (auto& r : rows)
        {
            const bool m = rowMuted (r);
            if (m != r.drawnMuted) { r.drawnMuted = m; repaint (r.box); continue; }
            if (r.meterBox.isEmpty()) continue;
            const int px = meterPx (r);
            if (px != r.drawnFill) { r.drawnFill = px; repaint (r.meterBox); }
        }
    }

    void build()
    {
        rows.clear();
        auto& m = *owner.model;
        int y = 6;
        for (auto [g, t] : m.order)                     // row by row, as the track list has them
        {
            if (t != nullptr && g->folder)
            {
                if (owner.state.open.count (g->id) == 0) continue;      // in a closed folder
                Row c;
                c.kind = Row::Kind::child;
                c.group = g;
                c.track = t;
                c.box = { 6, y, getWidth() - 12, 26 };
                y += 26;
                rows.push_back (c);
                continue;
            }
            Row r;
            r.kind = g->folder ? Row::Kind::folder : Row::Kind::loose;
            r.group = g;
            r.track = t;
            r.box = { 6, y + 2, getWidth() - 12, 32 };
            y += 34;
            rows.push_back (r);
        }
        for (auto& r : rows)
        {
            auto b = r.box;
            r.eye = b.removeFromRight (28).withSizeKeepingCentre (26, 22);
            if (r.kind != Row::Kind::child)
                r.solo = b.removeFromRight (24).withSizeKeepingCentre (22, 20);
            r.chevron = r.kind == Row::Kind::folder ? juce::Rectangle<int> (r.box.getX(), r.box.getY(), 24, r.box.getHeight()) : juce::Rectangle<int>();
        }
        setSize (getWidth(), y + 10);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto& m = *owner.model;
        auto& st = owner.state;
        const auto mouse = getMouseXYRelative();
        const bool over = isMouseOver();
        const auto selected = owner.view.selectedTrack;
        for (auto& r : rows)
        {
            if (! g.clipRegionIntersects (r.box)) continue;      // (most frames redraw only a few meters)
            r.drawnMuted = rowMuted (r);
            const bool child = r.kind == Row::Kind::child;
            const auto id = child || r.kind == Row::Kind::loose ? (r.track != nullptr ? r.track->id : te::EditItemID()) : r.group->id;
            const bool hidden = st.hidden.count (id) > 0 || (child && st.hidden.count (r.group->id) > 0);
            const bool muted = hidden || (! st.solo.empty() && st.solo.count (r.group->id) == 0 && (r.track == nullptr || st.solo.count (r.track->id) == 0));
            const bool sel = id == selected && id.isValid();
            const bool hot = over && r.box.contains (mouse);
            auto box = r.box.toFloat();
            if (sel)      { g.setColour (selBg); g.fillRoundedRectangle (box, child ? 5.0f : 6.0f); }
            else if (hot) { g.setColour (juce::Colours::white.withAlpha (0.035f)); g.fillRoundedRectangle (box, child ? 5.0f : 6.0f); }

            if (child)
            {
                // the guide line under the folder's arrow
                g.setColour (juce::Colour (0xff34363a));
                g.fillRect (r.box.getX() + 12, r.box.getY(), 1, r.box.getHeight());
            }
            const bool silent = r.track != nullptr && r.track->muted;      // muted in the project
            const float alpha = muted || silent ? 0.45f : 1.0f;
            auto a = r.box;
            if (r.kind == Row::Kind::folder)
            {
                a.removeFromLeft (6);
                const bool open = st.open.count (r.group->id) > 0;
                Theme::icon (g, open ? Theme::Icons::down : Theme::Icons::chev, a.removeFromLeft (12).withSizeKeepingCentre (12, 12).toFloat(), Theme::dim.withMultipliedAlpha (alpha), 2.4f);
                a.removeFromLeft (7);
                static const char* folder = "M2.5 6.5a1 1 0 0 1 1-1h5.6l2 2h9.4a1 1 0 0 1 1 1v10a1 1 0 0 1-1 1h-17a1 1 0 0 1-1-1z";
                Theme::iconFill (g, folder, a.removeFromLeft (16).withSizeKeepingCentre (16, 16).toFloat(), r.group->colour.withMultipliedAlpha (alpha), 24.0f);
                a.removeFromLeft (8);
            }
            else if (r.kind == Row::Kind::loose)
            {
                a.removeFromLeft (6 + 12 + 7);
                g.setColour (r.track != nullptr ? r.track->colour.withMultipliedAlpha (alpha) : noColour);
                g.fillEllipse (a.removeFromLeft (16).withSizeKeepingCentre (9, 9).toFloat());
                a.removeFromLeft (6);
            }
            else
            {
                a.removeFromLeft (22);
                g.setColour (r.track->colour.withMultipliedAlpha (alpha));
                g.fillEllipse (a.removeFromLeft (7).withSizeKeepingCentre (7, 7).toFloat());
                a.removeFromLeft (7);
            }
            if (r.track != nullptr)
            {
                // its number, as the track list shows it
                g.setColour ((r.track->colour == noColour ? Theme::mute : r.track->colour.interpolatedWith (Theme::white, 0.25f)).withMultipliedAlpha (0.8f * alpha));
                g.setFont (Theme::mono (10.0f));
                g.drawText (juce::String (r.track->number), a.removeFromLeft (18), juce::Justification::centredLeft, false);
                a.removeFromLeft (2);
            }

            // right side: eye, S (top rows), the meter, the count
            a.setRight (r.kind == Row::Kind::child ? r.eye.getX() : r.solo.getX());
            const bool eyeShown = ! child || hot || hidden;
            if (eyeShown)
            {
                static const char* eyeOn = "M2 12s3.6-7 10-7 10 7 10 7-3.6 7-10 7S2 12 2 12zM12 15a3 3 0 1 0 0-6 3 3 0 0 0 0 6z";
                static const char* eyeOff = "M3 3l18 18M10.6 5.1A10.9 10.9 0 0 1 12 5c6.4 0 10 7 10 7a17 17 0 0 1-3.2 4.1M6.6 6.6A17.5 17.5 0 0 0 2 12s3.6 7 10 7a9.9 9.9 0 0 0 5.4-1.6";
                if (r.eye.contains (mouse) && over) { g.setColour (Theme::hover); g.fillRoundedRectangle (r.eye.toFloat(), 4.0f); }
                Theme::icon (g, hidden ? eyeOff : eyeOn, r.eye.toFloat().withSizeKeepingCentre (14.0f, 14.0f), hidden ? Theme::soft : (child ? Theme::dim : Theme::faint), 2.0f);
            }
            if (! child)
            {
                const bool soloed = st.solo.count (id) > 0;
                auto s = r.solo.toFloat();
                g.setColour (soloed ? Theme::sOn : (over && r.solo.contains (mouse) ? Theme::hi : Theme::ctl));
                g.fillRoundedRectangle (s, 4.0f);
                g.setColour (soloed ? Theme::dark : Theme::dim);
                g.setFont (Theme::font (10.5f, 700));
                g.drawText ("S", r.solo, juce::Justification::centred, false);
                a.removeFromRight (4);
            }
            // the level meter: the track's, or the folder's tracks together
            {
                const int px = meterPx (r);
                auto meter = a.removeFromRight (26).withSizeKeepingCentre (26, 4).toFloat();
                r.meterBox = meter.getSmallestIntegerContainer().expanded (1);
                if (g.clipRegionIntersects (r.meterBox)) r.drawnFill = px;
                g.setColour (juce::Colour (0xff2c2d30));
                g.fillRoundedRectangle (meter, 2.0f);
                const auto c = r.track != nullptr ? r.track->colour : r.group->colour;
                g.setColour (c.withMultipliedAlpha (alpha));
                if (px > 0) g.fillRoundedRectangle (meter.withWidth ((float) px), 2.0f);
                a.removeFromRight (8);
            }
            // muted in the project: M, as on its track
            {
                const bool projectMuted = rowMuted (r);
                if (projectMuted)
                {
                    auto tag = a.removeFromRight (16).withSizeKeepingCentre (16, 14).toFloat();
                    g.setColour (Theme::muteOn);
                    g.fillRoundedRectangle (tag, 3.0f);
                    g.setColour (Theme::dark);
                    g.setFont (Theme::font (9.5f, 700));
                    g.drawText ("M", tag, juce::Justification::centred, false);
                    a.removeFromRight (6);
                }
            }
            if (r.kind == Row::Kind::folder)
            {
                g.setColour (Theme::faint);
                g.setFont (Theme::mono (10.5f));
                const auto count = juce::String ((int) r.group->tracks.size());
                g.drawText (count, a.removeFromRight (22), juce::Justification::centredRight, false);
                a.removeFromRight (4);
            }
            const auto name = r.kind == Row::Kind::folder ? r.group->name : (r.track != nullptr ? r.track->name : juce::String());
            g.setColour ((sel ? Theme::white : child ? juce::Colour (0xffd7d9dc) : Theme::text).withMultipliedAlpha (alpha));
            g.setFont (r.kind == Row::Kind::child ? Theme::font (12.0f, sel ? 600 : 400) : Theme::font (12.5f, 600));
            g.drawText (name, a, juce::Justification::centredLeft, true);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        te::EditItemID h;
        if (auto* r = rowAt (e.getPosition()))
            h = r->track != nullptr ? r->track->id : r->group->id;
        if (h != owner.model->hover) { owner.model->hover = h; owner.redraw(); }
        repaint();
    }
    void mouseExit (const juce::MouseEvent&) override
    {
        if (owner.model->hover.isValid()) { owner.model->hover = {}; owner.redraw(); }
        repaint();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() || e.mouseWasDraggedSinceMouseDown()) return;
        auto* r = rowAt (e.getPosition());
        if (r == nullptr) return;
        auto& st = owner.state;
        const auto id = r->track != nullptr ? r->track->id : r->group->id;
        auto flip = [] (std::set<te::EditItemID>& s, te::EditItemID x) { if (s.count (x) > 0) s.erase (x); else s.insert (x); };
        if (r->eye.contains (e.getPosition()) && (r->kind != Row::Kind::child || isMouseOver()))
            flip (st.hidden, id);
        else if (r->kind != Row::Kind::child && r->solo.contains (e.getPosition()))
            flip (st.solo, r->kind == Row::Kind::folder ? r->group->id : id);
        else
        {
            if (r->kind == Row::Kind::folder)
                flip (st.open, r->group->id);
            owner.selectById (id);
        }
        owner.layoutTree();
        owner.redraw();
    }

    juce::String getTooltip() override
    {
        const auto p = getMouseXYRelative();
        if (auto* r = rowAt (p))
        {
            const auto id = r->track != nullptr ? r->track->id : r->group->id;
            if (r->eye.contains (p)) return owner.state.hidden.count (id) > 0 ? "Show on the map" : "Hide from the map";
            if (r->kind != Row::Kind::child && r->solo.contains (p)) return "Show only this on the map (more with another S)";
        }
        return {};
    }

private:
    Content& owner;
    Row* rowAt (juce::Point<int> p)
    {
        for (auto& r : rows) if (r.box.contains (p)) return &r;
        return nullptr;
    }
};

//==============================================================================
namespace
{
    // a small segmented switch (.seg): [2D | 3D], [Angled | Top]
    struct Segments : public juce::Component, public juce::SettableTooltipClient
    {
        juce::StringArray labels, tips;
        int selected = 0;
        std::function<void (int)> onPick;
        Segments (juce::StringArray l, juce::StringArray t) : labels (std::move (l)), tips (std::move (t)) { setRepaintsOnMouseActivity (true); }
        int idealWidth() const
        {
            int w = 6;
            for (auto& l : labels) w += juce::jmax (40, juce::GlyphArrangement::getStringWidthInt (Theme::font (11.0f, 700), l) + 22) + 2;
            return w;
        }
        juce::Rectangle<int> part (int i) const
        {
            int x = 3;
            for (int k = 0; k < i; ++k) x += juce::jmax (40, juce::GlyphArrangement::getStringWidthInt (Theme::font (11.0f, 700), labels[k]) + 22) + 2;
            return { x, 3, juce::jmax (40, juce::GlyphArrangement::getStringWidthInt (Theme::font (11.0f, 700), labels[i]) + 22), getHeight() - 6 };
        }
        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            g.setColour (juce::Colour (0xff1a1b1d));
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (Theme::line);
            g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);
            const auto m = getMouseXYRelative();
            for (int i = 0; i < labels.size(); ++i)
            {
                auto p = part (i);
                if (i == selected)                                 { g.setColour (selBg); g.fillRoundedRectangle (p.toFloat(), 4.0f); }
                else if (isMouseOver() && p.contains (m))          { g.setColour (Theme::hover); g.fillRoundedRectangle (p.toFloat(), 4.0f); }
                g.setColour (i == selected ? selFg : Theme::dim);
                g.setFont (Theme::font (11.0f, 700));
                g.drawText (labels[i], p, juce::Justification::centred, false);
            }
        }
        void mouseUp (const juce::MouseEvent& e) override
        {
            for (int i = 0; i < labels.size(); ++i)
                if (part (i).contains (e.getPosition()))
                {
                    if (i != selected && onPick) onPick (i);
                    return;
                }
        }
        void mouseMove (const juce::MouseEvent& e) override
        {
            for (int i = 0; i < labels.size(); ++i)
                if (part (i).contains (e.getPosition())) { setTooltip (tips[i]); return; }
        }
    };

    // the transport, top left of the map: play / stop, where the song is, and the marker it's in
    struct TransportPill : public juce::Component, public juce::SettableTooltipClient
    {
        ViewState& view;
        std::function<void()> onPlay;
        juce::String pos, marker;
        bool playing = false;
        explicit TransportPill (ViewState& v) : view (v) { setRepaintsOnMouseActivity (true); }

        bool refresh()
        {
            if (! view.session.hasEdit()) return false;
            auto& tc = view.session.transport();
            const auto t = tc.getPosition();
            auto bb = view.tempo().toBarsAndBeats (t);
            auto& sig = view.tempo().getTimeSigAt (t);
            const auto beatLen = 4.0 / juce::jmax (1, sig.denominator.get());
            const int beat = juce::jlimit (0, juce::jmax (1, (int) sig.numerator) - 1, (int) std::floor (bb.beats.inBeats() / beatLen));
            const auto secs = t.inSeconds();
            auto p = juce::String (bb.bars + 1) + "." + juce::String (beat + 1) + "   " + juce::String ((int) secs / 60) + ":" + juce::String ((int) secs % 60).paddedLeft ('0', 2);
            juce::String mk;
            const double now = view.toBeat (t);
            for (auto& m : view.session.markers())
                if (m.beat <= now + 1.0e-6) mk = m.name;
            const bool pl = tc.isPlaying() || tc.isRecording();
            if (p == pos && mk == marker && pl == playing) return false;
            pos = p; marker = mk; playing = pl;
            setTooltip (playing ? "Stop (Space)" : "Play (Space)");
            repaint();
            return true;
        }
        int idealWidth() const
        {
            return 2 + 26 + 10 + juce::GlyphArrangement::getStringWidthInt (Theme::mono (11.0f, 500), pos)
                 + (marker.isNotEmpty() ? 10 + juce::GlyphArrangement::getStringWidthInt (Theme::font (11.0f, 600), marker) : 0) + 12;
        }
        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            g.setColour (juce::Colour (0xff1a1b1d));
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (Theme::line);
            g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);
            auto a = getLocalBounds().reduced (2, 0);
            auto b = a.removeFromLeft (26).withSizeKeepingCentre (26, 24).toFloat();
            const bool hot = isMouseOver() && b.contains (getMouseXYRelative().toFloat());
            if (playing) { g.setColour (selBg); g.fillRoundedRectangle (b, 4.0f); }
            else if (hot) { g.setColour (Theme::hover); g.fillRoundedRectangle (b, 4.0f); }
            if (playing)
            {
                g.setColour (selFg);
                g.fillRoundedRectangle (juce::Rectangle<float> (9.0f, 9.0f).withCentre (b.getCentre()), 1.5f);   // stop
            }
            else
            {
                juce::Path tri;
                const auto c = b.getCentre();
                tri.addTriangle (c.x - 3.5f, c.y - 5.0f, c.x - 3.5f, c.y + 5.0f, c.x + 5.0f, c.y);
                g.setColour (Theme::soft);
                g.fillPath (tri);
            }
            a.removeFromLeft (10);
            g.setColour (Theme::soft);
            g.setFont (Theme::mono (11.0f, 500));
            const int pw = juce::GlyphArrangement::getStringWidthInt (Theme::mono (11.0f, 500), pos);
            g.drawText (pos, a.removeFromLeft (pw + 2), juce::Justification::centredLeft, false);
            if (marker.isNotEmpty())
            {
                a.removeFromLeft (8);
                g.setColour (selFg);
                g.setFont (Theme::font (11.0f, 600));
                g.drawText (marker, a, juce::Justification::centredLeft, true);
            }
        }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (e.x < 30 && onPlay) onPlay();
        }
    };
}

//==============================================================================
// The map itself: 2D (pan x frequency) or 3D (a room), every track an orb
class MapView : public juce::Component
{
public:
    explicit MapView (Content& c) : owner (c), transport (c.view)
    {
        setOpaque (true);
        addAndMakeVisible (modes);
        addAndMakeVisible (views);
        addAndMakeVisible (transport);
        addAndMakeVisible (pin);
        pin.iconSize = 14.0f;
        pin.setTooltip ("Keep this window on top");
        modes.onPick = [this] (int i) { owner.state.threeD = i == 1; syncSwitches(); repaint(); };
        views.onPick = [this] (int i) { owner.state.top = i == 1; aim (owner.state.top ? topView : angledView); syncSwitches(); };
        transport.onPlay = [this] { if (owner.onPlay) owner.onPlay(); };
        cam = camT = owner.state.top ? topView : angledView;
        syncSwitches();
    }

    DButton pin { DButton::Kind::ib, {}, Theme::Icons::pin };

    // 2D or 3D, angled or from above (straight there: the test's pictures)
    void setView (bool threeD, bool top)
    {
        owner.state.threeD = threeD;
        owner.state.top = top;
        cam = camT = top ? topView : angledView;
        syncSwitches();
        repaint();
    }

    void syncSwitches()
    {
        modes.selected = owner.state.threeD ? 1 : 0;
        views.selected = owner.state.top ? 1 : 0;
        views.setVisible (owner.state.threeD);
        modes.repaint();
        views.repaint();
        resized();
    }

    void resized() override
    {
        transport.refresh();
        transport.setBounds (12, 12, juce::jmax (120, transport.idealWidth()), 30);
        auto r = getLocalBounds().reduced (12).removeFromTop (30);
        pin.setBounds (r.removeFromRight (30));
        r.removeFromRight (8);
        modes.setBounds (r.removeFromRight (modes.idealWidth()));
        r.removeFromRight (8);
        views.setBounds (r.removeFromRight (views.idealWidth()));
    }

    // one frame: the camera moves on (3D); true while it's moving
    bool step (float dt)
    {
        if (transport.refresh())
            transport.setSize (juce::jmax (120, transport.idealWidth()), 30);
        bool moving = false;
        auto ease = [&] (float& v, float t) { const float d = t - v; if (std::abs (d) > 0.0006f) { v += d * juce::jmin (1.0f, dt * 6.0f); moving = true; } else v = t; };
        ease (cam.yaw, camT.yaw);
        ease (cam.pitch, camT.pitch);
        ease (cam.dist, camT.dist);
        return moving;
    }

    void paint (juce::Graphics& g) override
    {
        items.clear();
        hits.clear();
        labels.clear();
        drawBackground (g);
        if (owner.state.threeD) paint3D (g);
        else                    paint2D (g);
    }

    // ---- what doesn't move (the shading, bands, grid and axes; in 3D the room) is drawn once into a picture at
    //      the screen's own resolution, and drawn again only when the size, the view or the camera changes
    juce::Image bg, shade;
    struct BgKey
    {
        int w = 0, h = 0; float scale = 0.0f; bool threeD = false; float yaw = 0.0f, pitch = 0.0f, dist = 0.0f;
        bool operator== (const BgKey& o) const
        {
            return w == o.w && h == o.h && scale == o.scale && threeD == o.threeD && yaw == o.yaw && pitch == o.pitch && dist == o.dist;
        }
    } bgKey;

    void drawBackground (juce::Graphics& g)
    {
        const float scale = juce::jlimit (1.0f, 4.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
        const bool threeD = owner.state.threeD;
        BgKey k { getWidth(), getHeight(), scale, threeD, threeD ? cam.yaw : 0.0f, threeD ? cam.pitch : 0.0f, threeD ? cam.dist : 0.0f };
        if (! (k == bgKey) || ! bg.isValid())
        {
            const int pw = juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)), ph = juce::jmax (1, juce::roundToInt ((float) getHeight() * scale));
            if (k.w != bgKey.w || k.h != bgKey.h || k.scale != bgKey.scale || ! shade.isValid())
            {
                // the soft shading: only for a new size (turning the 3D room only redraws the room on top of it)
                shade = juce::Image (juce::Image::RGB, pw, ph, false);
                juce::Graphics sg (shade);
                sg.addTransform (juce::AffineTransform::scale (scale));
                const auto bounds = getLocalBounds().toFloat();
                sg.setGradientFill (juce::ColourGradient (juce::Colour (0xff212326), bounds.getCentreX(), bounds.getHeight() * 0.55f,
                                                          juce::Colour (0xff18191b), 0.0f, 0.0f, true));
                sg.fillAll();
            }
            bgKey = k;
            if (! bg.isValid() || bg.getWidth() != pw || bg.getHeight() != ph)
                bg = juce::Image (juce::Image::RGB, pw, ph, false);
            juce::Graphics ig (bg);
            ig.drawImageAt (shade, 0, 0);
            ig.addTransform (juce::AffineTransform::scale (scale));
            if (threeD) paintRoom (ig);
            else        paintGrid (ig);
        }
        g.drawImageTransformed (bg, juce::AffineTransform::scale (1.0f / scale));
    }

    // ---- the 2D chart's geometry
    struct Geo2
    {
        float W, H, X0, X1, YT, YB, PW, PH;
        float px (float pan) const     { return X0 + 24.0f + (pan + 1.0f) * 0.5f * (PW - 48.0f); }          // pan -1..1
        float y (float log2hz) const   { return YB - juce::jlimit (0.0f, 1.0f, (log2hz - log2Hz (25.0f)) / (log2Hz (16000.0f) - log2Hz (25.0f))) * PH; }
    };
    Geo2 geo2() const
    {
        Geo2 c;
        c.W = (float) getWidth(); c.H = (float) getHeight();
        c.X0 = 74.0f; c.X1 = juce::jmax (c.X0 + 200.0f, c.W - 122.0f); c.YT = 114.0f; c.YB = juce::jmax (c.YT + 120.0f, c.H - 40.0f);
        c.PW = c.X1 - c.X0; c.PH = c.YB - c.YT;
        return c;
    }

    // ---- the 3D room's projection
    static constexpr float XW = 1.3f, RY0 = -0.72f, RY1 = 0.72f;
    struct Pt { juce::Point<float> p; float z, s; };
    struct Proj3
    {
        float F, cx, cy, cyw, syw, cp, sp, dist;
        Pt operator() (float x, float y, float z) const
        {
            const float x1 = x * cyw - z * syw, z1 = x * syw + z * cyw;
            const float y1 = y * cp + z1 * sp, z2 = z1 * cp - y * sp;
            const float zc = juce::jmax (0.5f, z2 + dist), s = F / zc;
            return Pt { { cx + x1 * s, cy - y1 * s }, zc, s };
        }
    };
    Proj3 proj3() const
    {
        const float W = (float) getWidth(), H = (float) getHeight();
        return { 1000.0f * juce::jmin (W / 1018.0f, H / 679.0f), W * 0.5f - 12.0f, H * 0.48f,
                 std::cos (cam.yaw), std::sin (cam.yaw), std::cos (cam.pitch), std::sin (cam.pitch), cam.dist };
    }
    static float FY (float log2hz) { return -0.72f + 1.44f * juce::jlimit (-0.1f, 1.1f, (log2hz - log2Hz (40.0f)) / (log2Hz (12000.0f) - log2Hz (40.0f))); }

    // ---- mouse
    void mouseMove (const juce::MouseEvent& e) override     { setHover (hitAt (e.position)); }
    void mouseExit (const juce::MouseEvent&) override       { setHover ({}); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        dragStart = e.position;
        dragCam = camT;
        dragging = false;
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! owner.state.threeD) return;
        const auto d = e.position - dragStart;
        if (! dragging && d.getDistanceFromOrigin() > 5.0f) { dragging = true; setMouseCursor (juce::MouseCursor::DraggingHandCursor); }
        if (dragging)
        {
            camT.yaw = juce::jlimit (-0.9f, 0.9f, dragCam.yaw - d.x * 0.004f);
            camT.pitch = juce::jlimit (0.0f, 1.4f, dragCam.pitch + d.y * 0.003f);
            cam.yaw = camT.yaw;
            cam.pitch = camT.pitch;
            repaint();
        }
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (dragging) { dragging = false; setMouseCursor (juce::MouseCursor::NormalCursor); return; }
        if (e.mods.isPopupMenu()) return;
        if (auto id = hitAt (e.position); id.isValid())
            owner.selectById (id);
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (owner.state.threeD && ! hitAt (e.position).isValid())
            aim (owner.state.top ? topView : angledView);
    }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        if (! owner.state.threeD) return;
        camT.dist = juce::jlimit (4.0f, 7.0f, camT.dist * (w.deltaY < 0 ? 1.06f : 0.943f));
        repaint();
    }

    // where the map draws each track (the test reads it)
    struct Item
    {
        Track* t = nullptr;
        juce::Point<float> c, wa, wb;     // centre; its stereo width from wa to wb
        float key = 0.0f;                 // far first
        float size = 0.0f, haze = 1.0f;
    };
    std::vector<Item> items;

private:
    Content& owner;
    Segments modes { { "2D", "3D" }, { "Pan x frequency, with the stereo and frequency balance", "Pan, frequency and depth in a room" } };
    Segments views { { "Angled", "Top" }, { "Angled view (drag to turn, wheel to zoom)", "From above: pan x depth" } };
    TransportPill transport;

    struct Cam { float yaw, pitch, dist; };
    static constexpr Cam angledView { 0.32f, 0.36f, 4.9f }, topView { 0.0f, 1.4f, 4.4f };
    Cam cam, camT, dragCam;
    juce::Point<float> dragStart;
    bool dragging = false;

    struct Hit { te::EditItemID id; juce::Point<float> p; float r, z; };
    std::vector<Hit> hits;
    struct Label { juce::Rectangle<float> box; juce::String text; juce::Colour colour; bool bold; };
    std::vector<Label> labels;

    std::map<std::pair<juce::uint32, int>, juce::Image> orbCache;
    std::map<te::EditItemID, int> lastSpot;          // where each name went last frame (0-7; -1 none)

    void aim (Cam c)                                 { camT = c; repaint(); }

    void setHover (te::EditItemID id)
    {
        if (id == owner.model->hover) return;
        owner.model->hover = id;
        setMouseCursor (id.isValid() ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
        owner.tree->repaint();
    }

    te::EditItemID hitAt (juce::Point<float> p) const
    {
        te::EditItemID best;
        float bd = 1.0e9f;
        for (auto& h : hits)
        {
            const float d = h.p.getDistanceFrom (p);
            if (d <= h.r && d * 0.5f + h.z < bd) { bd = d * 0.5f + h.z; best = h.id; }
        }
        return best;
    }

    // ---- pictures kept and reused: a shaded orb (lit from the top left, a soft shadow below) and a glow
    juce::Image orb (juce::Colour c, int d)
    {
        const auto key = std::make_pair (c.getARGB(), d);
        if (auto it = orbCache.find (key); it != orbCache.end()) return it->second;
        if (orbCache.size() > 600) orbCache.clear();
        const int pad = 6, sc = 2, side = (d + pad * 2) * sc;
        juce::Image img (juce::Image::ARGB, side, side, true);
        {
            juce::Graphics ig (img);
            ig.addTransform (juce::AffineTransform::scale ((float) sc));
            const float o = (float) pad, dd = (float) d;
            // shadow
            juce::ColourGradient sh (juce::Colours::black.withAlpha (0.45f), o + dd * 0.5f, o + dd * 0.5f + 2.0f,
                                     juce::Colours::black.withAlpha (0.0f), o + dd * 0.5f + dd * 0.5f + 5.0f, o + dd * 0.5f + 2.0f, true);
            ig.setGradientFill (sh);
            ig.fillEllipse (o - 5.0f, o - 3.0f, dd + 10.0f, dd + 10.0f);
            // the ball
            juce::ColourGradient ball (c.interpolatedWith (juce::Colours::white, 0.55f), o + dd * 0.35f, o + dd * 0.30f,
                                       c.interpolatedWith (juce::Colours::black, 0.45f), o + dd * 0.35f + dd * 0.955f, o + dd * 0.30f, true);
            ball.addColour (0.42, c);
            ig.setGradientFill (ball);
            ig.fillEllipse (o, o, dd, dd);
        }
        orbCache[key] = img;
        return img;
    }

    // an orb is drawn from one of a few sizes of picture (the next one up, shrunk a little): a handful of
    // pictures per colour, not one for every size a pumping orb passes through
    static int orbBucket (float size)
    {
        for (int d : { 12, 16, 22, 30, 40, 54, 72, 96 })
            if ((float) d >= size) return d;
        return 96;
    }

    // names: each drawn once (with its shadow) into a small picture at the screen's resolution, then only placed
    std::map<std::tuple<juce::String, bool, juce::uint32, int>, juce::Image> labelCache;
    std::map<std::pair<juce::String, bool>, float> widthCache;

    float textWidth (const juce::String& text, bool bold)
    {
        const auto key = std::make_pair (text, bold);
        if (auto it = widthCache.find (key); it != widthCache.end()) return it->second;
        if (widthCache.size() > 2000) widthCache.clear();
        const float w = (float) juce::GlyphArrangement::getStringWidthInt (Theme::font (bold ? 11.5f : 11.0f, bold ? 600 : 500), text) + 4.0f;
        widthCache[key] = w;
        return w;
    }

    void drawLabel (juce::Graphics& g, const juce::Rectangle<float>& box, const juce::String& text, juce::Colour colour, bool bold, float scale)
    {
        const auto key = std::make_tuple (text, bold, colour.getARGB(), juce::roundToInt (scale * 100.0f));
        auto it = labelCache.find (key);
        if (it == labelCache.end())
        {
            if (labelCache.size() > 400) labelCache.clear();
            const float w = box.getWidth(), h = box.getHeight();
            juce::Image img (juce::Image::ARGB, juce::jmax (1, (int) std::ceil (w * scale)), juce::jmax (1, (int) std::ceil ((h + 1.0f) * scale)), true);
            {
                juce::Graphics ig (img);
                ig.addTransform (juce::AffineTransform::scale (scale));
                ig.setFont (Theme::font (bold ? 11.5f : 11.0f, bold ? 600 : 500));
                ig.setColour (juce::Colour (0xd00b0c0d));
                ig.drawText (text, juce::Rectangle<float> (0.0f, 1.0f, w, h), juce::Justification::centredLeft, false);
                ig.setColour (colour);
                ig.drawText (text, juce::Rectangle<float> (0.0f, 0.0f, w, h), juce::Justification::centredLeft, false);
            }
            it = labelCache.emplace (key, img).first;
        }
        // on whole screen pixels, so the picture lands 1:1
        const float x = std::round (box.getX() * scale) / scale, y = std::round (box.getY() * scale) / scale;
        g.drawImageTransformed (it->second, juce::AffineTransform::scale (1.0f / scale).translated (x, y));
    }

    // a glow: a soft halo, pre-drawn at a few sizes (10% apart, in screen pixels) and copied pixel for pixel,
    // which is far quicker than scaling a picture for every orb in every frame
    std::map<std::pair<juce::uint32, int>, juce::Image> glowCache;

    void drawGlow (juce::Graphics& g, juce::Colour c, juce::Point<float> centre, float diameter, float alpha, float scale)
    {
        if (alpha <= 0.01f || diameter < 2.0f) return;
        int d = 24;
        while ((float) d < diameter * scale && d < 1200) d = juce::roundToInt ((float) d * 1.1f) + 1;
        const auto key = std::make_pair (c.getARGB(), d);
        auto it = glowCache.find (key);
        if (it == glowCache.end())
        {
            if (glowCache.size() > 240) glowCache.clear();
            juce::Image img (juce::Image::ARGB, d, d, true);
            {
                juce::Graphics ig (img);
                const float r = (float) d * 0.5f;
                juce::ColourGradient gr (c.withAlpha (0.62f), r, r, c.withAlpha (0.0f), (float) d, r, true);
                gr.addColour (0.45, c.withAlpha (0.2f));
                ig.setGradientFill (gr);
                ig.fillEllipse (0.0f, 0.0f, (float) d, (float) d);
            }
            it = glowCache.emplace (key, img).first;
        }
        const float x = std::round (centre.x * scale - (float) d * 0.5f), y = std::round (centre.y * scale - (float) d * 0.5f);
        g.setOpacity (juce::jlimit (0.0f, 1.0f, alpha));
        g.drawImageTransformed (it->second, juce::AffineTransform::translation (x, y).scaled (1.0f / scale));
        g.setOpacity (1.0f);
    }

    void drawImageCentred (juce::Graphics& g, const juce::Image& img, juce::Point<float> c, float w, float alpha)
    {
        g.setOpacity (juce::jlimit (0.0f, 1.0f, alpha));
        g.drawImage (img, juce::Rectangle<float> (w, w).withCentre (c), juce::RectanglePlacement::stretchToFit);
        g.setOpacity (1.0f);
    }

    // how big a track's orb is: how loud it plays (live while playing, else how loud it usually is)
    float orbSize (const Track& t, bool playing) const
    {
        // its usual level sets the size; while playing it pumps with the live level (and shrinks when it goes quiet)
        const float usual = Model::usualDb (t);
        float db = usual;
        if (playing)
            db = t.showDb < -60.0f ? t.showDb : juce::jmax (t.showDb, usual - 9.0f);
        const float v = juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f);
        return 10.0f + 46.0f * std::pow (v, 1.5f);
    }

    //==========================================================================
    void paintGrid (juce::Graphics& g)
    {
        const auto geo = geo2();
        const float X0 = geo.X0, X1 = geo.X1, YT = geo.YT, YB = geo.YB, PW = geo.PW, PH = geo.PH;
        auto PX = [&] (float pan) { return geo.px (pan); };
        auto Y2 = [&] (float log2hz) { return geo.y (log2hz); };
        // bands, named, every other one shaded
        const struct { const char* name; float a, b; } bands[] = { { "SUB", 25, 60 }, { "BASS", 60, 250 }, { "LOW MID", 250, 500 }, { "MID", 500, 2000 },
                                                                     { "HIGH MID", 2000, 4000 }, { "PRESENCE", 4000, 6000 }, { "AIR", 6000, 16000 } };
        for (int i = 0; i < 7; ++i)
        {
            const float ya = Y2 (log2Hz (bands[i].a)), yb = Y2 (log2Hz (bands[i].b));
            if (i % 2 == 0) { g.setColour (juce::Colours::white.withAlpha (0.022f)); g.fillRect (X0, yb, PW, ya - yb); }
            if (ya - yb > 16.0f)
            {
                g.setColour (juce::Colour (0xff74787e));
                g.setFont (Theme::font (9.5f, 700).withExtraKerningFactor (0.14f));
                g.drawText (bands[i].name, juce::Rectangle<float> (X0 + 8.0f, (ya + yb) * 0.5f - 6.0f, 120.0f, 12.0f), juce::Justification::centredLeft, false);
            }
        }
        // grid: frequencies across, pans down, the centre a little stronger
        g.setColour (juce::Colour (0xff2a2c30));
        for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
            dashedH (g, X0, X1, Y2 (log2Hz (f)));
        for (float v : { -1.0f, -0.75f, -0.5f, -0.25f, 0.25f, 0.5f, 0.75f, 1.0f })
            dashedV (g, PX (v), YT, YB);
        g.setColour (juce::Colour (0xff3e4044));
        g.fillRect (PX (0.0f) - 0.5f, YT, 1.0f, PH);
        g.setColour (juce::Colour (0xff36383c));
        g.drawRect (juce::Rectangle<float> (X0, YT, PW, PH), 1.0f);
        // axis labels
        g.setColour (Theme::faint);
        g.setFont (Theme::mono (10.0f));
        for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
            g.drawText (f >= 1000.0f ? juce::String ((int) (f / 1000.0f)) + "k" : juce::String ((int) f),
                        juce::Rectangle<float> (X0 - 68.0f, Y2 (log2Hz (f)) - 6.0f, 60.0f, 12.0f), juce::Justification::centredRight, false);
        g.drawText ("Hz", juce::Rectangle<float> (X0 - 68.0f, YT - 16.0f, 60.0f, 12.0f), juce::Justification::centredRight, false);
        for (auto [v, t] : { std::pair<float, const char*> { -1.0f, "L100" }, { -0.5f, "L50" }, { 0.0f, "C" }, { 0.5f, "R50" }, { 1.0f, "R100" } })
            g.drawText (t, juce::Rectangle<float> (PX (v) - 30.0f, YB + 8.0f, 60.0f, 12.0f), juce::Justification::centred, false);

    }

    void paint2D (juce::Graphics& g)
    {
        auto& m = *owner.model;
        const auto geo = geo2();
        const float W = geo.W, X0 = geo.X0, X1 = geo.X1, YT = geo.YT, PW = geo.PW, PH = geo.PH;
        auto PX = [&] (float pan) { return geo.px (pan); };
        auto Y2 = [&] (float log2hz) { return geo.y (log2hz); };
        const bool playing = m.playing();
        std::vector<Track*> shown;
        for (auto& t : m.tracks) if (m.visible (*t)) shown.push_back (t.get());

        // ---- the stereo strip (top) and each octave's level (right), coloured by folder (or track)
        {
            const float SH = 46.0f, SB = YT - 12.0f;
            constexpr int NB = 17;
            const float bw = (PW - 48.0f) / NB;
            std::vector<std::map<juce::uint32, float>> bins (NB);
            std::vector<std::map<juce::uint32, float>> oct (numBands);
            std::vector<juce::Colour> order;                      // the folders' (tracks') colours, in the list's order
            auto colourOf = [&] (const Track& t) { auto* gr = m.groupOf (t.group); return gr != nullptr && gr->folder ? gr->colour : t.colour; };
            for (auto& gr : m.groups)
            {
                const auto c = gr->folder ? gr->colour : (gr->tracks.empty() ? noColour : gr->tracks.front()->colour);
                if (std::find (order.begin(), order.end(), c) == order.end()) order.push_back (c);
            }
            double eL = 0.0, eR = 0.0;
            int crowd[numBands] {};
            int heardCount = 0;
            for (auto* t : shown)
            {
                const float a = m.gainNow (*t), e = a * a;
                if (e < 1.0e-9f) continue;
                ++heardCount;
                const auto c = colourOf (*t).getARGB();
                const float half = 0.06f + t->spreadX * 0.53f;
                std::vector<int> in;
                for (int b = 0; b < NB; ++b)
                {
                    const float c0 = -1.0f + b * 2.0f / NB, c1 = c0 + 2.0f / NB;
                    if (c1 > t->sx - half && c0 < t->sx + half) in.push_back (b);
                }
                for (int b : in) bins[(size_t) b][c] += e / (float) in.size();
                eL += e * (1.0f - t->sx) * 0.5f;
                eR += e * (1.0f + t->sx) * 0.5f;
                float shape[numBands];
                m.shapeNow (*t, shape);
                for (int i = 0; i < numBands; ++i)
                {
                    oct[(size_t) i][c] += e * shape[i];
                    if (20.0f * std::log10 (a) + 10.0f * std::log10 (shape[i] + 1.0e-9f) > -24.0f) ++crowd[i];
                }
            }
            auto toFill = [] (double e) { return e > 1.0e-10 ? juce::jlimit (0.0, 1.0, (10.0 * std::log10 (e) + 40.0) / 40.0) : 0.0; };
            for (int b = 0; b < NB; ++b)
            {
                double tot = 0.0;
                for (auto& [c, e] : bins[(size_t) b]) tot += e;
                const float ht = (float) toFill (tot) * SH;
                float y = SB;
                for (auto c : order)
                {
                    auto it = bins[(size_t) b].find (c.getARGB());
                    if (it == bins[(size_t) b].end() || it->second < tot * 0.01) continue;
                    const float h = ht * (float) (it->second / tot);
                    g.setColour (c.withAlpha (0.85f));
                    g.fillRoundedRectangle (X0 + 24.0f + b * bw + 1.5f, y - h, bw - 3.0f, juce::jmax (0.5f, h - 1.0f), 2.0f);
                    y -= h;
                }
            }
            g.setColour (Theme::line);
            g.fillRect (X0, YT - 12.0f, PW, 1.0f);
            const float MX0 = X1 + 18.0f, MW = W - 14.0f - MX0;
            int maxN = 0;
            for (int n : crowd) maxN = juce::jmax (maxN, n);
            const int need = juce::jmax (4, (int) std::ceil (0.35 * heardCount));
            for (int i = 0; i < numBands; ++i)
            {
                double tot = 0.0;
                for (auto& [c, e] : oct[(size_t) i]) tot += e;
                const float wt = (float) toFill (tot) * MW, yc = Y2 (log2Hz (bandHz[i]));
                float x = MX0;
                for (auto c : order)
                {
                    auto it = oct[(size_t) i].find (c.getARGB());
                    if (it == oct[(size_t) i].end() || it->second < tot * 0.01) continue;
                    const float w = wt * (float) (it->second / tot);
                    if (w < 2.5f) { x += w; continue; }      // too little to read: no sliver
                    g.setColour (c.withAlpha (0.85f));
                    g.fillRoundedRectangle (x, yc - 6.0f, juce::jmax (0.5f, w - 1.0f), 12.0f, 2.0f);
                    x += w;
                }
                if (crowd[i] >= need && crowd[i] >= maxN - 1)
                {
                    g.setColour (orange);
                    g.fillEllipse (MX0 + wt + 4.0f, yc - 3.0f, 6.0f, 6.0f);
                }
            }
            g.setFont (Theme::font (9.5f, 700).withExtraKerningFactor (0.14f));
            g.setColour (Theme::faint);
            g.drawText ("STEREO", juce::Rectangle<float> (0.0f, SB - SH * 0.5f - 6.0f, 62.0f, 12.0f), juce::Justification::centredRight, false);
            g.drawText ("FREQ", juce::Rectangle<float> (MX0, YT - 18.0f, 60.0f, 12.0f), juce::Justification::centredLeft, false);
            if (eL + eR > 1.0e-9)
            {
                g.setColour (Theme::soft);
                g.setFont (Theme::mono (10.5f));
                g.drawText ("L " + juce::String (juce::roundToInt (eL / (eL + eR) * 100.0)) + dot + "R " + juce::String (juce::roundToInt (eR / (eL + eR) * 100.0)),
                            juce::Rectangle<float> (MX0, SB - SH * 0.5f - 6.0f, W - MX0, 12.0f), juce::Justification::centredLeft, false);
            }
        }

        // ---- the selected track's own sound, drawn around it (width = how much of each octave it has)
        if (auto* sel = m.trackOf (owner.view.selectedTrack); sel != nullptr && m.visible (*sel) && sel->analysed)
        {
            float shape[numBands];
            m.shapeNow (*sel, shape);
            float mx = 0.0f;
            for (auto v : shape) mx = juce::jmax (mx, v);
            const float x = PX (sel->sx);
            const float g0 = playing ? juce::jlimit (0.15f, 1.2f, sel->amp * 1.2f) : 1.0f;
            // only the octaves it really has (within 30 dB of its loudest), closing half an octave past each end
            int i0 = numBands, i1 = -1;
            for (int i = 0; i < numBands; ++i)
                if (mx > 0.0f && shape[i] / mx > 0.001f) { i0 = juce::jmin (i0, i); i1 = i; }
            if (i1 < 0) i0 = i1 = 0;
            juce::Path p;
            std::vector<juce::Point<float>> side;
            side.push_back ({ 0.0f, Y2 (log2Hz (bandHz[i0]) - 0.6f) });
            for (int i = i0; i <= i1; ++i)
                side.push_back ({ 2.0f + 44.0f * g0 * std::sqrt (mx > 0.0f ? shape[i] / mx : 0.0f), Y2 (log2Hz (bandHz[i])) });
            side.push_back ({ 0.0f, Y2 (log2Hz (bandHz[i1]) + 0.6f) });
            p.startNewSubPath (x + side[0].x, side[0].y);
            for (size_t i = 1; i < side.size(); ++i) p.lineTo (x + side[i].x, side[i].y);
            for (size_t i = side.size(); i-- > 0;) p.lineTo (x - side[i].x, side[i].y);
            p.closeSubPath();
            g.setColour (sel->colour.withAlpha (0.14f));
            g.fillPath (p);
            g.setColour (sel->colour.withAlpha (0.55f));
            g.strokePath (p, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved));
        }

        // ---- the orbs
        for (auto* t : shown)
        {
            Item it;
            it.t = t;
            it.c = { PX (t->sx), Y2 (t->sfc) };
            it.key = t->sdepth;
            it.size = orbSize (*t, playing);
            it.haze = (1.0f - 0.42f * t->sdepth) * (t->muted ? 0.3f : 1.0f);
            const float half = t->spreadX * 0.5f;
            it.wa = { PX (juce::jmax (-1.0f, t->sx - half)), it.c.y };
            it.wb = { PX (juce::jmin (1.0f, t->sx + half)), it.c.y };
            items.push_back (it);
        }
        spreadUnheard (X0 + 12.0f, X1 - 12.0f);
        drawItems (g, playing, true, juce::Rectangle<float> (X0 + 2.0f, YT + 2.0f, PW - 4.0f, PH - 4.0f));
    }

    // tracks not heard yet sit on the middle line at their pans: side by side, not on top of each other
    void spreadUnheard (float left, float right)
    {
        std::vector<Item*> unheard;
        for (auto& it : items) if (! it.t->analysed) unheard.push_back (&it);
        std::sort (unheard.begin(), unheard.end(), [] (const Item* a, const Item* b) { return a->c.x < b->c.x; });
        const float gap = 22.0f;
        for (size_t i = 0; i < unheard.size();)
        {
            size_t j = i + 1;                               // a run of rings closer than the gap (and on the same line)
            while (j < unheard.size() && unheard[j]->c.x - unheard[j - 1]->c.x < gap && std::abs (unheard[j]->c.y - unheard[i]->c.y) < gap) ++j;
            const float mid = (unheard[i]->c.x + unheard[j - 1]->c.x) * 0.5f, n = (float) (j - i);
            for (size_t k = i; k < j; ++k)
                unheard[k]->c.x = juce::jlimit (left, right, mid + ((float) (k - i) - (n - 1.0f) * 0.5f) * gap);
            i = j;
        }
    }

    static void dashedH (juce::Graphics& g, float x0, float x1, float y)
    {
        for (float x = x0; x < x1; x += 7.0f) g.fillRect (x, y - 0.5f, juce::jmin (2.0f, x1 - x), 1.0f);
    }
    static void dashedV (juce::Graphics& g, float x, float y0, float y1)
    {
        for (float y = y0; y < y1; y += 7.0f) g.fillRect (x - 0.5f, y, 1.0f, juce::jmin (2.0f, y1 - y));
    }

    //==========================================================================
    void paintRoom (juce::Graphics& g)
    {
        const auto P = proj3();
        const float Y0 = RY0, Y1 = RY1;
        auto line = [&] (Pt a, Pt b) { g.drawLine (a.p.x, a.p.y, b.p.x, b.p.y, 1.0f); };

        Pt fl[4] = { P (-XW, Y0, -1), P (XW, Y0, -1), P (XW, Y0, 1), P (-XW, Y0, 1) };
        juce::Path floor;
        floor.startNewSubPath (fl[0].p);
        for (int i = 1; i < 4; ++i) floor.lineTo (fl[i].p);
        floor.closeSubPath();
        g.setColour (juce::Colour (0xff1f2124));
        g.fillPath (floor);
        g.setColour (juce::Colour (0xff2a2c30));
        for (float v : { -0.5f, 0.5f }) line (P (v * XW, Y0, -1), P (v * XW, Y0, 1));
        line (P (-XW, Y0, 0), P (XW, Y0, 0));
        for (float f : { 100.0f, 1000.0f, 10000.0f }) line (P (-XW, FY (log2Hz (f)), 1), P (XW, FY (log2Hz (f)), 1));
        g.setColour (juce::Colour (0xff36383c));
        for (int i = 0; i < 4; ++i) line (fl[i], fl[(i + 1) % 4]);
        line (P (-XW, Y1, 1), P (XW, Y1, 1));
        line (P (-XW, Y0, 1), P (-XW, Y1, 1));
        line (P (XW, Y0, 1), P (XW, Y1, 1));
        g.setColour (juce::Colour (0xff3e4146));
        line (P (0, Y0, -1), P (0, Y0, 1));

        g.setColour (Theme::faint);
        g.setFont (Theme::mono (10.0f));
        auto label = [&] (Pt p, const juce::String& t, juce::Justification j)
        {
            auto r = juce::Rectangle<float> (60.0f, 12.0f).withCentre (p.p);
            if (j == juce::Justification::centredRight) r = r.withRightX (p.p.x);
            if (j == juce::Justification::centredLeft)  r = r.withX (p.p.x);
            g.drawText (t, r, j, false);
        };
        label (P (-0.85f * XW, Y0, -1.12f), "L", juce::Justification::centred);
        label (P (0.0f, Y0, -1.12f), "C", juce::Justification::centred);
        label (P (0.85f * XW, Y0, -1.12f), "R", juce::Justification::centred);
        label (P (-XW - 0.05f, FY (log2Hz (100.0f)), 1), "100 Hz", juce::Justification::centredRight);
        label (P (-XW - 0.05f, FY (log2Hz (1000.0f)), 1), "1k", juce::Justification::centredRight);
        label (P (-XW - 0.05f, FY (log2Hz (10000.0f)), 1), "10k", juce::Justification::centredRight);
        if (cam.pitch > 0.12f)
        {
            label (P (XW + 0.08f, Y0, -0.85f), "Front", juce::Justification::centredLeft);
            label (P (XW + 0.08f, Y0, 0.85f), "Back", juce::Justification::centredLeft);
        }

    }

    void paint3D (juce::Graphics& g)
    {
        auto& m = *owner.model;
        const auto P = proj3();
        const float Y0 = RY0;

        const bool playing = m.playing();
        for (auto& tp : m.tracks)
        {
            auto& t = *tp;
            if (! m.visible (t)) continue;
            const float x = t.sx * 0.85f * XW, y = FY (t.sfc), z = -0.9f + 1.8f * t.sdepth;
            const auto c = P (x, y, z);
            Item it;
            it.t = &t;
            it.c = c.p;
            it.key = c.z;
            it.size = orbSize (t, playing) * juce::jlimit (0.7f, 1.35f, c.s / 210.0f);
            it.haze = t.muted ? 0.3f : 1.0f;
            const float half = t.spreadX * 0.5f * 0.85f * XW;
            it.wa = P (juce::jmax (-0.85f * XW, x - half), y, z).p;
            it.wb = P (juce::jmin (0.85f * XW, x + half), y, z).p;
            items.push_back (it);
            if (m.isSelected (t) && t.id == owner.view.selectedTrack)
            {
                const auto f = P (x, Y0, z);
                g.setColour (Theme::soft.withAlpha (0.45f));
                juce::Path d, dashed;
                d.startNewSubPath (c.p);
                d.lineTo (f.p);
                const float dash[] = { 2.0f, 3.0f };
                juce::PathStrokeType (1.0f).createDashedStroke (dashed, d, dash, 2);
                g.fillPath (dashed);
                g.drawLine (f.p.x - 6.0f, f.p.y, f.p.x + 6.0f, f.p.y, 1.0f);
            }
        }
        spreadUnheard (16.0f, (float) getWidth() - 16.0f);
        drawItems (g, playing, false, getLocalBounds().toFloat().reduced (4.0f).withTrimmedTop (44.0f));
    }

    //==========================================================================
    // the orbs (far ones first), their hit rings and glows, the lines to the ones the selected track fights with,
    // then every track's name where there's room for it
    void drawItems (juce::Graphics& g, bool playing, bool twoD, juce::Rectangle<float> labelArea)
    {
        auto& m = *owner.model;
        const float scale = juce::jlimit (1.0f, 4.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
        std::sort (items.begin(), items.end(), [] (const Item& a, const Item& b) { return a.key > b.key; });
        const auto selected = owner.view.selectedTrack;
        auto* selTrack = m.trackOf (selected);

        // who the selected track (or folder) fights with
        std::set<Track*> fights;
        for (auto& c : m.clashes)
        {
            const bool a = m.isSelected (*c.a), b = m.isSelected (*c.b);
            if (a == b) continue;
            fights.insert (a ? c.b : c.a);
        }

        for (auto& it : items)
        {
            auto& t = *it.t;
            const bool hover = t.id == m.hover || t.group == m.hover;
            const bool sel = m.isSelected (t);
            // a solid orb once it has been heard; before that (or silent while playing) just a ring where it is
            const bool live = t.analysed && (! playing || t.showDb > -60.0f);
            float size = it.size;
            if (twoD && it.wb.x - it.wa.x > 6.0f)
            {
                // its stereo width: a soft bar under it
                juce::Path bar;
                bar.startNewSubPath (it.wa);
                bar.lineTo (it.wb);
                g.setColour (t.colour.withAlpha (0.18f * it.haze));
                g.strokePath (bar, juce::PathStrokeType (10.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            else if (! twoD && it.wa.getDistanceFrom (it.wb) > 6.0f)
            {
                juce::Path bar;
                bar.startNewSubPath (it.wa);
                bar.lineTo (it.wb);
                g.setColour (t.colour.withAlpha (0.18f));
                g.strokePath (bar, juce::PathStrokeType (10.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            if (playing && live && t.amp * it.haze > 0.04f)
            {
                drawGlow (g, t.colour, it.c, size * 2.8f, 0.95f * t.amp * it.haze, scale);
                if (t.ring < 1.0f)
                {
                    const float rs = size * (1.15f + 1.9f * t.ring);
                    g.setColour (t.colour.withAlpha (0.9f * std::pow (1.0f - t.ring, 1.3f) * it.haze));
                    g.drawEllipse (juce::Rectangle<float> (rs, rs).withCentre (it.c), 2.6f - 1.6f * t.ring);
                }
            }
            if (live)
            {
                const int d = orbBucket (size);
                const auto img = orb (t.colour, d);
                const float scale = size / (float) d;
                const float side = (float) (d + 12) * scale;
                drawImageCentred (g, img, it.c, side, it.haze);
            }
            else if (! t.analysed)
            {
                // not heard yet (it hasn't played since the project opened): a dashed ring, its height unknown
                size = 15.0f;
                juce::Path ring, dashed;
                ring.addEllipse (juce::Rectangle<float> (size, size).withCentre (it.c));
                const float dash[] = { 2.5f, 2.5f };
                juce::PathStrokeType (1.6f).createDashedStroke (dashed, ring, dash, 2);
                g.setColour (t.colour.withAlpha (0.75f * it.haze));
                g.fillPath (dashed);
            }
            else
            {
                size = it.size * 0.6f;
                g.setColour (t.colour.withAlpha (0.5f * it.haze));
                g.drawEllipse (juce::Rectangle<float> (size, size).withCentre (it.c), 2.0f);
            }
            // its outline: white when selected, orange when it fights with the selected one
            auto ringBox = juce::Rectangle<float> (size, size).withCentre (it.c);
            if (sel)                       { g.setColour (Theme::white); g.drawEllipse (ringBox.expanded (1.5f), 2.5f); }
            else if (fights.count (&t))    { g.setColour (orange); g.drawEllipse (ringBox.expanded (1.5f), 2.5f); }
            else if (hover)                { g.setColour (Theme::text); g.drawEllipse (ringBox.expanded (1.0f), 2.0f); }
            hits.push_back ({ t.id, it.c, juce::jmax (12.0f, size * 0.55f), it.key * 0.001f });
        }

        // lines from the selected track to the ones it fights with
        if (selTrack != nullptr)
            for (auto& it : items)
                if (it.t == selTrack)
                    for (auto& o : items)
                        if (fights.count (o.t))
                        {
                            g.setColour (orange.withAlpha (0.75f));
                            juce::Path d, dashed;
                            d.startNewSubPath (it.c);
                            d.lineTo (o.c);
                            const float dash[] = { 4.0f, 3.0f };
                            juce::PathStrokeType (1.2f).createDashedStroke (dashed, d, dash, 2);
                            g.fillPath (dashed);
                        }

        // names: the selected and hovered first, then the rest; each where it doesn't cover another name
        std::vector<const Item*> order;
        for (auto& it : items) order.push_back (&it);
        auto rank = [&] (const Item* i) { return m.isSelected (*i->t) && i->t->id == selected ? 0 : (i->t->id == m.hover ? 1 : (fights.count (i->t) ? 2 : 3)); };
        std::stable_sort (order.begin(), order.end(), [&] (const Item* a, const Item* b) { return rank (a) < rank (b); });
        std::vector<juce::Rectangle<float>> placed;
        for (auto& it : items) placed.push_back (juce::Rectangle<float> (it.size * 0.7f, it.size * 0.7f).withCentre (it.c));    // (the orbs themselves)
        for (auto* ip : order)
        {
            auto& t = *ip->t;
            const bool strong = rank (ip) <= 1;
            const float w = textWidth (t.name, strong), h = 14.0f;
            const float r = ip->size * 0.5f + 5.0f;
            const juce::Point<float> c = ip->c;
            const juce::Rectangle<float> tries[] = {
                { c.x + r, c.y - h * 0.5f, w, h }, { c.x - r - w, c.y - h * 0.5f, w, h },
                { c.x - w * 0.5f, c.y - r - h, w, h }, { c.x - w * 0.5f, c.y + r, w, h },
                { c.x + r * 0.7f, c.y - r * 0.7f - h, w, h }, { c.x + r * 0.7f, c.y + r * 0.7f, w, h },
                { c.x - r * 0.7f - w, c.y - r * 0.7f - h, w, h }, { c.x - r * 0.7f - w, c.y + r * 0.7f, w, h } };
            juce::Rectangle<float> spot;
            bool crowded = true;
            // the spot it had last frame first (so names don't hop around as the orbs pump), then the others in turn
            const int before = [&] { auto f = lastSpot.find (t.id); return f != lastSpot.end() ? f->second : -1; }();
            int chosen = -1;
            for (int k = -1; k < 8 && crowded; ++k)
            {
                const int i = k < 0 ? before : k;
                if (i < 0 || (k >= 0 && i == before)) continue;
                const auto& b = tries[i];
                if (! labelArea.contains (b)) continue;
                bool free = true;
                for (auto& q : placed) if (q.intersects (b.expanded (2.0f, 0.5f))) { free = false; break; }
                if (free) { spot = b; crowded = false; chosen = i; }
            }
            lastSpot[t.id] = chosen;
            if (crowded)
                spot = tries[0].getX() + w < labelArea.getRight() ? tries[0] : tries[1];       // no free spot: still named, over the others
            placed.push_back (spot);
            auto colour = strong ? Theme::white : (fights.count (&t) ? orangeText : juce::Colour (0xffb4b7bc));
            if (t.muted && ! strong) colour = colour.withMultipliedAlpha (0.45f);
            labels.push_back ({ spot, t.name, crowded ? colour.withMultipliedAlpha (0.7f) : colour, strong });
        }
        for (auto& l : labels)
            drawLabel (g, l.box, l.text, l.colour, l.bold, scale);
    }
};

//==============================================================================
// The line under the map: the selected track (or folder) in numbers, and who it fights with
class InfoBar : public juce::Component
{
public:
    explicit InfoBar (Content& c) : owner (c)       { setOpaque (true); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (Theme::bg);
        g.setColour (Theme::edge);
        g.fillRect (0, 0, getWidth(), 1);
        auto& m = *owner.model;
        const auto sel = owner.view.selectedTrack;
        auto* t = m.trackOf (sel);
        auto* gr = t == nullptr ? m.groupOf (sel) : nullptr;
        if (gr != nullptr && ! gr->folder) { t = gr->tracks.empty() ? nullptr : gr->tracks.front(); gr = nullptr; }

        juce::String name, path;
        juce::Colour colour = noColour;
        bool square = false;
        std::vector<std::pair<juce::String, juce::String>> stats;
        std::vector<Track*> list;
        int outOf = 0;
        if (t != nullptr)
        {
            name = t->name;
            colour = t->colour;
            if (auto* f = m.groupOf (t->group); f != nullptr && f->folder) path = f->name;
            stats.push_back ({ "Level", t->muted ? juce::String ("Muted") : m.playing() ? dbText (t->levelDb) : juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94")) });
            stats.push_back ({ "Pan", Fmt::pan (t->pan) });
            stats.push_back ({ "Vol", dbText (t->faderDb) });
            stats.push_back ({ "Reverb", juce::String (juce::roundToInt (t->wet * 100.0f)) + "%" });
            stats.push_back ({ "Depth", depthName (t->depth) });
            stats.push_back ({ "Freq", t->analysed ? rangeText (t->lo, t->hi) : juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94")) });
            list.push_back (t);
        }
        else
        {
            if (gr != nullptr)
            {
                name = gr->name;
                colour = gr->colour;
                square = true;
                list = gr->tracks;
            }
            else
            {
                name = "Stereo Out";
                colour = Theme::soft;
                for (auto& x : m.tracks)                   // what's on the map (S and the eye count)
                    if (m.visible (*x)) list.push_back (x.get());
                outOf = (int) m.tracks.size();
            }
            double sum = 0.0, depth = 0.0;
            float lo = 1.0f, hi = -1.0f;
            int bl = numBands, bh = -1, n = 0;
            for (auto* x : list)
            {
                sum += juce::square (gainOf (x->levelDb));
                depth += x->depth;
                lo = juce::jmin (lo, x->x - x->spreadX * 0.5f);
                hi = juce::jmax (hi, x->x + x->spreadX * 0.5f);
                if (x->analysed) { bl = juce::jmin (bl, x->lo); bh = juce::jmax (bh, x->hi); }
                ++n;
            }
            stats.push_back ({ "Tracks", juce::String (n) + (outOf > n ? " / " + juce::String (outOf) : juce::String()) });
            stats.push_back ({ "Level", m.playing() ? dbText (sum > 1.0e-10 ? (float) (10.0 * std::log10 (sum)) : -100.0f) : juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94")) });
            if (n > 0)
            {
                const auto a = Fmt::pan (juce::jlimit (-1.0f, 1.0f, lo)), b = Fmt::pan (juce::jlimit (-1.0f, 1.0f, hi));
                stats.push_back ({ "Pan", a == b ? a : a + " " + dash + " " + b });
                stats.push_back ({ "Depth", depthName ((float) (depth / n)) });
            }
            if (bh >= 0) stats.push_back ({ "Freq", rangeText (bl, bh) });
        }

        auto r = getLocalBounds().withTrimmedTop (1).reduced (18, 0);
        auto head = r.removeFromLeft (200);
        g.setColour (colour);
        auto mark = head.removeFromLeft (10).withSizeKeepingCentre (10, 10).toFloat();
        if (square) g.fillRoundedRectangle (mark, 3.0f); else g.fillEllipse (mark);
        head.removeFromLeft (9);
        g.setColour (Theme::white);
        g.setFont (Theme::font (13.0f, 600));
        const int nw = juce::jmin (head.getWidth(), juce::GlyphArrangement::getStringWidthInt (Theme::font (13.0f, 600), name) + 2);
        g.drawText (name, head.removeFromLeft (nw), juce::Justification::centredLeft, true);
        if (path.isNotEmpty())
        {
            head.removeFromLeft (8);
            g.setColour (Theme::mute);
            g.setFont (Theme::font (11.0f));
            g.drawText (path, head, juce::Justification::centredLeft, true);
        }
        r.removeFromLeft (20);

        // who it fights with (right)
        juce::StringArray fights;
        for (auto& c : m.clashes)
        {
            const bool a = std::find (list.begin(), list.end(), c.a) != list.end(), b = std::find (list.begin(), list.end(), c.b) != list.end();
            if (a == b) continue;
            fights.addIfNotAlreadyThere ((a ? c.b : c.a)->name);
        }
        const auto clashText = fights.isEmpty() ? juce::String ("No clashes")
                                                : "Clashes with " + fights.joinIntoString (", ", 0, juce::jmin (2, fights.size()))
                                                  + (fights.size() > 2 ? " +" + juce::String (fights.size() - 2) : juce::String());
        const auto cf = Theme::font (11.5f);
        const int cw = juce::jmin (juce::jmax (120, r.getWidth() / 3), juce::GlyphArrangement::getStringWidthInt (cf, clashText) + 4);
        auto right = r.removeFromRight (cw + 14);
        g.setColour (fights.isEmpty() ? Theme::cline : orange);
        g.fillEllipse (right.removeFromLeft (7).withSizeKeepingCentre (7, 7).toFloat());
        right.removeFromLeft (7);
        g.setColour (fights.isEmpty() ? Theme::mute : orangeText);
        g.setFont (cf);
        g.drawText (clashText, right, juce::Justification::centredLeft, true);

        for (auto& [label, value] : stats)
        {
            const int lw = juce::GlyphArrangement::getStringWidthInt (Theme::font (10.5f), label);
            const int vw = juce::GlyphArrangement::getStringWidthInt (Theme::mono (12.0f, 500), value);
            if (lw + 6 + vw > r.getWidth()) break;
            g.setColour (Theme::mute);
            g.setFont (Theme::font (10.5f));
            g.drawText (label, r.removeFromLeft (lw), juce::Justification::centredLeft, false);
            r.removeFromLeft (6);
            g.setColour (Theme::text);
            g.setFont (Theme::mono (12.0f, 500));
            g.drawText (value, r.removeFromLeft (vw + 2), juce::Justification::centredLeft, false);
            r.removeFromLeft (20);
        }
    }

private:
    Content& owner;
};

//==============================================================================
Content::Content (ViewState& v, State& s)
    : view (v), state (s), vblank (this, [this] { tick(); })
{
    setOpaque (true);
    model = std::make_unique<Model> (view, state);
    tree = std::make_unique<TreeList> (*this);
    map = std::make_unique<MapView> (*this);
    info = std::make_unique<InfoBar> (*this);
    scroller.setViewedComponent (tree.get(), false);
    scroller.setScrollBarsShown (true, false);
    scroller.setScrollBarThickness (8);
    addAndMakeVisible (scroller);
    addAndMakeVisible (*map);
    addAndMakeVisible (*info);
    addAndMakeVisible (allBtn);
    allBtn.iconSize = 14.0f;
    allBtn.onClick = [this]
    {
        bool anyOpen = false;
        for (auto& g : model->groups) if (g->folder && state.open.count (g->id) > 0) anyOpen = true;
        if (anyOpen) state.open.clear();
        else for (auto& g : model->groups) if (g->folder) state.open.insert (g->id);
        layoutTree();
    };
    view.addChangeListener (this);
    editChanged();
}

Content::~Content()
{
    view.removeChangeListener (this);
    releaseEdit();
}

void Content::releaseEdit()
{
    cancelPendingUpdate();
    if (watched.isValid()) watched.removeListener (this);
    watched = {};
    model->release();
    tree->build();
}

void Content::editChanged()
{
    releaseEdit();
    if (! view.session.hasEdit()) return;
    watched = view.session.edit().state;
    watched.addListener (this);
    model->rebuild();
    layoutTree();
    map->repaint();
}

void Content::valueTreePropertyChanged (juce::ValueTree& t, const juce::Identifier& id)
{
    // a track renamed, coloured, put in or out of a folder: the list follows (the meters and pans are read anyway)
    if (! t.hasType (te::IDs::TRACK)) return;
    // a folder folded or unfolded in the project: the same here
    if (id.toString() == "obsFolded")
    {
        const auto fid = te::EditItemID::fromID (t);
        if ((bool) t.getProperty (id, false)) state.open.erase (fid);
        else                                  state.open.insert (fid);
        layoutTree();
        return;
    }
    if (id == te::IDs::name || id == te::IDs::colour || id == te::IDs::mute || id == te::IDs::solo
        || id.toString().startsWith ("obs") || id.toString().startsWith ("mydaw"))
        triggerAsyncUpdate();
}

void Content::handleAsyncUpdate()
{
    if (! view.session.hasEdit()) return;
    model->rebuild();
    layoutTree();
    map->repaint();
    info->repaint();
}

void Content::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // the selection changed (here or in the project): a track in a closed folder opens it in the list
    if (auto* t = model->trackOf (view.selectedTrack))
        if (t->group != t->id && state.open.count (t->group) == 0)
        {
            state.open.insert (t->group);
            layoutTree();
        }
    tree->repaint();
    map->repaint();
    info->repaint();
}

void Content::selectById (te::EditItemID id)
{
    if (! view.session.hasEdit()) return;
    if (auto* t = dynamic_cast<te::AudioTrack*> (te::findTrackForID (view.session.edit(), id)))
        view.selectTrack (t);
}

void Content::redraw()
{
    tree->repaint();
    map->repaint();
    info->repaint();
}

void Content::setView (bool threeD, bool top)
{
    map->setView (threeD, top);
}

void Content::layoutTree()
{
    tree->setSize (juce::jmax (100, scroller.getMaximumVisibleWidth()), tree->getHeight());
    tree->build();
    bool anyOpen = false;
    for (auto& g : model->groups) if (g->folder && state.open.count (g->id) > 0) anyOpen = true;
    static const char* up = "M7 15l5-5 5 5";
    static const char* down = "M7 9l5 5 5-5";
    allBtn.iconPath = anyOpen ? up : down;
    allBtn.setTooltip (anyOpen ? "Close all folders" : "Open all folders");
    allBtn.repaint();
}

void Content::resized()
{
    auto r = getLocalBounds();
    auto left = r.removeFromLeft (260);
    left.removeFromTop (brandH);
    auto header = left.removeFromTop (36);
    allBtn.setBounds (header.removeFromRight (36).withSizeKeepingCentre (28, 26));
    scroller.setBounds (left.withTrimmedRight (1));
    info->setBounds (r.removeFromBottom (44));
    map->setBounds (r);
    layoutTree();
}

void Content::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg);
    auto left = getLocalBounds().removeFromLeft (260);
    g.setColour (Theme::rail);
    g.fillRect (left);
    g.setColour (Theme::edge);
    g.fillRect (left.getRight() - 1, 0, 1, getHeight());

    // the name and the Obsidian gem, at the top like the main window's top bar
    auto brand = left.removeFromTop (brandH);
    {
        auto b = brand.withTrimmedLeft (16);
        Theme::drawGem (g, b.removeFromLeft (20).withSizeKeepingCentre (20, 21).toFloat());
        b.removeFromLeft (10);
        g.setColour (Theme::white);
        g.setFont (Theme::font (15.0f, 700));
        g.drawText ("Mix Map", b, juce::Justification::centredLeft, false);
        g.setColour (juce::Colour (0xff2a2c2f));
        g.fillRect (brand.getX(), brand.getBottom() - 1, brand.getWidth() - 1, 1);
    }

    auto header = left.removeFromTop (36);
    g.setColour (juce::Colour (0xff2a2c2f));
    g.fillRect (header.getX(), header.getBottom() - 1, header.getWidth() - 1, 1);
    g.setColour (Theme::soft);
    g.setFont (Theme::font (12.0f, 600));
    g.drawText ("Tracks", header.withTrimmedLeft (16), juce::Justification::centredLeft, false);
    int shown = 0;
    for (auto& t : model->tracks) if (model->visible (*t)) ++shown;
    g.setColour (Theme::faint);
    g.setFont (Theme::mono (10.5f));
    g.drawText (juce::String (shown) + " / " + juce::String ((int) model->tracks.size()), header.withTrimmedRight (44), juce::Justification::centredRight, false);
}

// a fingerprint of what the map would draw when stopped: when it hasn't changed, nothing is redrawn
juce::uint64 Content::look() const
{
    juce::uint64 h = 1469598103934665603ull;
    auto mix = [&h] (juce::uint64 v) { h = (h ^ v) * 1099511628211ull; };
    auto q = [] (float v, float step) { return (juce::uint64) (juce::int64) std::lround (v / step); };
    for (auto& tp : model->tracks)
    {
        auto& t = *tp;
        mix (q (t.sx, 0.001f)); mix (q (t.sfc, 0.002f)); mix (q (t.sdepth, 0.001f)); mix (q (t.spreadX, 0.002f));
        mix (q (Model::usualDb (t), 0.1f)); mix (t.colour.getARGB()); mix ((juce::uint64) t.muted | ((juce::uint64) t.analysed << 1));
        mix ((juce::uint64) t.name.hashCode64()); mix ((juce::uint64) model->visible (t));
    }
    mix (model->clashes.size());
    mix ((juce::uint64) view.selectedTrack.getRawID());
    mix ((juce::uint64) model->hover.getRawID());
    return h;
}

void Content::tick()
{
    // while playing (or while something moves): up to 60 frames a second, the meters and the measuring ~30 a second.
    // Stopped and still: nothing is drawn at all until something changes
    if (! view.session.hasEdit()) return;
    const double now = juce::Time::getMillisecondCounterHiRes();
    const bool playing = model->playing();
    const bool busy = playing || ! idle;
    if (now - lastFrame < (busy ? 12.5 : 100.0))      // (12.5 ms: every frame of a 60 Hz screen, every 2nd of 120/144 Hz...)
        return;
    const float dt = (float) juce::jlimit (0.001, 0.2, (now - lastFrame) / 1000.0);
    lastFrame = now;
    if (! isShowing()) return;
    if (! frozen)
    {
        if (now - lastMeters >= 31.0)
        {
            const float mdt = (float) juce::jlimit (0.001, 0.2, (now - lastMeters) / 1000.0);
            lastMeters = now;
            model->live (mdt);
            model->analyse (10);
        }
        if (now - lastFacts > 500.0)
        {
            lastFacts = now;
            model->refreshFacts();
            model->findClashes();
            info->repaint();
            repaint (0, brandH, 260, 36);            // the "shown / total" count
        }
    }
    model->animate (dt);
    model->place (dt, false);
    const bool camMoving = map->step (dt);
    const auto seen = look();
    const bool changed = seen != lastLook || playing != wasPlaying;
    lastLook = seen;
    wasPlaying = playing;
    bool metersMoving = false;                       // (after stop the meters still fall: keep their pace)
    for (auto& t : model->tracks) if (t->levelDb > -99.0f || t->showDb > -99.0f) { metersMoving = true; break; }
    idle = ! playing && ! camMoving && ! changed && ! metersMoving && model->settled();
    if (playing || camMoving || changed)
        map->repaint();
    tree->tickMeters();
    if (playing) info->repaint();
}

//==============================================================================
Window::Window (ViewState& v, State& s, juce::PropertiesFile& p)
    : juce::DocumentWindow ("Mix Map  -  " + juce::String (APP_NAME), Theme::bg, juce::DocumentWindow::allButtons),
      inner (v, s), props (p)
{
    setUsingNativeTitleBar (true);
    setIcon (Theme::appIcon());
    setContentNonOwned (&inner, false);
    setResizable (true, false);
    setResizeLimits (960, 600, 16000, 16000);
    tips = std::make_unique<juce::TooltipWindow> (this, 600);
    tips->setOpaque (false);
    Theme::keepCornersClear (*tips);
    auto saved = props.getValue ("mixMapWindow");
    if (saved.isEmpty() || ! restoreWindowStateFromString (saved))
        centreWithSize (1280, 800);
    inner.getMap().pin.setPressed (props.getBoolValue ("mixMapOnTop", true));
    inner.getMap().pin.onClick = [this]
    {
        auto& b = inner.getMap().pin;
        b.setPressed (! b.isPressed());
        props.setValue ("mixMapOnTop", b.isPressed());
        setAlwaysOnTop (b.isPressed());
    };
    setAlwaysOnTop (inner.getMap().pin.isPressed());
}

Window::~Window()
{
    props.setValue ("mixMapWindow", getWindowStateAsString());
    tips.reset();
    clearContentComponent();
}

bool Window::keyPressed (const juce::KeyPress& k)
{
    if (onKey && onKey (k)) return true;
    return juce::DocumentWindow::keyPressed (k);
}
}

//==============================================================================
// "--mixmaptest": the build machine's check of the Mix Map. The measuring (octaves, width, balance), the probes in a
// rendered project, where each track lands, the folder list, hiding and solo, and pictures of the 2D and 3D views
// (ObsidianDAW-mixmap-*.png in the temp folder, for looking at).
namespace MixMap
{
namespace
{
    int fails = 0;
    juce::String report;
    void say (const juce::String& line)              { std::cout << line << std::endl; report << line << "\n"; }
    void check (bool ok, const juce::String& what)   { if (! ok) ++fails; say ((ok ? "PASS  " : "FAIL  ") + what); }

    int peakBand (const Frame& f)
    {
        int best = 0;
        for (int i = 1; i < numBands; ++i) if (f.band[i] > f.band[best]) best = i;
        return best;
    }

    // a file of `seconds` of sound: a tone (or noise) on each side
    juce::File writeWav (const juce::File& f, double seconds, std::function<std::pair<float, float> (int)> sample)
    {
        juce::WavAudioFormat wav;
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> out (f.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (out.get(), 48000.0, 2, 24, {}, 0));
        if (w == nullptr) return {};
        out.release();
        juce::AudioBuffer<float> b (2, (int) (seconds * 48000));
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            auto [l, r] = sample (i);
            b.setSample (0, i, l);
            b.setSample (1, i, r);
        }
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        return f;
    }

    float sine (float hz, int i)                    { return std::sin (juce::MathConstants<float>::twoPi * hz * (float) i / 48000.0f); }

    void savePicture (juce::Component& c, const juce::String& name)
    {
        auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
        auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ObsidianDAW-mixmap-" + name + ".png");
        f.deleteFile();
        juce::FileOutputStream out (f);
        juce::PNGImageFormat png;
        const bool ok = out.openedOk() && png.writeImageToStream (img, out);
        check (ok && img.getWidth() == c.getWidth(), "picture: " + f.getFileName());
    }
}

int runTest (te::Engine& engine, juce::PropertiesFile& props)
{
    fails = 0;
    report = {};

    // ---- the measuring on its own
    {
        Analyser an;
        std::vector<float> l ((size_t) Analyser::length), r ((size_t) Analyser::length);
        auto frameOf = [&] (std::function<std::pair<float, float> (int)> f)
        {
            for (int i = 0; i < Analyser::length; ++i) { auto [a, b] = f (i); l[(size_t) i] = a; r[(size_t) i] = b; }
            return an.analyse (l.data(), r.data(), 48000.0);
        };
        const std::pair<float, int> tones[] = { { 55.0f, 1 }, { 250.0f, 3 }, { 1000.0f, 5 }, { 4000.0f, 7 }, { 12000.0f, 9 } };
        for (auto [hz, band] : tones)
        {
            auto fr = frameOf ([hz] (int i) { const float v = 0.5f * sine (hz, i); return std::make_pair (v, v); });
            check (peakBand (fr) == band, juce::String (hz, 0) + " Hz lands in the " + juce::String (bandHz[band], 0) + " Hz octave (got " + juce::String (bandHz[peakBand (fr)], 0) + ")");
        }
        auto mono = frameOf ([] (int i) { const float v = 0.5f * sine (440.0f, i); return std::make_pair (v, v); });
        check (mono.width < 0.01f && std::abs (mono.balance) < 0.01f, "the same on both sides: narrow, in the middle");
        auto left = frameOf ([] (int i) { return std::make_pair (0.5f * sine (440.0f, i), 0.0f); });
        check (left.width < 0.01f && left.balance < -0.95f, "one side only: narrow, on that side");
        juce::Random rnd (7);
        auto wide = frameOf ([&rnd] (int) { return std::make_pair (rnd.nextFloat() - 0.5f, rnd.nextFloat() - 0.5f); });
        check (wide.width > 0.8f && std::abs (wide.balance) < 0.15f, "different on each side: wide (" + juce::String (wide.width, 2) + ")");
        auto quiet = frameOf ([] (int) { return std::make_pair (0.0f, 0.0f); });
        check (quiet.energyDb <= -100.0f, "silence measures as silence");
    }

    // ---- a probe: nothing while no map listens, the newest samples when one does
    {
        auto probe = std::make_unique<MixProbe>();
        juce::AudioBuffer<float> b (2, 512);
        for (int i = 0; i < 512; ++i) { b.setSample (0, i, (float) i); b.setSample (1, i, (float) -i); }
        const int before = MixProbe::listeners.load();
        if (before == 0) probe->write (b, 0, 512);
        check (before != 0 || probe->totalWritten() == 0, "a probe records nothing while no Mix Map is open");
        {
            MixProbe::Listen listen;
            for (int k = 0; k < 20; ++k) probe->write (b, 0, 512);           // more than the ring holds
            std::vector<float> l (256), r (256);
            juce::uint64 seen = 0;
            const int fresh = probe->readNewest (l.data(), r.data(), 256, seen);
            check (fresh == MixProbe::size && l[255] == 511.0f && l[0] == 256.0f && r[255] == -511.0f, "a probe gives the newest samples, in order");
            check (probe->readNewest (l.data(), r.data(), 256, seen) == 0, "and nothing new until more arrives");
        }
    }

    // ---- a project: folders, colours, pans, a reverb; rendered, so every track's probe hears its sound
    auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("obsidian_mixmaptest");
    tmp.deleteRecursively();
    tmp.createDirectory();
    auto keepLast = props.getValue ("lastProject");
    {
        Session s (engine, props);
        s.newProject();
        auto add = [&] (const juce::String& name, std::function<std::pair<float, float> (int)> f, float pan, bool stereo)
        {
            auto* t = s.addTrack (TrackKind::audio, -1, name);
            if (t == nullptr) return t;
            if (stereo) s.setStereo (*t, true, false);
            auto file = writeWav (tmp.getChildFile (name + ".wav"), 4.0, std::move (f));
            s.importFile (file, *t, {});
            if (auto* vp = t->getVolumePlugin()) vp->setPan (pan);
            return t;
        };
        juce::Random rnd (3);
        auto* kick  = add ("Kick", [] (int i) { const float v = 0.6f * sine (55.0f, i); return std::make_pair (v, v); }, 0.0f, false);
        auto* hat   = add ("Hi-Hat", [] (int i) { const float v = 0.2f * sine (10000.0f, i); return std::make_pair (v, v); }, -0.35f, false);
        auto* bass  = add ("Bass DI", [] (int i) { const float v = 0.5f * sine (90.0f, i); return std::make_pair (v, v); }, 0.0f, false);
        auto* gtrL  = add ("Rhythm L", [] (int i) { const float v = 0.4f * sine (1500.0f, i) + 0.2f * sine (750.0f, i); return std::make_pair (v, v); }, -1.0f, false);
        auto* gtrR  = add ("Rhythm R", [] (int i) { const float v = 0.4f * sine (1600.0f, i) + 0.2f * sine (800.0f, i); return std::make_pair (v, v); }, 1.0f, false);
        auto* pad   = add ("Synth Pad", [&rnd] (int i) { return std::make_pair (0.15f * sine (600.0f, i) + 0.05f * (rnd.nextFloat() - 0.5f), 0.15f * sine (603.0f, i) + 0.05f * (rnd.nextFloat() - 0.5f)); }, 0.0f, true);
        auto* vocal = add ("Lead Vocal", [] (int i) { const float v = 0.4f * sine (800.0f, i) + 0.15f * sine (2400.0f, i); return std::make_pair (v, v); }, 0.0f, false);
        check (kick && hat && bass && gtrL && gtrR && pad && vocal, "a project with seven tracks");
        if (! (kick && hat && bass && gtrL && gtrR && pad && vocal)) return fails;

        auto* drums = s.newFolderWith ({ kick, hat });
        auto* gtrs = s.newFolderWith ({ gtrL, gtrR });
        if (drums != nullptr) { s.renameTrack (*drums, "Drums"); drums->setColour (Theme::trackColours[0]); }
        if (gtrs != nullptr)  { s.renameTrack (*gtrs, "Guitars"); gtrs->setColour (Theme::trackColours[2]); }
        gtrR->setColour (Theme::trackColours[3]);                     // a track's own colour wins over its folder's
        vocal->setColour (Theme::trackColours[5]);
        pad->setColour (Theme::trackColours[7]);
        check (drums != nullptr && gtrs != nullptr, "two folders (Drums, Guitars)");

        // a reverb on the vocal, mostly wet: it should sit further back
        bool reverbOn = false;
        for (auto& d : StockPlugins::descriptions())
            if (d.fileOrIdentifier == "obsidian:reverb")
                if (auto p = s.addPlugin (*vocal, d))
                    for (auto* ap : p->getAutomatableParameters())
                        if (ap->getParameterName().equalsIgnoreCase ("Mix")) { ap->setParameter (0.8f, juce::sendNotificationSync); reverbOn = true; }
        check (reverbOn, "the stock reverb on the vocal, mix 80%");

        ViewState view (s);
        State state;
        MixProbe::Listen listen;
        Content content (view, state);
        content.setSize (1280, 760);
        auto& m = content.getModel();
        check (m.groups.size() == 5 && m.tracks.size() == 7, "the map has the project's 7 tracks in 5 rows: Drums, Bass DI, Guitars, Synth Pad, Lead Vocal");
        if (m.groups.size() == 5)
        {
            check (m.groups[0]->folder && m.groups[0]->name == "Drums" && m.groups[0]->tracks.size() == 2
                   && m.groups[2]->folder && m.groups[2]->name == "Guitars" && ! m.groups[1]->folder && m.groups[1]->name == "Bass DI",
                   "folders and loose tracks in the track list's order");
        }
        auto* mk = m.trackOf (kick->itemID);
        auto* mr = m.trackOf (gtrR->itemID);
        check (mk != nullptr && mk->colour == Theme::trackColours[0], "a track without a colour takes its folder's (the Kick is red like Drums)");
        check (mr != nullptr && mr->colour == Theme::trackColours[3], "a track's own colour is kept (Rhythm R)");

        // render: the probes record what each track plays (the last moments of it)
        Session::ExportOptions eo;
        eo.file = tmp.getChildFile ("mix.wav");
        eo.tailSeconds = 0.0;
        const auto files = s.exportAudio (eo);
        check (! files.isEmpty(), "the project renders");
        m.live (0.033f);
        m.analyse (100);
        m.refreshFacts();
        m.place (0.0f, true);
        // (a render doesn't run the meters: each track's level as its probe heard it, through its fader)
        for (auto& t : m.tracks)
            if (t->levelDb <= -99.0f && t->probeDb > -99.0f)
                t->levelDb = juce::jmin (0.0f, t->probeDb + 3.0f + t->faderDb);
        for (auto& t : m.tracks)
            say ("  " + t->name.paddedRight (' ', 12) + " centre " + juce::String (std::pow (2.0f, t->fc), 0).paddedLeft (' ', 6) + " Hz, x "
                 + juce::String (t->x, 2) + ", width " + juce::String (t->width, 2) + ", wet " + juce::String (t->wet, 2) + ", depth " + juce::String (t->depth, 2)
                 + ", level " + juce::String (t->levelDb, 1) + " dB" + (t->analysed ? "" : "  (not measured)"));
        auto* mh = m.trackOf (hat->itemID);
        auto* mb = m.trackOf (bass->itemID);
        auto* ml = m.trackOf (gtrL->itemID);
        auto* mp = m.trackOf (pad->itemID);
        auto* mv = m.trackOf (vocal->itemID);
        bool all = true;
        for (auto& t : m.tracks) all = all && t->analysed;
        check (all, "every track's sound was measured");
        check (mk->analysed && std::pow (2.0f, mk->fc) < 120.0f, "the Kick sits low (below 120 Hz)");
        check (mh->analysed && std::pow (2.0f, mh->fc) > 6000.0f, "the Hi-Hat sits high (above 6 kHz)");
        check (mb->analysed && std::pow (2.0f, mb->fc) < 200.0f && std::abs (mb->x) < 0.05f, "the Bass DI sits low, in the middle");
        check (ml->x < -0.9f && mr->x > 0.9f, "the rhythm guitars sit hard left and hard right");
        check (std::abs (mh->x + 0.35f) < 0.05f, "the Hi-Hat sits where it's panned (L35)");
        check (mp->width > 0.3f, "the pad is wide (" + juce::String (mp->width, 2) + ")");
        check (mv->wet > 0.6f && mv->depth > mk->depth + 0.25f, "the vocal with its reverb sits further back than the Kick");

        // hiding and solo (the map's own: nothing you hear changes)
        state.hidden.insert (kick->itemID);
        check (! m.visible (*mk) && m.visible (*mh), "the eye hides one track from the map");
        state.hidden.clear();
        state.hidden.insert (drums->itemID);
        check (! m.visible (*mk) && ! m.visible (*mh) && m.visible (*mb), "the eye on a folder hides its tracks");
        state.hidden.clear();
        state.solo.insert (gtrs->itemID);
        check (m.visible (*ml) && m.visible (*mr) && ! m.visible (*mb) && ! m.visible (*mk), "S on Guitars: only the guitars on the map");
        state.solo.insert (drums->itemID);
        check (m.visible (*mk) && m.visible (*ml) && ! m.visible (*mb), "S on Drums as well: drums and guitars");
        state.solo.clear();

        // the pictures: every track named, placed as measured; as it looks playing (levels as rendered)
        content.frozen = true;
        m.forcePlaying = true;
        for (auto& t : m.tracks)
        {
            if (! t->heard) { t->heard = true; t->loud = t->levelDb > -60.0f ? t->levelDb : -14.0f; t->loudPre = t->loud - t->faderDb; }
            t->levelDb = t->levelDb > -60.0f ? t->levelDb : t->loud;
            t->showDb = t->levelDb;
            t->amp = juce::jlimit (0.0f, 1.0f, (t->levelDb + 48.0f) / 48.0f);
            t->ring = t.get() == mk ? 0.25f : 1.0f;
        }
        m.findClashes();
        say ("  clashes: " + juce::String ((int) m.clashes.size()));
        auto& map = content.getMap();
        map.resized();
        content.resized();
        view.selectTrack (vocal);
        savePicture (content, "2d");
        // every track has an orb, inside the chart, each with its own name
        check (map.items.size() == 7, "seven orbs, one per track (" + juce::String ((int) map.items.size()) + ")");
        bool inside = true;
        for (auto& it : map.items) inside = inside && map.getLocalBounds().toFloat().contains (it.c);
        check (inside, "every orb is inside the map");
        // louder plays bigger
        float kickSize = 0, hatSize = 0;
        for (auto& it : map.items) { if (it.t == mk) kickSize = it.size; if (it.t == mh) hatSize = it.size; }
        check (kickSize > hatSize, "the louder Kick has the bigger orb (" + juce::String (kickSize, 1) + " px vs " + juce::String (hatSize, 1) + " px)");

        state.open.insert (drums->itemID);
        content.layoutTree();
        view.selectTrack (kick);
        savePicture (content, "2d-drums");
        map.setView (true, false);
        savePicture (content, "3d");
        map.setView (true, true);
        savePicture (content, "3d-top");
        m.forcePlaying = false;
        map.setView (false, false);
        state.open.clear();
        content.layoutTree();
        view.selectTrack (nullptr);
        savePicture (content, "2d-stopped");

        // stopped, the Hi-Hat's fader down 12 dB: its orb shrinks at once
        auto sizeOf = [&] (Track* t) { for (auto& it : map.items) if (it.t == t) return it.size; return 0.0f; };
        const float before = sizeOf (mh);
        s.setVolumeDb (hat, s.volumeDb (hat) - 12.0f);
        m.live (0.03f);
        map.repaint();
        savePicture (content, "2d-fader");
        const float after = sizeOf (mh);
        check (after > 0.0f && after < before - 4.0f, "the Hi-Hat's fader down 12 dB: its orb shrinks while stopped ("
                                                     + juce::String (before, 1) + " px -> " + juce::String (after, 1) + " px)");
        juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ObsidianDAW-mixmap-2d-fader.png").deleteFile();

        // S on Drums: only the drums are drawn
        state.solo.insert (drums->itemID);
        savePicture (content, "2d-solo");
        check (map.items.size() == 2, "S on Drums draws only the Kick and the Hi-Hat (" + juce::String ((int) map.items.size()) + ")");
        state.solo.clear();
        content.releaseEdit();
    }
    // ---- a song like a real one (drums, bass, guitars, an instrument, an FX track): the map lists exactly what the
    //      track list has, in the same order, colours, folders and numbers, through every kind of edit
    {
        Session s (engine, props);
        s.newProject();
        juce::Random noise (11);
        auto add = [&] (TrackKind kind, const juce::String& name, float hz, float level, float pan, bool stereo) -> te::AudioTrack*
        {
            auto* t = s.addTrack (kind, -1, name);
            if (t == nullptr || hz <= 0.0f) return t;
            if (stereo) s.setStereo (*t, true, false);
            auto file = writeWav (tmp.getChildFile (name + ".wav"), 3.0, [&noise, hz, level, stereo] (int i)
            {
                const float v = level * (0.7f * sine (hz, i) + 0.2f * sine (hz * 2.0f, i) + 0.1f * sine (hz * 3.0f, i));
                if (! stereo) return std::make_pair (v, v);
                return std::make_pair (v + level * 0.6f * (noise.nextFloat() - 0.5f), v + level * 0.6f * (noise.nextFloat() - 0.5f));
            });
            s.importFile (file, *t, {});
            if (auto* vp = t->getVolumePlugin()) vp->setPan (pan);
            return t;
        };
        auto* kick  = add (TrackKind::audio, "Kick", 55.0f, 0.6f, 0.0f, false);
        auto* snare = add (TrackKind::audio, "Snare", 190.0f, 0.4f, 0.05f, false);
        auto* toms  = add (TrackKind::audio, "Toms", 110.0f, 0.3f, 0.3f, false);
        auto* ohs   = add (TrackKind::audio, "Overheads", 5000.0f, 0.1f, 0.0f, true);
        auto* bass  = add (TrackKind::audio, "Bass DI", 82.0f, 0.5f, 0.0f, false);
        auto* rl    = add (TrackKind::audio, "Rhythm L", 700.0f, 0.3f, -1.0f, false);
        auto* rr    = add (TrackKind::audio, "Rhythm R", 700.0f, 0.3f, 1.0f, false);
        auto* lead  = add (TrackKind::audio, "Lead", 1800.0f, 0.3f, 0.0f, false);
        auto* hl    = add (TrackKind::audio, "Harmony L", 2400.0f, 0.2f, -0.45f, false);
        auto* hr    = add (TrackKind::audio, "Harmony R", 2400.0f, 0.2f, 0.45f, false);
        auto* str   = add (TrackKind::instrument, "strings 1", 0.0f, 0.0f, 0.0f, false);
        auto* rev   = add (TrackKind::fx, "Reverb", 0.0f, 0.0f, 0.0f, false);
        const bool made = kick && snare && toms && ohs && bass && rl && rr && lead && hl && hr && str && rev;
        check (made, "a song: 10 audio tracks, an instrument track and an FX track");
        if (! made) return fails;
        auto* drums = s.newFolderWith ({ kick, snare, toms, ohs });
        auto* gtrs  = s.newFolderWith ({ rl, rr, lead, hl, hr });
        check (drums != nullptr && gtrs != nullptr, "in folders Drums and Guitars (each with the colour the DAW gave it)");
        if (drums == nullptr || gtrs == nullptr) return fails;
        s.renameTrack (*drums, "Drums");
        s.renameTrack (*gtrs, "Guitars");
        bass->setColour (Theme::trackColours[6]);
        lead->setColour (Theme::trackColours[1]);
        hr->setColour (Theme::trackColours[4]);

        ViewState view (s);
        State state;
        MixProbe::Listen listen;
        auto content = std::make_unique<Content> (view, state);
        content->setSize (1280, 760);

        auto settle = [] { for (int i = 0; i < 5; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil (20); };
        auto silenced = [] (te::AudioTrack& t) { return t.isMuted (true) || ! t.shouldBePlayed(); };
        struct Row { bool folder = false; juce::String name; juce::uint32 colour = 0; te::EditItemID in; int number = 0; bool muted = false; };
        auto describe = [] (const Row& r)
        {
            return juce::String (r.number) + " " + (r.folder ? "[" + r.name + "]" : r.name) + " #" + juce::String::toHexString ((int) r.colour) + (r.muted ? " (muted)" : "");
        };
        // the track list, as it shows them: each row, its number, its colour (its own, else its folder's, else grey)
        auto fromDaw = [&]
        {
            std::vector<Row> out;
            int n = 0;
            for (auto* t : s.tracks())
            {
                ++n;
                Row r;
                r.name = t->getName();
                r.number = n;
                if (Session::isFolder (*t))
                {
                    r.folder = true;
                    r.colour = (Theme::hasColour (*t) ? t->getColour() : juce::Colour (0xff8a8e94)).getARGB();
                }
                else
                {
                    auto* f = s.folderOf (*t);
                    r.colour = (Theme::hasColour (*t) ? t->getColour() : f != nullptr && Theme::hasColour (*f) ? f->getColour() : juce::Colour (0xff8a8e94)).getARGB();
                    r.in = f != nullptr ? f->itemID : te::EditItemID();
                    r.muted = silenced (*t);
                }
                out.push_back (r);
            }
            return out;
        };
        // the map's list, row by row
        auto fromMap = [&]
        {
            std::vector<Row> out;
            for (auto [g, t] : content->getModel().order)
            {
                Row r;
                if (t == nullptr)
                {
                    r.folder = true; r.name = g->name; r.colour = g->colour.getARGB(); r.number = g->number;
                }
                else
                {
                    r.name = t->name; r.colour = t->colour.getARGB(); r.number = t->number; r.muted = t->muted;
                    r.in = g->folder ? g->id : te::EditItemID();
                }
                out.push_back (r);
            }
            return out;
        };
        auto same = [&] (const juce::String& what)
        {
            settle();
            const auto a = fromDaw(), b = fromMap();
            juce::String diff;
            for (size_t i = 0; i < std::max (a.size(), b.size()) && diff.isEmpty(); ++i)
            {
                if (i >= a.size())      diff = "extra on the map: " + describe (b[i]);
                else if (i >= b.size()) diff = "missing from the map: " + describe (a[i]);
                else if (a[i].folder != b[i].folder || a[i].name != b[i].name || a[i].colour != b[i].colour
                         || a[i].in != b[i].in || a[i].number != b[i].number || a[i].muted != b[i].muted)
                    diff = "track list has " + describe (a[i]) + ", map has " + describe (b[i]);
            }
            check (diff.isEmpty(), what + (diff.isEmpty() ? juce::String() : " -- " + diff));
        };
        auto& m = content->getModel();
        auto colourOn = [&] (te::AudioTrack* t) { auto* x = m.trackOf (t->itemID); return x != nullptr ? x->colour : juce::Colour(); };

        same ("the map lists the song exactly as the track list does (14 rows: 2 folders, 12 tracks)");
        check (m.tracks.size() == 12, "an orb for each of the 12 tracks, the instrument and FX tracks too (" + juce::String ((int) m.tracks.size()) + ")");
        for (auto& r : fromMap()) say ("    " + describe (r));
        check (colourOn (kick) == drums->getColour() && drums->getColour().getAlpha() == 255, "Kick (no colour of its own) is in the Drums folder's colour");
        check (colourOn (lead) == Theme::trackColours[1], "Lead keeps its own colour inside Guitars");

        s.renameTrack (*lead, "Lead (Synyster)");
        same ("a track renamed");
        snare->setColour (Theme::trackColours[3]);
        same ("a track given a colour");
        hr->setColour (juce::Colour());
        same ("a track's colour taken off");
        check (colourOn (hr) == gtrs->getColour(), "  and it takes its folder's colour");
        gtrs->setColour (Theme::trackColours[8]);
        same ("a folder recoloured");
        check (colourOn (rl) == Theme::trackColours[8] && colourOn (lead) == Theme::trackColours[1], "  its tracks without a colour follow it, Lead keeps its own");
        s.putInFolder (*bass, *drums);
        same ("Bass DI put in the Drums folder");
        check (m.trackOf (bass->itemID) != nullptr && m.trackOf (bass->itemID)->group == drums->itemID, "  and on the map it's in Drums");
        s.takeOutOfFolder (*bass);
        same ("and taken out again");
        auto* vox = s.addTrack (TrackKind::audio, -1, "Vocal");
        same ("a new track added");
        auto* voxFolder = vox != nullptr ? s.newFolderWith ({ vox }) : nullptr;
        if (voxFolder != nullptr) s.renameTrack (*voxFolder, "Vocals");
        same ("a new folder made");
        if (voxFolder != nullptr) s.moveTrack (*voxFolder, nullptr, false);
        same ("a folder moved to the top, its track with it");
        s.moveTrack (*str, nullptr, false);
        same ("a track moved to the top");
        s.deleteTrack (*toms);
        same ("a track deleted");
        s.setFolded (*drums, true);
        settle();
        check (state.open.count (drums->itemID) == 0, "folding Drums in the project closes it in the map's list");
        s.setFolded (*drums, false);
        settle();
        check (state.open.count (drums->itemID) > 0, "unfolding it opens it again");
        kick->setMute (true);
        same ("Kick muted");
        check (m.trackOf (kick->itemID) != nullptr && m.trackOf (kick->itemID)->muted, "  and the map shows it muted");
        kick->setMute (false);
        gtrs->setMute (true);
        same ("the Guitars folder muted");
        check (m.trackOf (rl->itemID) != nullptr && m.trackOf (rl->itemID)->muted, "  its tracks show muted");
        gtrs->setMute (false);
        bass->setSolo (true);
        same ("Bass DI soloed");
        bass->setSolo (false);
        same ("and unsoloed");
        s.renameTrack (*rr, "Rhythm R (double)");
        same ("another rename");
        s.undo();
        same ("undone");
        check (rr->getName() == "Rhythm R", "  (the undo put the old name back)");

        // played: every track with sound is measured; the ones without (strings, the FX track) are rings, not orbs
        Session::ExportOptions eo;
        eo.file = tmp.getChildFile ("song.wav");
        eo.tailSeconds = 0.0;
        check (! s.exportAudio (eo).isEmpty(), "the song renders");
        m.live (0.033f);
        m.analyse (100);
        m.refreshFacts();
        for (auto& t : m.tracks)
            if (t->probeDb > -99.0f)
            {
                t->levelDb = juce::jmin (0.0f, t->probeDb + 3.0f + t->faderDb);
                t->heard = true;
                t->loudPre = t->levelDb - t->faderDb;
                t->loud = t->levelDb;
                t->showDb = t->levelDb;
            }
        m.place (0.0f, true);
        int measured = 0;
        for (auto& t : m.tracks) measured += t->analysed ? 1 : 0;
        check (measured == 9, "the 9 tracks with sound (Toms was deleted) are measured (" + juce::String (measured) + "), strings 1 and Reverb aren't yet");
        auto* rlT = m.trackOf (rl->itemID);
        auto* rrT = m.trackOf (rr->itemID);
        check (rlT != nullptr && rrT != nullptr && rlT->x < -0.9f && rrT->x > 0.9f, "the rhythm guitars hard left and right");

        m.findClashes();
        bool kickBass = false;
        for (auto& c : m.clashes)
            if ((c.a->id == kick->itemID && c.b->id == bass->itemID) || (c.a->id == bass->itemID && c.b->id == kick->itemID)) kickBass = true;
        check (kickBass, "Kick and Bass DI fight (both low, in the middle)");

        content->frozen = true;
        m.forcePlaying = true;
        for (auto& g : m.groups) if (g->folder) state.open.insert (g->id);
        content->layoutTree();
        view.selectTrack (lead);
        savePicture (*content, "song");
        m.forcePlaying = false;
        view.selectTrack (nullptr);
        savePicture (*content, "song-stopped");

        // closing the map and opening it again: it still knows where everything sits
        content.reset();
        content = std::make_unique<Content> (view, state);
        content->setSize (1280, 760);
        auto& m2 = content->getModel();
        auto* kick2 = m2.trackOf (kick->itemID);
        check (kick2 != nullptr && kick2->analysed && std::pow (2.0f, kick2->fc) < 150.0f,
               "a map opened again remembers what it heard (the Kick still sits low)");
        same ("and still lists the song exactly as the track list does");

        // ---- 600 random edits with the map open, drawing frames in between (some before the map has caught up
        //      with the edit): nothing breaks, nothing goes NaN, and in the end the map still matches the track list
        {
            juce::Random rnd (juce::SystemStats::getEnvironmentVariable ("OBSIDIAN_MIXMAP_SEED", "2026").getLargeIntValue());
            juce::Image frame (juce::Image::ARGB, 1280, 760, true);
            int made = 0;
            auto anyTrack = [&] (bool folders) -> te::AudioTrack*
            {
                juce::Array<te::AudioTrack*> pick;
                for (auto* t : s.tracks()) if (Session::isFolder (*t) == folders) pick.add (t);
                return pick.isEmpty() ? nullptr : pick[rnd.nextInt (pick.size())];
            };
            auto drawFrame = [&]
            {
                auto& mm = content->getModel();
                mm.forcePlaying = rnd.nextBool();
                for (auto& t : mm.tracks)
                {
                    t->levelDb = rnd.nextFloat() < 0.2f ? -100.0f : -40.0f + 38.0f * rnd.nextFloat();
                    if (rnd.nextFloat() < 0.1f) t->ring = 0.0f;
                }
                for (auto* hp : [&] { std::vector<HeadroomPlugin*> v; for (auto& t : mm.tracks) if (auto* h = dynamic_cast<HeadroomPlugin*> (t->headroom.get())) v.push_back (h); return v; }())
                {
                    juce::AudioBuffer<float> b (2, 700);
                    for (int i = 0; i < 700; ++i) { b.setSample (0, i, 0.3f * (rnd.nextFloat() - 0.5f)); b.setSample (1, i, 0.3f * sine (300.0f, i)); }
                    hp->probe.write (b, 0, 700);
                }
                mm.animate (0.016f);
                mm.analyse (6);
                if (rnd.nextInt (3) == 0) { mm.refreshFacts(); mm.findClashes(); }
                mm.place (0.03f, false);
                content->getMap().step (0.016f);
                (void) content->look();
                content->tree->tickMeters();
                juce::Graphics g (frame);
                content->paintEntireComponent (g, true);
            };
            for (int step = 0; step < 600; ++step)
            {
                switch (rnd.nextInt (18))
                {
                    case 16: content->releaseEdit(); content->editChanged(); break;     // the project let go of and opened again
                    case 0:  s.addTrack (TrackKind::audio, rnd.nextInt (s.tracks().size() + 1), "Take " + juce::String (++made)); break;
                    case 1:  s.addTrack (TrackKind::instrument, -1, "Synth " + juce::String (++made)); break;
                    case 2:  if (s.tracks().size() > 4) if (auto* t = anyTrack (false)) s.deleteTrack (*t); break;
                    case 3:  if (rnd.nextInt (3) == 0) if (auto* f = anyTrack (true)) s.deleteTrack (*f); break;
                    case 4:  if (auto* t = anyTrack (rnd.nextInt (4) == 0)) s.renameTrack (*t, "Renamed " + juce::String (step)); break;
                    case 5:  if (auto* t = anyTrack (rnd.nextInt (4) == 0)) t->setColour (rnd.nextBool() ? juce::Colour() : Theme::trackColours[(size_t) rnd.nextInt (10)]); break;
                    case 6:  if (auto* t = anyTrack (false)) if (auto* f = anyTrack (true)) s.putInFolder (*t, *f); break;
                    case 7:  if (auto* t = anyTrack (false)) if (s.folderOf (*t) != nullptr) s.takeOutOfFolder (*t); break;
                    case 8:
                    {
                        juce::Array<te::AudioTrack*> in;
                        for (int k = 0; k < 1 + rnd.nextInt (3); ++k)
                            if (auto* t = anyTrack (false)) if (s.folderOf (*t) == nullptr) in.addIfNotAlreadyThere (t);
                        if (! in.isEmpty()) s.newFolderWith (in);
                        break;
                    }
                    case 9:  if (auto* t = anyTrack (rnd.nextBool())) s.moveTrack (*t, rnd.nextBool() ? nullptr : anyTrack (false), false); break;
                    case 10: if (auto* f = anyTrack (true)) s.setFolded (*f, ! s.isFolded (*f)); break;
                    case 11: if (auto* t = anyTrack (rnd.nextInt (4) == 0)) { if (rnd.nextBool()) t->setMute (! t->isMuted (false)); else t->setSolo (! t->isSolo (false)); } break;
                    case 12: if (rnd.nextBool()) s.undo(); else s.redo(); break;
                    case 13:
                    {
                        auto& mm = content->getModel();
                        if (! mm.tracks.empty())
                        {
                            auto id = mm.tracks[(size_t) rnd.nextInt ((int) mm.tracks.size())]->id;
                            auto& set = rnd.nextBool() ? state.hidden : state.solo;
                            if (set.count (id)) set.erase (id); else set.insert (id);
                        }
                        for (auto& gr : mm.groups) if (gr->folder && rnd.nextBool()) { if (state.open.count (gr->id)) state.open.erase (gr->id); else state.open.insert (gr->id); }
                        if (rnd.nextInt (4) == 0) content->setView (rnd.nextBool(), rnd.nextBool());
                        content->layoutTree();
                        break;
                    }
                    case 14: view.selectTrack (anyTrack (rnd.nextInt (4) == 0)); break;
                    case 15: if (auto* t = anyTrack (false)) { s.setVolumeDb (t, -30.0f + 36.0f * rnd.nextFloat()); if (auto* vp = t->getVolumePlugin()) vp->setPan (rnd.nextFloat() * 2.0f - 1.0f); } break;
                    default: content->getModel().hover = content->getModel().tracks.empty() ? te::EditItemID() : content->getModel().tracks[(size_t) rnd.nextInt ((int) content->getModel().tracks.size())]->id; break;
                }
                if (step % 37 == 0) { state.solo.clear(); state.hidden.clear(); }
                drawFrame();                                  // (before the map has heard about the edit)
                if (rnd.nextBool()) { settle(); drawFrame(); }
            }
            settle();
            for (int i = 0; i < 3; ++i) drawFrame();
            bool sane = true;
            for (auto& t : content->getModel().tracks)
                sane = sane && std::isfinite (t->x) && std::isfinite (t->sx) && std::isfinite (t->fc) && std::isfinite (t->sfc)
                            && std::isfinite (t->depth) && std::isfinite (t->showDb) && std::isfinite (t->amp);
            check (sane, "600 random edits with the map open and drawing: still standing, nothing NaN (" + juce::String (s.tracks().size()) + " tracks now)");
            content->getModel().forcePlaying = false;
            same ("after all that, the map still matches the track list row for row");
        }
        content->releaseEdit();
    }
    // ---- light: a big song (48 tracks in 6 folders) played for a while. What one frame costs, and that the
    //      measuring stays sane while an "audio thread" keeps writing to the probes as fast as it can
    {
        Session s (engine, props);
        s.newProject();
        const char* folderNames[] = { "Drums", "Bass", "Guitars", "Keys", "Vocals", "Strings" };
        std::vector<te::AudioTrack*> all;
        for (int f = 0; f < 6; ++f)
        {
            juce::Array<te::AudioTrack*> in;
            for (int i = 0; i < 8; ++i)
                if (auto* t = s.addTrack (TrackKind::audio, -1, juce::String (folderNames[f]) + " " + juce::String (i + 1)))
                {
                    if (auto* vp = t->getVolumePlugin()) vp->setPan (-1.0f + 2.0f * (float) i / 7.0f);
                    if (i % 3 == 0) t->setColour (Theme::trackColours[(size_t) ((f + i) % 10)]);
                    in.add (t);
                    all.push_back (t);
                }
            if (auto* folder = s.newFolderWith (in)) s.renameTrack (*folder, folderNames[f]);
        }
        check (all.size() == 48, "a big song: 48 tracks in 6 folders");

        ViewState view (s);
        State state;
        MixProbe::Listen listen;
        Content content (view, state);
        content.setSize (1280, 760);
        content.frozen = true;
        auto& m = content.getModel();
        m.forcePlaying = true;
        for (auto& g : m.groups) if (g->folder) state.open.insert (g->id);
        content.layoutTree();

        // what the audio thread would write: a tone per track, 1600 samples (a 30 ms frame at 48 kHz) at a time
        std::vector<HeadroomPlugin*> probes;
        for (auto& t : m.tracks) if (auto* hp = dynamic_cast<HeadroomPlugin*> (t->headroom.get())) probes.push_back (hp);
        check (probes.size() == 48, "each track has its probe (" + juce::String ((int) probes.size()) + ")");
        juce::AudioBuffer<float> block (2, 1600);
        auto feed = [&] (int frame)
        {
            for (size_t k = 0; k < probes.size(); ++k)
            {
                const float hz = 40.0f * std::pow (2.0f, (float) (k % 9)), lv = 0.05f + 0.4f * (float) ((k * 7) % 10) / 10.0f;
                for (int i = 0; i < block.getNumSamples(); ++i)
                {
                    const float v = lv * sine (hz, frame * 1600 + i);
                    block.setSample (0, i, v);
                    block.setSample (1, i, v * (k % 2 == 0 ? 1.0f : 0.7f));
                }
                probes[k]->probe.write (block, 0, block.getNumSamples());
            }
            for (size_t k = 0; k < m.tracks.size(); ++k)                 // the meters, pumping
            {
                auto& t = *m.tracks[k];
                const float beat = std::fmod ((float) frame * 0.03f * 2.333f + (float) k * 0.13f, 1.0f);
                t.levelDb = -30.0f + 24.0f * std::exp (-6.0f * beat) + (float) (k % 5);
                if (beat < 0.035f) t.ring = 0.0f;
            }
        };

        juce::Image img (juce::Image::ARGB, 1280, 760, true);
        double model = 0.0, paint2D = 0.0, paint3D = 0.0, list = 0.0;
        const int frames = 90;
        auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
        for (int f = 0; f < frames * 2; ++f)
        {
            feed (f);
            const bool threeD = f >= frames;
            if (f == frames) content.setView (true, false);
            auto t0 = now();
            m.animate (0.016f);
            m.analyse (10);
            if (f % 16 == 0) { m.refreshFacts(); m.findClashes(); }
            m.place (0.03f, f == 0);
            content.getMap().step (0.03f);
            auto t1 = now();
            {
                juce::Graphics g (img);
                g.setOrigin (content.getMap().getPosition());
                content.getMap().paintEntireComponent (g, true);
            }
            auto t2 = now();
            {
                juce::Graphics g (img);
                content.tree->paintEntireComponent (g, true);
            }
            auto t3 = now();
            if ((f > 4 && f < frames) || f > frames + 4)               // (the first frames warm the caches)
            {
                model += t1 - t0;
                (threeD ? paint3D : paint2D) += t2 - t1;
                list += t3 - t2;
            }
        }
        const double n = (double) (frames - 5);
        say ("  one frame, 48 tracks: model " + juce::String (model / (2 * n), 2) + " ms, map 2D " + juce::String (paint2D / n, 2)
             + " ms, map 3D " + juce::String (paint3D / n, 2) + " ms, list " + juce::String (list / (2 * n), 2) + " ms");
        report << "LIGHT " << juce::String (model / (2 * n), 2) << " " << juce::String (paint2D / n, 2) << " "
               << juce::String (paint3D / n, 2) << " " << juce::String (list / (2 * n), 2) << "\n";
        int measured = 0;
        for (auto& t : m.tracks) measured += t->analysed ? 1 : 0;
        check (measured == 48, "every track measured while playing (" + juce::String (measured) + " of 48)");
        check (model / (2 * n) < 4.0, "the measuring costs little per frame");
        check (paint2D / n < 30.0 && paint3D / n < 30.0, "a frame of the map draws in well under a frame's time");

        // an "audio thread" writing as fast as it can while the map reads and draws: nothing breaks, nothing goes NaN
        std::atomic<bool> stop { false };
        std::thread writer ([&]
        {
            juce::AudioBuffer<float> b (2, 512);
            juce::Random r (3);
            while (! stop.load())
            {
                for (int i = 0; i < 512; ++i) { b.setSample (0, i, r.nextFloat() - 0.5f); b.setSample (1, i, r.nextFloat() - 0.5f); }
                for (auto* p : probes) p->probe.write (b, 0, 512);
            }
        });
        const double until = now() + 1500.0;
        int rounds = 0;
        while (now() < until)
        {
            m.analyse (48);
            m.place (0.03f, false);
            juce::Graphics g (img);
            content.getMap().paintEntireComponent (g, true);
            ++rounds;
        }
        stop = true;
        writer.join();
        bool sane = true;
        for (auto& t : m.tracks)
            sane = sane && std::isfinite (t->x) && std::isfinite (t->fc) && std::isfinite (t->depth) && std::isfinite (t->width) && std::isfinite (t->balance);
        check (sane && rounds > 5, "probes written flat out by another thread while the map reads: all sane (" + juce::String (rounds) + " frames)");

        // a measurement that isn't real numbers is let go of
        {
            auto& t = *m.tracks.front();
            const float fcBefore = t.fc;
            Frame bad;
            for (auto& v : bad.band) v = std::numeric_limits<float>::quiet_NaN();
            bad.energyDb = std::numeric_limits<float>::infinity();
            m.take (t, bad);
            m.place (0.03f, false);
            check (std::isfinite (t.fc) && std::isfinite (t.slow[0]) && std::abs (t.fc - fcBefore) < 1.0f, "a measurement of NaN or infinite numbers is ignored");
        }
        content.releaseEdit();
    }

    props.setValue ("lastProject", keepLast);
    tmp.deleteRecursively();

    say (fails == 0 ? "ALL PASSED" : juce::String (fails) + " FAILED");
    juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ObsidianDAW-mixmaptest.txt").replaceWithText (report);
    return fails == 0 ? 0 : 1;
}
}
