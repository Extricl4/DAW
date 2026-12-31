#pragma once
#include <map>
#include <set>
#include "Theme.h"
#include "../Core/Session.h"

// What the user is looking at and working with: zoom, scroll, track heights, tool, grid, selection.
// Shared by the arrangement, track headers, ruler and piano roll so they always line up.
struct ViewState : public juce::ChangeBroadcaster
{
    enum class Tool { select, draw, erase, split };

    explicit ViewState (Session& s) : session (s) {}
    Session& session;

    Tool tool = Tool::select;
    bool snap = true;
    double grid = 0.25;                 // in beats (quarter notes); 0 = whole bars
    double pxPerBeat = 30.0;            // horizontal zoom
    double scrollBeats = 0.0;           // beat at the left edge of the arrangement
    int scrollY = 0;                    // pixels scrolled down in the track list
    int baseHeight = 64;                // vertical zoom: height of tracks that were not resized on their own
    std::map<te::EditItemID, int> heights;
    te::EditItemID selectedTrack;
    std::set<te::EditItemID> selectedClips;
    te::EditItemID pianoClip;           // the MIDI clip open in the piano roll
    bool follow = true;                 // page along with the playhead
    std::set<te::EditItemID> autoShown;             // tracks showing an automation lane
    std::map<te::EditItemID, juce::String> autoParam;  // which setting each lane shows (laneKey)
    // a lane's setting by its plugin and parameter: every send's level has the same parameter ID ("send level"),
    // so with two sends on a track the ID alone would show the first send's automation for both
    static juce::String laneKey (const te::AutomatableParameter& p)
    {
        auto* plugin = p.getPlugin();
        return (plugin != nullptr ? plugin->itemID.toString() : juce::String()) + "/" + p.paramID;
    }
    static constexpr int autoH = 56;

    static constexpr int minHeight = 34, maxHeight = 160;
    // dragging a track's edge snaps to these heights: slim, then steps of 16 (64 is the usual height)
    static int snapHeight (int h)
    {
        static const int stops[] = { 34, 48, 64, 80, 96, 112, 128, 144, 160 };
        int best = stops[0];
        for (int s : stops) if (std::abs (s - h) < std::abs (best - h)) best = s;
        return best;
    }

    // the grid sizes in the top bar (the design's list), in beats
    static juce::StringArray gridNames()          { return { "Bar", "1/4", "1/8", "1/16", "1/32", "1/8 T", "1/16 T" }; }
    static double gridValue (int i)               { const double v[] = { 0.0, 1.0, 0.5, 0.25, 0.125, 1.0 / 3.0, 1.0 / 6.0 }; return v[juce::jlimit (0, 6, i)]; }
    static int gridIndex (double g)               { for (int i = 0; i < 7; ++i) if (std::abs (gridValue (i) - g) < 1e-9) return i; return 3; }
    static constexpr double minZoom = 1.5, maxZoom = 200000.0;   // in: down to single samples

    // the song is at most 300 bars long: nothing is drawn, played or recorded after that
    static constexpr int maxBars = Session::maxBars;
    double endBeat() const              { return tempo().toBeats (te::tempo::BarsAndBeats { maxBars, {} }).inBeats(); }
    te::TimePosition endTime() const    { return toTime (endBeat()); }
    te::TimePosition clampedTime (double beat) const { return toTime (juce::jlimit (0.0, endBeat(), beat)); }
    int lanesWidth = 0;                 // the timeline's width (set by the arrangement)
    double maxScroll() const            { return juce::jmax (0.0, endBeat() - lanesWidth / pxPerBeat); }
    void clampScroll()                  { scrollBeats = juce::jlimit (0.0, maxScroll(), scrollBeats); }

    void changed()                      { clampScroll(); sendChangeMessage(); }

    te::TempoSequence& tempo() const    { return session.edit().tempoSequence; }
    double toBeat (te::TimePosition t) const   { return tempo().toBeats (t).inBeats(); }
    te::TimePosition toTime (double beat) const { return tempo().toTime (te::BeatPosition::fromBeats (juce::jmax (0.0, beat))); }

    // Scrolling moves everything by whole pixels, so clips keep their exact width (and their cached pictures).
    double scrollPx() const             { return std::round (scrollBeats * pxPerBeat); }
    // (a place that isn't a number, from a damaged project, lands far off to the left instead of breaking the drawing)
    double beatToX (double beat) const  { const double x = beat * pxPerBeat - scrollPx(); return std::isfinite (x) ? x : -1.0e9; }
    double xToBeat (double x) const     { return (x + scrollPx()) / pxPerBeat; }

    double barLength (double beat) const
    {
        auto& sig = tempo().getTimeSigAt (te::BeatPosition::fromBeats (beat));
        return sig.numerator * 4.0 / juce::jmax (1, sig.denominator.get());
    }

    double barStart (double beat) const
    {
        auto bb = tempo().toBarsAndBeats (toTime (beat));
        return tempo().toBeats (te::tempo::BarsAndBeats { bb.bars, {} }).inBeats();
    }

    // Grid step that stays readable at the current zoom.
    double effectiveGrid (double beat) const
    {
        if (grid <= 0.0) return barLength (beat);
        double g = grid;
        while (g * pxPerBeat < 6.0 && g < barLength (beat)) g *= 2.0;
        return g;
    }

    double snapBeat (double beat, bool force = false) const
    {
        if (! snap && ! force) return juce::jmax (0.0, beat);
        if (grid <= 0.0)
        {
            auto s = barStart (beat), len = barLength (beat);
            return (beat - s) < len * 0.5 ? s : s + len;
        }
        auto g = effectiveGrid (beat);
        auto bs = barStart (beat);
        return juce::jmax (0.0, bs + std::round ((beat - bs) / g) * g);
    }

    // tracks in a folded folder: out of sight (no height); worked out again whenever tracks or folders change
    std::set<te::EditItemID> foldedAway;
    void refreshFolders()
    {
        foldedAway.clear();
        if (! session.hasEdit()) return;
        for (auto* t : session.tracks())
            if (auto* f = session.folderOf (*t); f != nullptr && session.isFolded (*f))
            {
                foldedAway.insert (t->itemID);
                if (t->itemID == selectedTrack) selectedTrack = f->itemID;     // what was selected went out of sight: its folder is
            }
    }
    bool isFoldedAway (const te::Track& t) const    { return foldedAway.count (t.itemID) > 0; }

    static constexpr int folderH = 34;          // a folder's row: its arrow, name and settings
    int heightOf (const te::Track& t) const
    {
        if (isFoldedAway (t)) return 0;
        if (Session::isFolder (t)) return folderH;
        auto it = heights.find (t.itemID);
        return it != heights.end() ? it->second : baseHeight;
    }

    void setHeight (const te::Track& t, int h)
    {
        if (Session::isFolder (t)) return;          // folders keep their slim row
        h = juce::jlimit (minHeight, maxHeight, h);
        if (heightOf (t) == h && heights.count (t.itemID) > 0) return;   // (dragging between two steps: nothing new)
        heights[t.itemID] = h;
        changed();
    }

    // Vertical zoom for all tracks; tracks resized on their own scale along with it.
    void scaleHeights (double factor)
    {
        baseHeight = juce::jlimit (minHeight, maxHeight, (int) std::round (baseHeight * factor));
        for (auto& [id, h] : heights)
            h = juce::jlimit (minHeight, maxHeight, (int) std::round (h * factor));
        changed();
    }

    bool showsAuto (const te::Track& t) const   { return autoShown.count (t.itemID) > 0; }
    int rowHeight (const te::Track& t) const    { return isFoldedAway (t) ? 0 : heightOf (t) + (showsAuto (t) && ! Session::isFolder (t) ? autoH : 0); }   // track plus its automation lane

    int trackTop (int index) const
    {
        auto tracks = session.tracks();
        int y = -scrollY;
        for (int i = 0; i < index && i < tracks.size(); ++i)
            y += rowHeight (*tracks[i]);
        return y;
    }

    int totalHeight() const
    {
        int h = 0;
        for (auto* t : session.tracks())
            h += rowHeight (*t);
        return h;
    }

    int trackIndexAt (int y) const
    {
        auto tracks = session.tracks();
        int top = -scrollY;
        for (int i = 0; i < tracks.size(); ++i)
        {
            auto h = rowHeight (*tracks[i]);
            if (y >= top && y < top + h) return i;
            top += h;
        }
        return -1;
    }

    te::AutomatableParameter* autoParamOf (te::AudioTrack& t) const
    {
        auto params = Session::automationParams (t);
        auto it = autoParam.find (t.itemID);
        if (it != autoParam.end())
            for (auto* p : params)
                if (laneKey (*p) == it->second) return p;
        return params.getFirst();
    }

    // ---- automation shapes, per lane: what the engine plays between two points
    enum class Shape { straight, smooth, steps };
    std::map<te::EditItemID, Shape> autoShape;      // for lanes that have no points yet
    static float curveFor (Shape s)                 { return s == Shape::steps ? 1.0f : s == Shape::smooth ? 0.35f : 0.0f; }
    static juce::String shapeName (Shape s)         { return s == Shape::steps ? "Steps" : s == Shape::smooth ? "Smooth" : "Straight"; }
    Shape shapeOf (te::AudioTrack& t) const
    {
        if (auto* p = autoParamOf (t); p != nullptr && p->getCurve().getNumPoints() > 0)
        {
            auto c = p->getCurve().getPointCurve (0);
            return c >= 0.99f ? Shape::steps : (c != 0.0f ? Shape::smooth : Shape::straight);
        }
        auto it = autoShape.find (t.itemID);
        return it != autoShape.end() ? it->second : Shape::straight;
    }
    void setShape (te::AudioTrack& t, Shape s)
    {
        autoShape[t.itemID] = s;
        if (auto* p = autoParamOf (t))
        {
            auto& c = p->getCurve();
            for (int i = 0; i < c.getNumPoints(); ++i)
                c.setCurveValue (i, curveFor (s));
        }
        changed();
    }

    te::AudioTrack* selected() const
    {
        return dynamic_cast<te::AudioTrack*> (te::findTrackForID (session.edit(), selectedTrack));
    }

    void selectTrack (te::AudioTrack* t)
    {
        selectedTrack = t != nullptr ? t->itemID : te::EditItemID();
        session.routeLiveMidiTo (t);
        changed();
    }

    bool isSelected (const te::Clip& c) const { return selectedClips.count (c.itemID) > 0; }

    juce::Array<te::Clip*> selectedClipList() const
    {
        juce::Array<te::Clip*> list;
        for (auto id : selectedClips)
            if (auto* c = te::findClipForID (session.edit(), id))
                list.add (c);
        return list;
    }

    void zoomAround (double factor, double anchorX)
    {
        auto anchorBeat = xToBeat (anchorX);
        pxPerBeat = juce::jlimit (minZoom, maxZoom, pxPerBeat * factor);
        scrollBeats = juce::jmax (0.0, anchorBeat - anchorX / pxPerBeat);
        changed();
    }
};
