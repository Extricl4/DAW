#include "Arrangement.h"
#include "Widgets.h"
#include "Dialogs.h"
#include "Core/HitFinder.h"
#include "Waveform.h"

static constexpr int headerH = 15;
static constexpr int edgeGrab = 6;

static bool isAudioClip (const te::Clip& c)    { return dynamic_cast<const te::WaveAudioClip*> (&c) != nullptr; }

//==============================================================================
ClipView::ClipView (ViewState& v, te::Clip& c) : clip (&c), view (v)
{
    setInterceptsMouseClicks (false, false);
    setOpaque (false);
    setAccessible (false);      // the timeline itself is what screen readers and the keyboard deal with
}

namespace
{
    using Waveform::fadeGain;

}

void ClipView::paint (juce::Graphics& g)
{
    // .part: 4 px corners, a #5d6168 edge (white when selected), a 15 px name strip, the waveform or notes below.
    // The body is see-through, so the grid shows under the waveform or notes.
    stale = false;
    auto r = getLocalBounds().toFloat();
    const bool sel = view.isSelected (*clip);
    const bool audio = isAudioClip (*clip);
    juce::Path shape;
    shape.addRoundedRectangle (r, 4.0f);
    // recorded audio is see-through (selected: even more; the white edge and the lighter name strip show it);
    // MIDI parts are solid
    g.setColour (! audio ? (sel ? juce::Colour (0xff383b40) : juce::Colour (0xff2e3135))
                         : sel ? juce::Colour (0x2e3a3d42) : juce::Colour (0x6c2b2e32));
    g.fillPath (shape);
    // the track's colour: a light tint on the body, the name strip in the colour
    auto* owner = clip->getTrack();
    const bool coloured = owner != nullptr && Theme::hasColour (*owner);
    const auto colour = coloured ? owner->getColour() : juce::Colour();
    if (coloured)
    {
        g.setColour (colour.withAlpha (sel ? 0.16f : 0.26f));
        g.fillPath (shape);
    }
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (shape);
        auto head = getLocalBounds().reduced (1, 0).withTrimmedTop (1).withHeight (15);
        if (coloured)
            g.setColour (sel ? colour.brighter (0.25f) : colour.withAlpha (0.9f));
        else
            g.setColour (sel ? juce::Colour (0xe65b6068) : juce::Colour (0xd8454950));
        g.fillRect (head.withY (0).withHeight (16));
        g.setColour (coloured ? Theme::textOn (colour) : Theme::text);
        g.setFont (Theme::font (10.5f, 600));
        auto label = head.reduced (6, 0);
        if (getX() < 0) label.setLeft (juce::jmin (label.getRight() - 20, -getX() + 6));   // the name stays in view when the clip starts off-screen
        g.drawText (clip->getName(), label, juce::Justification::centredLeft, true);

        if (auto* w = dynamic_cast<te::WaveAudioClip*> (clip.get()))
            paintWave (g, *w, getLocalBounds().reduced (1, 1).withTrimmedTop (16).withTrimmedBottom (1));
        else if (auto* m = dynamic_cast<te::MidiClip*> (clip.get()))
            paintNotes (g, *m, juce::Rectangle<int>::leftTopRightBottom (0, 1 + 19, getWidth() + 2, getHeight() - 1 - 5));
    }
    g.setColour (sel ? juce::Colours::white : coloured ? colour.withAlpha (0.75f) : juce::Colour (0xff5d6168));
    g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
}

void ClipView::paintWave (juce::Graphics& g, te::WaveAudioClip& w, juce::Rectangle<int> body)
{
    if (body.getHeight() < 4 || view.session.peaks == nullptr)
        return;

    auto pos = w.getPosition();
    const double len = pos.getLength().inSeconds();
    const double off = pos.getOffset().inSeconds();
    const auto file = w.getPlaybackFile().getFile();
    const bool sel = view.isSelected (w);
    auto* track = w.getTrack();

    Waveform::Style st;
    st.wave = sel ? Theme::waveSel : Theme::wave;
    if (track != nullptr && Theme::hasColour (*track) && ! sel)
        st.wave = track->getColour().interpolatedWith (Theme::waveSel, 0.45f);      // the wave in a light shade of the track's colour
    st.split = getHeight() >= 100 - 7;      // both channels only when the track is tall (100 px; the part is 7 px shorter)
    st.fuller = Waveform::fullerWaves;
    st.height = st.split ? 0.9f : 0.92f;
    st.gainAt = [&w, off] (double fileSec) { return fadeGain (w, fileSec - off); };
    if (! Waveform::draw (g, body, *view.session.peaks, file, off, len, juce::Decibels::decibelsToGain (w.getGainDB()), st))
    {
        // still reading the file: just the centre line for now (it redraws when the waveform is ready)
        g.setColour (Theme::waveMid);
        g.fillRect (body.getX(), body.getCentreY(), body.getWidth(), 1);
    }

    // the hits (each pick / pluck): a dotted line on each attack, to line the playing up with the grid. Shown on the
    // selected track's parts and on any selected part
    if (track != nullptr && (track->itemID == view.selectedTrack || sel) && view.session.hits != nullptr
        && std::abs (w.getSpeedRatio() - 1.0) < 1.0e-6)
        if (auto hits = view.session.hits->hitsFor (file))
            Waveform::drawHits (g, body, *hits, off, len, Theme::hit);

    // fades: the part above the fade curve shaded, the curve itself as a white line (.fades: over the whole clip)
    const auto full = getLocalBounds().toFloat();
    const double fi = juce::jmin (w.getFadeIn().inSeconds(), len), fo = juce::jmin (w.getFadeOut().inSeconds(), len - fi);
    auto curve = [&] (double a, double b)
    {
        juce::Path p;
        for (int k = 0; k <= 20; ++k)
        {
            const double t = a + (b - a) * k / 20.0;
            const float x = full.getX() + (float) (t / juce::jmax (0.001, len)) * full.getWidth();
            const float y = full.getY() + (1.0f - fadeGain (w, t)) * full.getHeight();
            if (k == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        return p;
    };
    auto shadeAbove = [&] (const juce::Path& c, float xa, float xb)
    {
        juce::Path s (c);
        s.lineTo (xb, full.getY());
        s.lineTo (xa, full.getY());
        s.closeSubPath();
        g.setColour (juce::Colour (0x800a0b0c));
        g.fillPath (s);
        g.setColour (Theme::white);
        g.strokePath (c, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };
    const float pxPerSec = full.getWidth() / (float) juce::jmax (0.001, len);
    if (fi > 0) shadeAbove (curve (0.0, fi), full.getX() + (float) fi * pxPerSec, full.getX());
    if (fo > 0) shadeAbove (curve (len - fo, len), full.getRight(), full.getRight() - (float) fo * pxPerSec);

    // the fade handles (.fh): shown on the selected clip
    if (sel)
    {
        auto handle = [&] (float pctX)
        {
            auto x = juce::jlimit (0.0f, full.getWidth() - 9.0f, pctX - 4.0f);
            auto box = juce::Rectangle<float> (x, 2.0f, 9.0f, 9.0f);
            g.setColour (juce::Colour (0xff1f2124));
            g.fillRoundedRectangle (box, 2.0f);
            g.setColour (Theme::white);
            g.drawRoundedRectangle (box.reduced (0.75f), 2.0f, 1.5f);
        };
        handle ((float) fi * pxPerSec);
        handle (full.getWidth() - (float) fo * pxPerSec);
    }
}

void ClipView::paintNotes (juce::Graphics& g, te::MidiClip& m, juce::Rectangle<int> body)
{
    auto& seq = m.getSequence();
    if (seq.getNumNotes() == 0 || body.getHeight() < 6)
        return;

    auto range = seq.getNoteNumberRange();
    const int rows = juce::jmax (8, range.getLength() + 1);
    const float rowH = body.getHeight() / (float) rows;
    const int top = range.getEnd() + (rows - (range.getLength() + 1)) / 2;

    // Notes sit on exactly the same beat scale as the grid behind the clip (.ptbody i: 2 px at least, 6 px at most).
    const double contentStart = m.getContentStartBeat().inBeats();
    const double clipX = view.beatToX (m.getStartBeat().inBeats());
    g.setColour (clip->getTrack() != nullptr && Theme::hasColour (*clip->getTrack())
                     ? clip->getTrack()->getColour().interpolatedWith (Theme::waveSel, 0.25f) : Theme::rec);   // notes in the track's colour
    for (auto* n : seq.getNotes())
    {
        auto x0 = view.beatToX (contentStart + n->getStartBeat().inBeats()) - clipX;
        auto x1 = view.beatToX (contentStart + n->getEndBeat().inBeats()) - clipX;
        if (x1 < 0 || x0 > getWidth()) continue;
        auto y = body.getY() + (top - n->getNoteNumber()) * rowH;
        g.fillRect (juce::Rectangle<float> ((float) x0, y, juce::jmax (2.0f, (float) (x1 - x0) - 1.0f), juce::jlimit (2.0f, 6.0f, rowH)));
    }
}

//==============================================================================
Ruler::Ruler (ViewState& v) : view (v)
{
    setOpaque (true);
}

void Ruler::paint (juce::Graphics& g)
{
    // .ruler: 40 px. Bars (22 px lines), beats (6 px ticks) and bar numbers; the loop strip over them; the tempo row below.
    g.fillAll (Theme::ruler);
    auto& tc = view.session.transport();
    const int w = getWidth(), h = getHeight();

    const double songEnd = view.endBeat();
    const double endPx = view.beatToX (songEnd);
    const int endX = endPx >= w ? w : (int) std::floor (juce::jmax (-2.0, endPx));     // (kept to the screen: whole numbers)
    if (endX < w)
    {
        g.setColour (juce::Colour (0xff1b1c1f));                // after the last bar: nothing
        g.fillRect (juce::jmax (0, endX + 1), 0, w, h);
        g.setColour (juce::Colour (0xff9a9ea4));
        g.fillRect (endX, 0, 1, barsBottom);                     // the song's end
        g.setColour (Theme::rulerLine);
        g.fillRect (juce::jmax (0, endX + 1), h - 1, w, 1);
    }
    juce::Graphics::ScopedSaveState keepIn (g);
    g.reduceClipRegion (0, 0, juce::jmax (0, juce::jmin (w, endX + 1)), h);
    double b = view.barStart (juce::jmax (0.0, view.xToBeat (0)));
    const double end = juce::jmin (view.xToBeat (w), songEnd - 1.0e-6);
    g.setFont (Theme::font (11.5f, 700));
    float lastLabel = -1.0e9f;
    for (int guard = 0; b <= end && guard < 5000; ++guard)
    {
        auto len = view.barLength (b);
        auto x = (float) std::floor (view.beatToX (b));
        g.setColour (juce::Colour (0xff9a9ea4));
        g.fillRect (x, 0.0f, 1.0f, (float) barsBottom);
        auto& sig = view.tempo().getTimeSigAt (te::BeatPosition::fromBeats (b));
        const double beat = 4.0 / juce::jmax (1, sig.denominator.get());
        if (beat * view.pxPerBeat >= 4.0)
        {
            g.setColour (juce::Colour (0xff6a6e74));
            for (double q = beat; q < len - 1e-6; q += beat)
                g.fillRect ((float) std::floor (view.beatToX (b + q)), 0.0f, 1.0f, 6.0f);
        }
        if (x - lastLabel >= 30.0f)
        {
            auto bar = view.tempo().toBarsAndBeats (view.toTime (b)).bars + 1;
            g.setColour (Theme::white);
            g.drawText (juce::String (bar), juce::Rectangle<float> (x + 4.0f, 7.0f, 60.0f, 14.0f), juce::Justification::centredLeft, false);
            lastLabel = x;
        }
        b += len;
    }

    // the loop strip: grey when looping is off, blue when on, with 2 px ends
    auto lr = tc.getLoopRange();
    if (lr.getLength() > te::TimeDuration())
    {
        auto x0 = (float) view.beatToX (view.toBeat (lr.getStart())), x1 = (float) view.beatToX (view.toBeat (lr.getEnd()));
        const bool on = tc.looping;
        g.setColour (on ? juce::Colour (0x4d9fd0ff) : juce::Colour (0x21a0a5ac));
        g.fillRect (juce::Rectangle<float> (x0, 0.0f, x1 - x0, (float) barsBottom));
        g.setColour (on ? Theme::loop : Theme::faint);
        g.fillRect (juce::Rectangle<float> (x0, 0.0f, 2.0f, (float) barsBottom));
        g.fillRect (juce::Rectangle<float> (x1 - 2.0f, 0.0f, 2.0f, (float) barsBottom));
    }

    // the tempo row: one marker per tempo / signature change
    g.setColour (juce::Colour (0xff1b1c1f));
    g.fillRect (0, barsBottom, w, tempoBottom - barsBottom);
    g.setColour (juce::Colour (0xff2c2e32));
    g.fillRect (0, barsBottom, w, 1);
    chips.clear();
    g.setFont (Theme::font (10.0f, 600));
    for (auto& m : view.session.tempoMarks())
    {
        auto x = juce::roundToInt (view.beatToX (m.beat));
        auto text = juce::String (m.bpm, m.bpm == std::floor (m.bpm) ? 0 : 2) + " BPM " + juce::String::fromUTF8 ("\xc2\xb7") + " "
                  + juce::String (m.num) + "/" + juce::String (m.den);
        auto tw = juce::jmin (130, juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), text) + 11 + 2);
        juce::Rectangle<int> chip (x, barsBottom + 2, tw, 13);
        chips.push_back ({ m.beat, chip, m.first });
        if (chip.getRight() < 0 || chip.getX() > w) continue;
        juce::Path p;
        p.addRoundedRectangle ((float) chip.getX(), (float) chip.getY(), (float) chip.getWidth(), (float) chip.getHeight(), 3.0f, 3.0f, false, true, false, true);
        g.setColour (chip.contains (getMouseXYRelative()) ? juce::Colour (0xff3a3d42) : juce::Colour (0xff2e3034));
        g.fillPath (p);
        g.setColour (juce::Colour (0xffc9ccd1));
        g.fillRect (chip.getX(), chip.getY(), 2, chip.getHeight());
        g.setColour (Theme::soft);
        g.drawText (text, chip.withTrimmedLeft (7).withTrimmedRight (4), juce::Justification::centredLeft, true);
    }
    // the marker row: a flag per marker, its name on an amber tab (cut short where the next one starts)
    g.setColour (juce::Colour (0xff18191b));
    g.fillRect (0, tempoBottom, w, h - tempoBottom);
    g.setColour (juce::Colour (0xff2c2e32));
    g.fillRect (0, tempoBottom, w, 1);
    markerChips.clear();
    {
        auto list = view.session.markers();
        g.setFont (Theme::font (10.5f, 600));
        const auto mouse = getMouseXYRelative();
        for (size_t i = 0; i < list.size(); ++i)
        {
            const int x = juce::roundToInt (view.beatToX (list[i].beat));
            const int next = i + 1 < list.size() ? juce::roundToInt (view.beatToX (list[i + 1].beat)) - 3 : x + 400;
            const int tw = juce::jmin (juce::jmax (12, next - x), juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), list[i].name) + 14);
            juce::Rectangle<int> chip (x, tempoBottom + 2, tw, h - tempoBottom - 4);
            markerChips.push_back ({ list[i].state, chip });
            if (chip.getRight() < 0 || chip.getX() > w) continue;
            const bool over = chip.contains (mouse) && isMouseOver();
            const bool grabbed = list[i].state == grabbedMarker;
            const auto amber = juce::Colour (0xffe6b33c);
            juce::Path p;
            p.addRoundedRectangle ((float) chip.getX(), (float) chip.getY(), (float) chip.getWidth(), (float) chip.getHeight(), 3.0f, 3.0f,
                                   false, true, false, true);
            g.setColour (grabbed || over ? amber.brighter (0.2f) : amber.withAlpha (0.9f));
            g.fillPath (p);
            g.setColour (juce::Colour (0xff1c1608));
            if (! (nameBox != nullptr && naming == list[i].state))
                g.drawText (list[i].name, chip.withTrimmedLeft (6).withTrimmedRight (3), juce::Justification::centredLeft, true);
            g.setColour (amber);
            g.fillRect (x, tempoBottom + 1, 1, h - tempoBottom - 1);
        }
    }
    g.setColour (Theme::rulerLine);
    g.fillRect (0, h - 1, w, 1);
}

juce::ValueTree Ruler::markerAt (juce::Point<int> p) const
{
    for (auto it = markerChips.rbegin(); it != markerChips.rend(); ++it)
        if (it->area.contains (p)) return it->state;
    return {};
}

void Ruler::renameMarker (juce::ValueTree m)
{
    if (! m.isValid()) return;
    repaint();                                            // first, so the chip's position is up to date
    juce::Rectangle<int> area;
    for (auto& c : markerChips) if (c.state == m) area = c.area;
    if (area.isEmpty())
        area = { juce::roundToInt (view.beatToX ((double) m.getProperty ("beat"))), tempoBottom + 2, 120, height - tempoBottom - 4 };
    naming = m;
    nameBox = std::make_unique<juce::TextEditor>();
    Theme::setKind (*nameBox, "rn");
    nameBox->setFont (Theme::font (11.5f, 600));
    nameBox->setText (m.getProperty ("name").toString(), false);
    nameBox->setBounds (area.withWidth (juce::jmax (140, area.getWidth())).withY (tempoBottom + 1).withHeight (height - tempoBottom - 2));
    nameBox->setIndents (5, 1);
    addAndMakeVisible (*nameBox);
    auto done = [this] (bool keep)
    {
        if (nameBox == nullptr) return;
        auto text = nameBox->getText();
        auto which = naming;
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<Ruler> (this)]
        {
            if (safe != nullptr) { safe->nameBox.reset(); safe->naming = {}; safe->repaint(); }
        });
        if (keep) view.session.renameMarker (which, text);
    };
    nameBox->onReturnKey = [done] { done (true); };
    nameBox->onFocusLost = [done] { done (true); };
    nameBox->onEscapeKey = [done] { done (false); };
    nameBox->selectAll();
    nameBox->grabKeyboardFocus();
}

void Ruler::markerClick (const juce::MouseEvent& e)
{
    juce::Component::SafePointer<Ruler> safe (this);
    auto m = markerAt (e.getPosition());
    if (e.mods.isPopupMenu())
    {
        const double beat = view.snapBeat (juce::jmax (0.0, view.xToBeat (e.x)));
        juce::PopupMenu menu;
        if (m.isValid())
        {
            menu.addSectionHeader (m.getProperty ("name").toString());
            DButton::addItem (menu, 1, "Go to marker");
            DButton::addItem (menu, 2, juce::String::fromUTF8 ("Rename\xe2\x80\xa6"), Theme::Icons::edit);
            DButton::addItem (menu, 3, "Delete marker", Theme::Icons::trash, true, Theme::sOn);
        }
        else
            DButton::addItem (menu, 4, "Add marker here", Theme::Icons::plus, beat <= view.endBeat());
        menu.showMenuAsync (juce::PopupMenu::Options().withMinimumWidth (200).withTargetScreenArea ({ e.getScreenX(), e.getScreenY(), 1, 1 }),
                            [safe, m, beat] (int r)
        {
            if (safe == nullptr) return;
            auto& s = safe->view.session;
            if (r == 1) s.setPlayhead (safe->view.clampedTime ((double) m.getProperty ("beat")));
            if (r == 2) safe->renameMarker (m);
            if (r == 3) s.removeMarker (m);
            if (r == 4) safe->renameMarker (s.addMarker (beat));
            safe->repaint();
        });
        return;
    }
    if (m.isValid())
    {
        grabbedMarker = m;                            // click: the playhead goes there; drag: the marker moves
        markerBeat0 = (double) m.getProperty ("beat");
        markerMoved = false;
        drag = Drag::marker;
        repaint();
    }
}

void Ruler::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.y < tempoBottom || e.mods.isPopupMenu()) return;
    if (auto m = markerAt (e.getPosition()); m.isValid())
        renameMarker (m);                            // double-click a marker: rename it
    else
    {
        const double beat = view.snapBeat (juce::jmax (0.0, view.xToBeat (e.x)));
        if (beat <= view.endBeat())
            renameMarker (view.session.addMarker (beat));   // double-click the empty row: a new marker, named straight away
    }
}

void Ruler::tempoClick (const juce::MouseEvent& e)
{
    // markers: click to change, right-click for a menu; right-click the empty row to add a change at that bar
    juce::Component::SafePointer<Ruler> safe (this);
    auto refreshAll = [safe] { if (safe != nullptr) { safe->repaint(); safe->view.changed(); } };
    for (auto& c : chips)
        if (c.area.contains (e.getPosition()))
        {
            auto beat = c.beat;
            const bool first = c.first;
            auto area = localAreaToGlobal (c.area);
            if (e.mods.isPopupMenu())
            {
                juce::PopupMenu m;
                m.addSectionHeader ("Bar " + juce::String (view.tempo().toBarsAndBeats (view.toTime (beat)).bars + 1));
                DButton::addItem (m, 1, first ? "Edit the song start" : "Edit tempo change", Theme::Icons::edit);
                if (! first) DButton::addItem (m, 2, "Remove tempo change", Theme::Icons::trash, true, Theme::sOn);
                m.showMenuAsync (juce::PopupMenu::Options().withMinimumWidth (230).withTargetScreenArea ({ e.getScreenX(), e.getScreenY(), 1, 1 }),
                                 [safe, beat, area, refreshAll] (int r)
                                 {
                                     if (safe == nullptr) return;
                                     if (r == 1) Dialogs::showTempoEditor (safe->view.session, beat, false, area, refreshAll);
                                     if (r == 2) { safe->view.session.mark ("Remove tempo change"); safe->view.session.removeTempoMark (beat); refreshAll(); }
                                 });
            }
            else
                Dialogs::showTempoEditor (view.session, beat, false, area, refreshAll);
            return;
        }
    if (e.mods.isPopupMenu())
    {
        auto beat = view.barStart (juce::jmax (0.0, view.xToBeat (e.x)) + 1e-6);
        auto area = localAreaToGlobal (juce::Rectangle<int> ((int) view.beatToX (beat), barsBottom, 10, height - barsBottom));
        juce::PopupMenu m;
        m.addSectionHeader ("Bar " + juce::String (view.tempo().toBarsAndBeats (view.toTime (beat)).bars + 1));
        DButton::addItem (m, 1, "Add tempo change", Theme::Icons::plus);
        m.showMenuAsync (juce::PopupMenu::Options().withMinimumWidth (230).withTargetScreenArea ({ e.getScreenX(), e.getScreenY(), 1, 1 }),
                         [safe, beat, area, refreshAll] (int r)
                         { if (safe != nullptr && r == 1) Dialogs::showTempoEditor (safe->view.session, beat, true, area, refreshAll); });
    }
}

void Ruler::seek (double x)
{
    view.session.setPlayhead (view.clampedTime (view.xToBeat (x)));
}

void Ruler::mouseMove (const juce::MouseEvent& e)
{
    if (e.y < loopH)
    {
        auto lr = view.session.transport().getLoopRange();
        auto xa = view.beatToX (view.toBeat (lr.getStart())), xb = view.beatToX (view.toBeat (lr.getEnd()));
        const bool edge = (e.x >= xa && e.x < xa + 9) || (e.x > xb - 9 && e.x <= xb);
        setMouseCursor (edge ? juce::MouseCursor::LeftRightResizeCursor
                             : (e.x > xa && e.x < xb ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::PointingHandCursor));
    }
    else if (e.y >= tempoBottom)
        setMouseCursor (markerAt (e.getPosition()).isValid() ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    else
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    repaint (0, barsBottom, getWidth(), height - barsBottom);      // chip hover
}

void Ruler::mouseDown (const juce::MouseEvent& e)
{
    auto& tc = view.session.transport();
    grabBeat = view.xToBeat (e.x);
    if (e.y >= tempoBottom)
    {
        drag = Drag::none;
        markerClick (e);
        return;
    }
    if (e.y >= barsBottom)
    {
        drag = Drag::none;
        tempoClick (e);
        return;
    }
    if (e.y < loopH)
    {
        auto lr = tc.getLoopRange();
        loopA0 = view.toBeat (lr.getStart());
        loopB0 = view.toBeat (lr.getEnd());
        auto xa = view.beatToX (loopA0), xb = view.beatToX (loopB0);
        if (e.x >= xa && e.x < xa + 9)      { drag = Drag::loopA; return; }
        if (e.x > xb - 9 && e.x <= xb)      { drag = Drag::loopB; return; }
        if (e.x > xa && e.x < xb)           { drag = Drag::loopMove; return; }
    }
    drag = Drag::scrub;
    tc.setUserDragging (true);
    seek (e.x);
}

void Ruler::mouseDrag (const juce::MouseEvent& e)
{
    auto& tc = view.session.transport();
    auto beat = view.xToBeat (e.x);
    auto setLoop = [&] (double a, double b)
    {
        a = view.snapBeat (a); b = view.snapBeat (b);
        if (b < a) std::swap (a, b);
        if (b - a < 0.25) b = a + juce::jmax (0.25, view.effectiveGrid (a));
        const double songEnd = view.endBeat();                  // the loop stays inside the song
        if (b > songEnd) { a = juce::jmax (0.0, a - (b - songEnd)); b = songEnd; }
        tc.setLoopRange ({ view.toTime (a), view.toTime (b) });
        repaint();
    };

    switch (drag)
    {
        case Drag::scrub:    seek (e.x); break;
        case Drag::loopA:    setLoop (beat, loopB0); break;
        case Drag::loopB:    setLoop (loopA0, beat); break;
        case Drag::loopMove: { auto d = view.snapBeat (loopA0 + (beat - grabBeat)) - loopA0; setLoop (loopA0 + d, loopB0 + d); break; }
        case Drag::marker:
        {
            if (! grabbedMarker.isValid() || (e.getDistanceFromDragStartX() == 0 && ! markerMoved)) break;
            const double to = juce::jlimit (0.0, view.endBeat(), view.snapBeat (markerBeat0 + (beat - grabBeat)));
            if (std::abs (to - (double) grabbedMarker.getProperty ("beat")) > 1.0e-9)
            {
                view.session.moveMarker (grabbedMarker, to, ! markerMoved);    // the whole drag is one undo step
                markerMoved = true;
            }
            break;
        }
        case Drag::none:     break;
    }
}

void Ruler::mouseUp (const juce::MouseEvent& e)
{
    auto& tc = view.session.transport();
    if (drag == Drag::marker)
    {
        if (! markerMoved && grabbedMarker.isValid() && e.getNumberOfClicks() < 2)
            view.session.setPlayhead (view.clampedTime ((double) grabbedMarker.getProperty ("beat")));
        grabbedMarker = {};
        drag = Drag::none;
        repaint();
        return;
    }
    if (drag == Drag::scrub)
        tc.setUserDragging (false);
    else if (! e.mouseWasDraggedSinceMouseDown() && drag != Drag::none)
        seek (e.x);                    // a click in the loop strip moves the playhead, like the rest of the ruler
    drag = Drag::none;
    view.changed();
}

//==============================================================================
void Playhead::paint (juce::Graphics& g)
{
    const float cx = getWidth() * 0.5f;
    g.setColour (view.session.transport().isRecording() ? juce::Colour (0xffff5a52) : Theme::white);
    g.fillRect (std::floor (cx), 0.0f, 1.0f, (float) getHeight());
    juce::Path tri;
    tri.addTriangle (std::floor (cx) - 5.0f, 0.0f, std::floor (cx) + 6.0f, 0.0f, std::floor (cx) + 0.5f, 8.0f);
    g.fillPath (tri);
}

void Playhead::mouseDown (const juce::MouseEvent& e)  { view.session.transport().setUserDragging (true); mouseDrag (e); }
void Playhead::mouseUp (const juce::MouseEvent&)      { view.session.transport().setUserDragging (false); }
void Playhead::mouseDrag (const juce::MouseEvent& e)
{
    auto x = e.getEventRelativeTo (getParentComponent()).position.x;
    view.session.setPlayhead (view.clampedTime (view.xToBeat (x)));
}

//==============================================================================
Lanes::Lanes (ViewState& v) : view (v)
{
    setOpaque (true);
}

te::AudioTrack* Lanes::trackAt (int y) const
{
    return view.session.tracks()[view.trackIndexAt (y)];
}

te::AudioTrack* Lanes::boundaryAbove (int y) const
{
    auto tracks = view.session.tracks();
    int bottom = -view.scrollY;
    for (auto* t : tracks)
    {
        const int rh = view.rowHeight (*t);
        if (rh == 0) continue;                                  // folded away: no edge of its own
        bottom += rh;
        if (std::abs (y - bottom) <= 4)
            return Session::isFolder (*t) ? nullptr : t;        // a folder's slim row isn't resized
    }
    return nullptr;
}

juce::Rectangle<int> Lanes::clipBounds (te::Clip& c) const
{
    auto tracks = view.session.tracks();
    auto* t = dynamic_cast<te::AudioTrack*> (c.getTrack());
    auto idx = tracks.indexOf (t);
    if (idx < 0)
        return {};
    auto r = c.getEditTimeRange();
    auto x0 = view.beatToX (view.toBeat (r.getStart())), x1 = view.beatToX (view.toBeat (r.getEnd()));
    auto top = view.trackTop (idx);
    return juce::Rectangle<int>::leftTopRightBottom ((int) std::floor (x0), top + 3, juce::jmax ((int) std::floor (x0) + 6, (int) std::floor (x1) - 1), top + view.heightOf (*t) - 4);
}

void Lanes::rebuild()
{
    std::map<te::EditItemID, int> existing;            // clip -> where its view is in clipViews
    for (int i = 0; i < clipViews.size(); ++i)
        existing[clipViews.getUnchecked (i)->clip->itemID] = i;

    juce::OwnedArray<ClipView> next;
    for (auto* t : view.session.tracks())
        for (auto* c : t->getClips())
        {
            auto it = existing.find (c->itemID);
            if (it != existing.end() && clipViews.getUnchecked (it->second)->clip.get() == c)
            {
                next.add (clipViews.getUnchecked (it->second));
                clipViews.set (it->second, nullptr, false);    // moved over: no longer owned here
                existing.erase (it);
            }
            else
            {
                auto* cv = next.add (new ClipView (view, *c));
                addAndMakeVisible (cv);
            }
        }
    clipViews.clear();          // whatever is left belongs to deleted clips
    clipViews.swapWith (next);

    // Clips that changed draw themselves again; the rest keep their pictures. A change that isn't inside one clip
    // (tempo, tracks...) redraws them all.
    for (auto* cv : clipViews)
        if (allChanged || changedClips.count (cv->clip->itemID) > 0)
            cv->stale = true;
    if (allChanged) ++lookGeneration;
    allChanged = false;
    changedClips.clear();

    // forget selections of clips that are gone
    for (auto it = view.selectedClips.begin(); it != view.selectedClips.end();)
        it = te::findClipForID (view.session.edit(), *it) == nullptr ? view.selectedClips.erase (it) : std::next (it);

    layoutClips();
    repaint();
}

void Lanes::releaseEdit()
{
    cancelDrag();
    clipViews.clear();
}

std::vector<double> Lanes::hitBeats (te::Clip& c) const
{
    std::vector<double> beats;
    auto* w = dynamic_cast<te::WaveAudioClip*> (&c);
    if (w == nullptr || view.session.hits == nullptr || std::abs (w->getSpeedRatio() - 1.0) > 1.0e-6)
        return beats;
    auto hits = view.session.hits->hitsFor (w->getPlaybackFile().getFile());
    if (hits == nullptr)
        return beats;                       // not known yet (it starts finding them)
    auto pos = w->getPosition();
    const double off = pos.getOffset().inSeconds(), len = pos.getLength().inSeconds(), start = pos.getStart().inSeconds();
    for (auto h : *hits)
        if (h >= off && h <= off + len)
            beats.push_back (view.toBeat (te::TimePosition::fromSeconds (start + h - off)));
    return beats;
}

double Lanes::hitNear (te::Clip& c, int x, int maxPx) const
{
    double best = -1.0, bestDist = maxPx + 0.5;
    for (auto b : hitBeats (c))
        if (auto d = std::abs (view.beatToX (b) - x); d < bestDist) { bestDist = d; best = b; }
    return best;
}

double Lanes::cutBeat (te::Clip* c, int x, double& hitUsed) const
{
    hitUsed = -1.0;
    if (view.snap && c != nullptr)
        if (auto h = hitNear (*c, x, cutRange); h >= 0.0)
        {
            hitUsed = h;
            auto t = view.toTime (h) - te::TimeDuration::fromSeconds (hitLead);
            return juce::jmax (0.0, view.toBeat (juce::jmax (te::TimePosition(), t)));
        }
    return view.snapBeat (view.xToBeat (x));
}

void Lanes::setMark (double& mark, double beat)
{
    if (mark == beat) return;
    for (auto b : { mark, beat })
        if (b >= 0.0)
            repaint ((int) std::floor (view.beatToX (b)) - 2, 0, 5, getHeight());
    mark = beat;
}

void Lanes::mouseExit (const juce::MouseEvent&)
{
    setMark (splitMark, -1.0);
}

void Lanes::cancelDrag()
{
    for (auto* cv : clipViews) cv->preview = {};
    snapAnchor = -1.0;
    setMark (snapMark, -1.0);
    mode = Mode::none;
    dragLane = {};
    dragPoint = -1;
    grabbed = nullptr;
    resizeTarget = {};
    band = {};
    dragged = false;
}

// Everything that changes how a clip looks, apart from where it sits. Each clip keeps a picture of itself and
// is only drawn again when this changes, so scrolling and the moving playhead just reuse the pictures.
juce::int64 Lanes::lookOf (const ClipView& cv) const
{
    return lookOf (cv, cv.clip->getTrack());
}

juce::int64 Lanes::lookOf (const ClipView& cv, const te::Track* track) const
{
    // (mixed in unsigned arithmetic: it wraps around as intended; signed numbers overflowing would be undefined)
    juce::uint64 h = (juce::uint64) lookGeneration;
    auto mix = [&h] (juce::uint64 k, juce::int64 v) { h = h * k + (juce::uint64) v; };
    mix (1000003, juce::roundToInt (view.pxPerBeat * 1000.0));
    mix (1000003, cv.getWidth());
    mix (1000003, cv.getHeight());
    mix (31, view.isSelected (*cv.clip) ? 1 : 0);
    mix (31, track != nullptr && track->itemID == view.selectedTrack ? 1 : 0);
    mix (1000003, track != nullptr ? (juce::int64) track->getColour().getARGB() : 0);      // its colour
    mix (31, cv.preview.isEmpty() ? 0 : 1);
    mix (1000003, juce::jmin (0, cv.getX()));       // the name follows the left edge when the clip starts off-screen
    return (juce::int64) h;
}

void Lanes::layoutClips()
{
    // where each track's row is, worked out once (clip views are grouped by track, so the last match is usually it)
    struct Row { const te::Track* track; int top, height; };
    std::vector<Row> rows;
    {
        int y = -view.scrollY;
        for (auto* t : view.session.tracks())
        {
            rows.push_back ({ t, y, view.heightOf (*t) });
            y += view.rowHeight (*t);
        }
    }
    size_t last = 0;
    auto rowOf = [&] (const te::Track* t) -> const Row*
    {
        if (last < rows.size() && rows[last].track == t) return &rows[last];
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].track == t) { last = i; return &rows[i]; }
        return nullptr;
    };
    auto boundsOf = [&] (te::Clip& c, const te::Track* track) -> juce::Rectangle<int>
    {
        auto* row = rowOf (track);
        if (row == nullptr) return {};
        auto r = c.getEditTimeRange();
        auto x0 = view.beatToX (view.toBeat (r.getStart())), x1 = view.beatToX (view.toBeat (r.getEnd()));
        return juce::Rectangle<int>::leftTopRightBottom ((int) std::floor (x0), row->top + 3, juce::jmax ((int) std::floor (x0) + 6, (int) std::floor (x1) - 1), row->top + row->height - 4);
    };

    const auto vis = getLocalBounds().expanded (200, 0);
    for (auto* cv : clipViews)
    {
        const auto* track = cv->clip->getTrack();
        auto b = cv->preview.isEmpty() ? boundsOf (*cv->clip, track) : cv->preview;
        auto shown = b.getIntersection (vis.withY (b.getY()).withHeight (b.getHeight()));
        if (shown.isEmpty() || b.getBottom() < 0 || b.getY() > getHeight())
        {
            cv->setVisible (false);
            if (cv->getCachedComponentImage() != nullptr) cv->setBufferedToImage (false);   // off-screen clips keep no picture
            continue;
        }
        cv->setVisible (true);
        cv->setBounds (b);

        // keep a picture only for clips about the size of the screen or smaller (a long take zoomed far in would
        // make a huge one, mostly of parts nobody sees)
        const bool buffer = b.getWidth() <= getWidth() + 400 && b.getHeight() <= 1024;
        if (buffer != (cv->getCachedComponentImage() != nullptr))
            cv->setBufferedToImage (buffer);
        if (auto look = lookOf (*cv, track); look != cv->look || cv->stale)
        {
            cv->look = look;
            cv->repaint();
        }
    }
}

// Selection and similar changes often only repaint the timeline: catch clips whose picture is out of date
// before they are drawn, so they are drawn fresh in this same pass.
void Lanes::noteChange (const juce::ValueTree& changed)
{
    for (auto v = changed; v.isValid(); v = v.getParent())
    {
        if (te::Clip::isClipState (v))
        {
            changedClips.insert (te::EditItemID::fromID (v));
            return;
        }
        if (v.hasType (te::IDs::AUTOMATIONCURVE) || v.hasType (te::IDs::PLUGIN) || v.hasType ("OBSMARKERS"))
            return;                 // automation, effects and markers: no clip looks any different
    }
    allChanged = true;
}

void Lanes::refreshLooks()
{
    for (auto* cv : clipViews)
        if (cv->isVisible())
            if (auto look = lookOf (*cv); look != cv->look)
            {
                cv->look = look;
                if (auto* cache = cv->getCachedComponentImage())
                    cache->invalidateAll();
            }
}

void Lanes::paint (juce::Graphics& g)
{
    refreshLooks();
    const int w = getWidth(), h = getHeight();

    // the grid (.grid / .gseg): #222428 with a line on every bar and a fainter one on every beat, all the way down
    g.fillAll (Theme::gridBg);
    auto clip = g.getClipBounds();
    double b = view.barStart (juce::jmax (0.0, view.xToBeat (clip.getX())));
    const double end = juce::jmin (view.xToBeat (clip.getRight()), view.endBeat() - 1.0e-6);
    for (int guard = 0; b <= end && guard < 5000; ++guard)
    {
        auto len = view.barLength (b);
        auto& sig = view.tempo().getTimeSigAt (te::BeatPosition::fromBeats (b));
        const double beat = 4.0 / juce::jmax (1, sig.denominator.get());
        if (beat * view.pxPerBeat >= 4.0)
        {
            g.setColour (Theme::beatLine);
            for (double q = beat; q < len - 1e-6; q += beat)
                g.fillRect ((int) std::floor (view.beatToX (b + q)), 0, 1, h);
        }
        g.setColour (Theme::barLine);
        g.fillRect ((int) std::floor (view.beatToX (b)), 0, 1, h);
        b += len;
    }

    // the markers: a faint dashed amber line down the timeline
    for (auto& m : view.session.markers())
    {
        const int x = (int) std::floor (view.beatToX (m.beat));
        if (x < clip.getX() - 1 || x > clip.getRight()) continue;
        g.setColour (juce::Colour (0x55e6b33c));
        for (int y = clip.getY() - clip.getY() % 6; y < clip.getBottom(); y += 6)
            g.fillRect (x, y, 1, 3);
    }

    // the lanes (.lane): a faint tint on every other one, blue on the selected one, a line under each;
    // the automation lane (.alane) under a track that shows it
    auto tracks = view.session.tracks();
    int y = -view.scrollY;
    for (int i = 0; i < tracks.size(); ++i)
    {
        auto th = view.heightOf (*tracks[i]), rh = view.rowHeight (*tracks[i]);
        if (y + rh > 0 && y < h)
        {
            if (tracks[i]->itemID == view.selectedTrack)  { g.setColour (juce::Colour (0x1a6ea5e6)); g.fillRect (0, y, w, th - 1); }
            else if (i % 2 == 1)                          { g.setColour (juce::Colour (0x03ffffff)); g.fillRect (0, y, w, th - 1); }
            if (Theme::hasColour (*tracks[i]) && ! Session::isFolder (*tracks[i]))
            {
                // the track's colour along its lane
                g.setColour (tracks[i]->getColour().withAlpha (0.06f));
                g.fillRect (0, y, w, th - 1);
            }
            if (auto* f = view.session.folderOf (*tracks[i]))
            {
                // a track in a folder: the folder's colour along its lane too, and a bar at its left edge
                const auto fc = Theme::hasColour (*f) ? f->getColour() : juce::Colour (0xff8a8e94);
                g.setColour (fc.withAlpha (0.05f));
                g.fillRect (0, y, w, th - 1);
            }
            if (Session::kindOf (*tracks[i]) == TrackKind::folder && th > 8)
            {
                // a folder's row: its colour, and where the parts inside it are, at a glance
                const auto col = Theme::hasColour (*tracks[i]) ? tracks[i]->getColour() : juce::Colour (0xff8a8e94);
                g.setColour (col.withAlpha (0.18f));
                g.fillRect (0, y, w, th - 1);
                for (auto* child : view.session.tracksIn (*tracks[i]))
                    for (auto* c : child->getClips())
                    {
                        auto r = c->getEditTimeRange();
                        const float x0 = (float) view.beatToX (view.toBeat (r.getStart())), x1 = (float) view.beatToX (view.toBeat (r.getEnd()));
                        if (x1 < (float) clip.getX() || x0 > (float) clip.getRight()) continue;
                        g.setColour (col.withAlpha (0.6f));
                        g.fillRoundedRectangle (juce::Rectangle<float> (x0, (float) y + 7.0f, juce::jmax (2.0f, x1 - x0 - 1.0f), (float) th - 15.0f), 3.0f);
                    }
            }
            g.setColour (Theme::laneLine);
            g.fillRect (0, y + th - 1, w, 1);
            if (rh > th)
            {
                g.setColour (juce::Colour (0x2e000000));
                g.fillRect (0, y + th, w, rh - th - 1);
                g.setColour (Theme::laneLine);
                g.fillRect (0, y + rh - 1, w, 1);
                paintAuto (g, *tracks[i], { 0, y + th, w, rh - th - 1 });
            }
        }
        y += rh;
    }

    if (dropY >= 0)
    {
        g.setColour (Theme::blue);
        auto idx = view.trackIndexAt (dropY);
        if (idx >= 0) g.drawRect (0, view.trackTop (idx), w, view.heightOf (*tracks[idx]), 1);
        else          g.fillRect (0, juce::jmin (h, y), w, 2);
    }
}

Lanes::AutoLane Lanes::autoLaneAt (juce::Point<int> p) const
{
    auto tracks = view.session.tracks();
    int y = -view.scrollY;
    for (auto* t : tracks)
    {
        auto th = view.heightOf (*t), rh = view.rowHeight (*t);
        if (rh > th && p.y >= y + th && p.y < y + rh - 1)
            return { t, view.autoParamOf (*t), { 0, y + th, getWidth(), rh - th - 1 } };
        y += rh;
    }
    return {};
}

float Lanes::autoY (const AutoLane& l, float v) const
{
    auto n = Session::laneFromValue (*l.param, v);        // volume follows the faders' scale
    return l.area.getBottom() - 6.0f - n * (l.area.getHeight() - 12.0f);
}

float Lanes::autoValue (const AutoLane& l, int y) const
{
    auto n = juce::jlimit (0.0f, 1.0f, (l.area.getBottom() - 6.0f - y) / juce::jmax (1.0f, l.area.getHeight() - 12.0f));
    return Session::valueFromLane (*l.param, n);
}

int Lanes::autoPointAt (const AutoLane& l, juce::Point<int> p) const
{
    if (l.param == nullptr) return -1;
    auto& c = l.param->getCurve();
    for (int i = c.getNumPoints(); --i >= 0;)
    {
        auto x = view.beatToX (view.toBeat (c.getPointTime (i)));
        if (std::abs (x - p.x) <= 7 && std::abs (autoY (l, c.getPointValue (i)) - p.y) <= 7)
            return i;
    }
    return -1;
}

void Lanes::paintAuto (juce::Graphics& g, te::AudioTrack& t, juce::Rectangle<int> area)
{
    AutoLane l { &t, view.autoParamOf (t), area };
    if (l.param == nullptr) return;
    auto& c = l.param->getCurve();
    g.saveState();
    g.reduceClipRegion (area);
    juce::Path line;
    const int n = c.getNumPoints();
    const auto clip = g.getClipBounds().getIntersection (area);
    {
        // .abase: a dashed line at the setting itself (what plays without automation)
        const int yy = juce::roundToInt (autoY (l, l.param->getCurrentExplicitValue()));      // not the curve's value while it plays
        g.setColour (juce::Colour (0xff5a6068));
        for (int x = clip.getX() - clip.getX() % 8; x < clip.getRight(); x += 8)
            g.fillRect (x, yy, 4, 1);
    }
    if (n > 0)
    {
        // Straight stretches are drawn point to point; only curved ones are traced from the engine's own values
        // (so smooth and steps look exactly as they play). Only the points near the visible part are read.
        const float x0 = (float) juce::jmax (area.getX(), clip.getX() - 2), x1 = (float) juce::jmin (area.getRight(), clip.getRight() + 2);
        auto xOf = [&] (int i)   { return (float) view.beatToX (view.toBeat (c.getPointTime (i))); };
        auto yOf = [&] (int i)   { return autoY (l, c.getPointValue (i)); };
        auto yAt = [&] (float x) { return autoY (l, c.getValueAt (view.toTime (view.xToBeat (x)))); };

        int lo = 0, hi = n;                     // the first point at or right of x0
        while (lo < hi) { const int mid = (lo + hi) / 2; if (xOf (mid) < x0) lo = mid + 1; else hi = mid; }
        const int first = juce::jmax (0, lo - 1);

        float px = xOf (first), py = yOf (first);
        if (px > x0) { line.startNewSubPath (x0, py); line.lineTo (px, py); }   // before the first point: its value
        else          line.startNewSubPath (px, py);
        int last = first;
        for (int i = first; i < n - 1 && px <= x1; ++i)
        {
            const float nx = xOf (i + 1), ny = yOf (i + 1);
            if (c.getPointCurve (i) != 0.0f && nx - px >= 3.0f)
            {
                const float a = juce::jmax (px, x0), b = juce::jmin (nx, x1);
                if (a > px) line.lineTo (a, yAt (a));
                for (float x = a + 2.0f; x < b; x += 2.0f)
                    line.lineTo (x, yAt (x));
            }
            line.lineTo (nx, ny);
            px = nx; py = ny; last = i + 1;
        }
        if (px < x1) line.lineTo (x1, py);      // after the last point: its value
        const float lineEnd = juce::jmax (x1, px);

        auto fill = line;
        fill.lineTo (lineEnd, (float) area.getBottom() - 6.0f);
        fill.lineTo (juce::jmin (x0, xOf (first)), (float) area.getBottom() - 6.0f);
        fill.closeSubPath();
        g.setColour (Theme::blue.withAlpha (0.12f));
        g.fillPath (fill);
        g.setColour (Theme::blue);
        g.strokePath (line, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        for (int i = first; i <= last; ++i)
        {
            auto pt = juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ xOf (i), yOf (i) });
            g.setColour (juce::Colour (0xff1d1e20));
            g.fillEllipse (pt);
            g.setColour (Theme::blue);
            g.drawEllipse (pt.reduced (0.75f), 1.5f);
        }
    }
    g.restoreState();
}

//==============================================================================
juce::Rectangle<int> Lanes::liveArea (LiveTake& lt) const
{
    auto tracks = view.session.tracks();
    int idx = -1;
    for (int i = 0; i < tracks.size(); ++i) if (tracks[i]->itemID == lt.track) idx = i;
    if (idx < 0) return {};
    auto& tc = view.session.transport();
    const double punch = lt.thumb != nullptr ? lt.thumb->punchInTime.inSeconds() : lt.punch;
    const double len = lt.thumb != nullptr ? lt.thumb->thumb->getTotalLength()
                                           : juce::jmax (0.0, tc.getPosition().inSeconds() - punch);
    double a = punch, b = punch + len;
    lt.fileStart = 0;
    if (tc.looping)
    {
        // recording round a loop: only the pass being recorded now, from the loop's start
        auto lr = tc.getLoopRange();
        const double ls = lr.getStart().inSeconds(), ll = lr.getLength().inSeconds();
        if (ll > 0.01 && b > lr.getEnd().inSeconds())
        {
            const double since = b - ls;
            const double passes = std::floor (since / ll);
            a = ls;
            b = ls + (since - passes * ll);
            lt.fileStart = (ls - punch) + passes * ll;
        }
    }
    lt.editStart = a;
    const int x0 = (int) std::floor (view.beatToX (view.toBeat (te::TimePosition::fromSeconds (a))));
    const int x1 = (int) std::ceil (view.beatToX (view.toBeat (te::TimePosition::fromSeconds (b))));
    const int top = view.trackTop (idx);
    return juce::Rectangle<int>::leftTopRightBottom (x0, top + 3, juce::jmax (x0 + 2, x1), top + view.heightOf (*tracks[idx]) - 4);
}

void Lanes::updateLiveTakes()
{
    auto& tc = view.session.transport();
    if (! tc.isRecording())
    {
        for (auto& lt : liveTakes) repaint (lt.drawn.expanded (2));
        liveTakes.clear();
        return;
    }

    // which tracks are recording audio right now (and into which file)
    std::vector<LiveTake> now;
    auto& edit = view.session.edit();
    for (auto* t : view.session.tracks())
        for (auto* idi : edit.getEditInputDevices().getDevicesForTargetTrack (*t))
        {
            if (! idi->isRecording (t->itemID))
                continue;
            const auto type = idi->getInputDevice().getDeviceType();
            if (type == te::InputDevice::physicalMidiDevice || type == te::InputDevice::virtualMidiDevice)
            {
                // MIDI: the part being recorded grows with the playhead
                LiveTake lt;
                lt.track = t->itemID;
                lt.punch = idi->getPunchInTime (t->itemID).inSeconds();
                for (auto& old : liveTakes)
                    if (old.track == t->itemID && old.thumb == nullptr) lt.drawn = old.drawn;
                now.push_back (lt);
                continue;
            }
            if (type != te::InputDevice::waveDevice)
                continue;
            auto f = idi->getRecordingFile (t->itemID);
            if (f == juce::File())
                continue;
            LiveTake lt;
            lt.track = t->itemID;
            for (auto& old : liveTakes)
                if (old.track == t->itemID && old.thumb != nullptr && old.thumb->file == f) lt = old;
            if (lt.thumb == nullptr)
                lt.thumb = edit.engine.getRecordingThumbnailManager().getThumbnailFor (f);
            now.push_back (lt);
        }

    // repaint only what grew (and everything when a take moved, started or ended)
    for (auto& old : liveTakes)
    {
        bool kept = false;
        for (auto& lt : now) if (lt.track == old.track) kept = true;
        if (! kept) repaint (old.drawn.expanded (2));
    }
    for (auto& lt : now)
    {
        auto area = liveArea (lt);
        if (area == lt.drawn) continue;
        if (lt.drawn.getX() == area.getX() && lt.drawn.getY() == area.getY() && lt.drawn.getHeight() == area.getHeight() && area.getRight() >= lt.drawn.getRight())
            repaint (area.withLeft (juce::jmax (area.getX(), lt.drawn.getRight() - 8)).expanded (1, 1));
        else
        {
            repaint (lt.drawn.expanded (2));
            repaint (area.expanded (2));
        }
        lt.drawn = area;
    }
    liveTakes = std::move (now);
}

void Lanes::paintLiveTakes (juce::Graphics& g)
{
    for (auto& lt : liveTakes)
    {
        auto area = lt.drawn;
        if (area.isEmpty() || ! g.clipRegionIntersects (area)) continue;
        auto r = area.toFloat();
        // like a part, in record red: the name strip, the waveform growing below it
        g.setColour (Theme::rec.withAlpha (0.16f));
        g.fillRoundedRectangle (r, 4.0f);
        {
            juce::Path head;                            // the name strip: round top corners, square bottom
            head.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), 16.0f, 4.0f, 4.0f, true, true, false, false);
            g.setColour (Theme::rec.withAlpha (0.55f));
            g.fillPath (head);
        }
        {
            // the label is laid out at its full width and cut by the take's edge, so drawing it a strip at a time
            // (as the take grows) always puts the same letters in the same places
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (area);
            g.setColour (Theme::text);
            g.setFont (Theme::font (10.5f, 600));
            g.drawText ("Recording", juce::Rectangle<int> (area.getX() + 6, area.getY(), 200, 16), juce::Justification::centredLeft, false);
        }

        auto body = area.reduced (1, 1).withTrimmedTop (16).withTrimmedBottom (1);
        if (lt.thumb == nullptr)
        {
            g.setColour (Theme::rec);
            g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
            continue;                                   // MIDI: the notes appear when the take ends
        }
        auto* th = lt.thumb->thumb.get();
        const int chans = juce::jmax (1, th->getNumChannels());
        const double secs = th->getTotalLength();
        if (body.getHeight() > 4 && secs > 0.0)
        {
            const float mid = (float) body.getCentreY(), half = body.getHeight() * 0.46f;
            auto fileAt = [&] (int x) { return lt.fileStart + view.toTime (view.xToBeat ((double) x)).inSeconds() - lt.editStart; };
            auto clip = g.getClipBounds().getIntersection (body);
            g.setColour (Theme::wave);
            double t1 = fileAt (clip.getX());
            for (int x = clip.getX(); x < clip.getRight(); ++x)
            {
                const double t0 = t1;
                t1 = fileAt (x + 1);
                if (t1 <= 0.0 || t0 >= secs) continue;
                float lo = 0.0f, hi = 0.0f;
                for (int ch = 0; ch < chans; ++ch)
                {
                    float mn = 0.0f, mx = 0.0f;
                    th->getApproximateMinMax (juce::jmax (0.0, t0), juce::jmin (secs, t1), ch, mn, mx);
                    lo = juce::jmin (lo, mn); hi = juce::jmax (hi, mx);
                }
                auto top = mid - Waveform::shapedLevel (hi, Waveform::fullerWaves) * half, bottom = mid - Waveform::shapedLevel (lo, Waveform::fullerWaves) * half;
                g.fillRect ((float) x, top, 1.0f, juce::jmax (1.0f, bottom - top));
            }
        }
        g.setColour (Theme::rec);
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
    }
}

void Lanes::paintOverChildren (juce::Graphics& g)
{
    {
        // after the last bar: nothing (no grid, no lanes, no clips)
        const int endX = (int) std::floor (view.beatToX (view.endBeat()));
        if (endX < getWidth())
        {
            g.setColour (juce::Colour (0xff1b1c1f));
            g.fillRect (juce::jmax (0, endX + 1), 0, getWidth(), getHeight());
            g.setColour (Theme::barLine);
            g.fillRect (endX, 0, 1, getHeight());
        }
    }
    paintLiveTakes (g);
    auto& tc = view.session.transport();
    if (tc.looping)
    {
        auto lr = tc.getLoopRange();
        auto x0 = (float) view.beatToX (view.toBeat (lr.getStart())), x1 = (float) view.beatToX (view.toBeat (lr.getEnd()));
        g.setColour (Theme::loop.withAlpha (0.06f));
        g.fillRect (x0, 0.0f, x1 - x0, (float) getHeight());
        g.setColour (Theme::loop.withAlpha (0.75f));
        g.fillRect (x0, 0.0f, 1.0f, (float) getHeight());
        g.fillRect (x1 - 1.0f, 0.0f, 1.0f, (float) getHeight());
    }
    if (mode == Mode::box || mode == Mode::drawClip)
    {
        g.setColour (Theme::blue.withAlpha (0.12f));
        g.fillRect (band);
        g.setColour (Theme::blue);
        g.drawRect (band, 1);
    }

    // a hit being snapped (blue), and where the split tool would cut (white)
    auto line = [&] (double beat, juce::Colour c)
    {
        const int x = (int) std::floor (view.beatToX (beat));
        g.setColour (c.withAlpha (0.25f));
        g.fillRect (x - 1, 0, 3, getHeight());
        g.setColour (c);
        g.fillRect (x, 0, 1, getHeight());
    };
    if (snapMark >= 0.0) line (snapMark, Theme::blue);
    if (splitMark >= 0.0 && view.tool == ViewState::Tool::split && mode == Mode::none) line (splitMark, Theme::text);
}

Lanes::Hit Lanes::hitTest (juce::Point<int> p) const
{
    for (int i = clipViews.size(); --i >= 0;)
    {
        auto* cv = clipViews[i];
        if (! cv->isVisible()) continue;
        auto b = cv->getBounds();
        if (! b.contains (p)) continue;
        auto& c = *cv->clip;
        const int lx = p.x - b.getX();
        if (auto* w = dynamic_cast<te::WaveAudioClip*> (&c); w != nullptr && p.y - b.getY() <= headerH && b.getHeight() >= 34)
        {
            auto pxPerSec = b.getWidth() / juce::jmax (0.001, w->getPosition().getLength().inSeconds());
            auto fiX = w->getFadeIn().inSeconds() * pxPerSec, foX = b.getWidth() - w->getFadeOut().inSeconds() * pxPerSec;
            if (view.isSelected (c) && std::abs (lx - fiX) <= 7) return { &c, Mode::fadeIn };
            if (view.isSelected (c) && std::abs (lx - foX) <= 7) return { &c, Mode::fadeOut };
        }
        const int grab = juce::jmin (edgeGrab, b.getWidth() / 4);
        if (lx <= grab)                  return { &c, Mode::trimStart };
        if (lx >= b.getWidth() - grab)   return { &c, Mode::trimEnd };
        return { &c, Mode::move };
    }
    return {};
}

void Lanes::mouseMove (const juce::MouseEvent& e)
{
    using MC = juce::MouseCursor;
    if (boundaryAbove (e.y) != nullptr) { setMouseCursor (MC::UpDownResizeCursor); return; }
    if (auto lane = autoLaneAt (e.getPosition()); lane.param != nullptr)
    {
        setMouseCursor (autoPointAt (lane, e.getPosition()) >= 0 ? MC::DraggingHandCursor : MC::CrosshairCursor);
        return;
    }
    auto hit = hitTest (e.getPosition());
    if (view.tool != ViewState::Tool::split) setMark (splitMark, -1.0);
    switch (view.tool)
    {
        case ViewState::Tool::split:
        {
            setMouseCursor (hit.clip ? MC::IBeamCursor : MC::NormalCursor);
            double unused;
            setMark (splitMark, hit.clip != nullptr ? cutBeat (hit.clip, e.x, unused) : -1.0);
            return;
        }
        case ViewState::Tool::erase: setMouseCursor (hit.clip ? MC::PointingHandCursor : MC::NormalCursor); return;
        case ViewState::Tool::draw:
            if (hit.clip == nullptr) { auto* t = trackAt (e.y); setMouseCursor (t && Session::kindOf (*t) == TrackKind::instrument ? MC::CrosshairCursor : MC::NormalCursor); return; }
            break;
        case ViewState::Tool::select: break;
    }
    switch (hit.mode)
    {
        case Mode::trimStart: case Mode::trimEnd: case Mode::fadeIn: case Mode::fadeOut: setMouseCursor (MC::LeftRightResizeCursor); break;
        case Mode::move:      setMouseCursor (MC::DraggingHandCursor); break;
        default:              setMouseCursor (MC::NormalCursor); break;
    }
}

bool Lanes::fits (te::Clip& c, te::AudioTrack& t) const
{
    // audio goes on audio tracks; MIDI on instrument tracks; never onto a track folded away (it can't be seen)
    if (view.isFoldedAway (t)) return false;
    return isAudioClip (c) ? Session::kindOf (t) == TrackKind::audio : Session::kindOf (t) == TrackKind::instrument;
}

void Lanes::mouseDown (const juce::MouseEvent& e)
{
    downPos = e.getPosition();
    downBeat = view.xToBeat (e.x);
    deltaBeats = 0; trackShift = 0; dragged = false;
    mode = Mode::none;
    grabbed = nullptr;

    auto* track = trackAt (e.y);
    auto hit = hitTest (downPos);

    if (auto lane = autoLaneAt (downPos); lane.param != nullptr && ! e.mods.isPopupMenu() && boundaryAbove (e.y) == nullptr)
    {
        // a click adds a point (or grabs one), dragging moves it, a double-click removes it
        dragLane = lane;
        dragPoint = autoPointAt (lane, downPos);
        view.session.mark ("Automation");
        if (dragPoint < 0)
            dragPoint = lane.param->getCurve().addPoint (view.toTime (view.snapBeat (downBeat)), autoValue (lane, e.y),
                                                         ViewState::curveFor (view.shapeOf (*lane.track)));
        mode = Mode::autoPoint;
        repaint (lane.area);
        return;
    }

    if (e.mods.isPopupMenu())
    {
        if (hit.clip != nullptr && ! view.isSelected (*hit.clip))
        {
            view.selectedClips = { hit.clip->itemID };
            view.changed();
        }
        if (onContextMenu) onContextMenu (e, track, hit.clip);
        return;
    }

    if (auto* t = boundaryAbove (e.y))
    {
        mode = Mode::resizeTrack;
        resizeTarget = t->itemID;
        resizeStart = view.heightOf (*t);
        return;
    }

    // a part clicked: its track is the selected one; empty space clicked with the cursor: nothing is selected
    if (hit.clip != nullptr || view.tool == ViewState::Tool::draw)
    {
        if (track != nullptr && track->itemID != view.selectedTrack)
            view.selectTrack (track);
    }
    else if (view.tool == ViewState::Tool::select && view.selectedTrack.isValid())
        view.selectTrack (nullptr);

    if (view.tool == ViewState::Tool::split && hit.clip != nullptr)
    {
        double unused;
        auto at = view.toTime (cutBeat (hit.clip, downPos.x, unused));
        auto list = view.isSelected (*hit.clip) ? view.selectedClipList() : juce::Array<te::Clip*> { hit.clip };
        view.session.mark ("Split");
        view.session.splitAt (list, at);
        return;
    }
    if (view.tool == ViewState::Tool::erase)
    {
        if (hit.clip != nullptr)
        {
            view.session.mark ("Delete clip");
            view.selectedClips.erase (hit.clip->itemID);
            hit.clip->removeFromParent();
        }
        return;
    }
    if (view.tool == ViewState::Tool::draw && hit.clip == nullptr)
    {
        if (track != nullptr && Session::kindOf (*track) == TrackKind::instrument)
            mode = Mode::drawClip;
        return;
    }

    if (hit.clip == nullptr)
    {
        mode = Mode::box;
        if (! e.mods.isShiftDown() && ! view.selectedClips.empty()) { view.selectedClips.clear(); view.changed(); }
        band = {};
        return;
    }

    grabbed = hit.clip;
    mode = hit.mode;
    if (! view.isSelected (*hit.clip))
    {
        if (! e.mods.isShiftDown()) view.selectedClips.clear();
        view.selectedClips.insert (hit.clip->itemID);
        view.changed();
    }
    if (mode != Mode::move)           // trimming and fades work on the clip that was grabbed
    {
        view.selectedClips = { hit.clip->itemID };
        view.changed();
        if (mode == Mode::fadeIn || mode == Mode::fadeOut)
            view.session.mark ("Fade");       // its own undo step (it would undo together with whatever came before)
    }
    else if (view.snap)
        snapAnchor = hitNear (*hit.clip, downPos.x, grabRange);     // the attack you grabbed it by
}

void Lanes::mouseDrag (const juce::MouseEvent& e)
{
    if (mode == Mode::none) return;
    if (grabbed != nullptr && grabbed->getTrack() == nullptr) { cancelDrag(); layoutClips(); repaint(); return; }   // the clip went away mid-drag (undo)
    if (! dragged && e.getDistanceFromDragStart() < 4) return;     // a small dead zone so clicks never nudge clips
    dragged = true;

    if (mode == Mode::autoPoint && dragLane.param != nullptr && dragPoint >= 0)
    {
        if (dragPoint >= dragLane.param->getCurve().getNumPoints()) { cancelDrag(); return; }
        auto t = view.toTime (view.snapBeat (view.xToBeat (e.x)));
        dragPoint = dragLane.param->getCurve().movePoint (dragPoint, t, autoValue (dragLane, e.y), false);
        repaint (dragLane.area);
        return;
    }

    auto beat = view.xToBeat (e.x);
    switch (mode)
    {
        case Mode::resizeTrack:
            if (auto* t = dynamic_cast<te::AudioTrack*> (te::findTrackForID (view.session.edit(), resizeTarget)))
                view.setHeight (*t, ViewState::snapHeight (resizeStart + e.getDistanceFromDragStartY()));
            return;

        case Mode::box:
        case Mode::drawClip:
        {
            if (mode == Mode::drawClip)
            {
                auto* t = trackAt (downPos.y);
                if (t == nullptr) return;
                auto a = view.barStart (juce::jmin (downBeat, beat));
                auto bEnd = juce::jmax (downBeat, beat);
                auto b = view.barStart (bEnd) + view.barLength (bEnd);
                auto idx = view.session.tracks().indexOf (t);
                band = juce::Rectangle<int>::leftTopRightBottom ((int) view.beatToX (a), view.trackTop (idx) + 2,
                                                                 (int) view.beatToX (b), view.trackTop (idx) + view.heightOf (*t) - 2);
            }
            else
            {
                band = juce::Rectangle<int> (downPos, e.getPosition());
                std::set<te::EditItemID> sel;
                if (e.mods.isShiftDown()) sel = view.selectedClips;
                for (auto* cv : clipViews)
                    if (cv->isVisible() && cv->getBounds().intersects (band))
                        sel.insert (cv->clip->itemID);
                if (sel != view.selectedClips) { view.selectedClips = sel; for (auto* cv : clipViews) cv->repaint(); }
            }
            repaint();
            return;
        }
        default: break;
    }

    if (grabbed == nullptr) return;
    auto r = grabbed->getEditTimeRange();
    const double s0 = view.toBeat (r.getStart()), e0 = view.toBeat (r.getEnd());

    if (mode == Mode::move)
    {
        if (view.snap && snapAnchor < 0.0)
            snapAnchor = hitNear (*grabbed, downPos.x, grabRange);  // the hits may have only just been found
        double mark = -1.0;
        if (view.snap && snapAnchor >= 0.0)
        {
            mark = view.snapBeat (snapAnchor + (beat - downBeat));   // the hit lands on the grid
            deltaBeats = mark - snapAnchor;
        }
        else
            deltaBeats = view.snapBeat (s0 + (beat - downBeat)) - s0;
        if (s0 + deltaBeats < 0) { deltaBeats = -s0; mark = -1.0; }
        {
            double lastEnd = e0;                                     // nothing goes past the song's end
            for (auto* c : view.selectedClipList()) lastEnd = juce::jmax (lastEnd, view.toBeat (c->getEditTimeRange().getEnd()));
            const double room = view.endBeat() - lastEnd;
            if (deltaBeats > room) { deltaBeats = juce::jmax (juce::jmin (0.0, deltaBeats), room); mark = -1.0; }
        }
        setMark (snapMark, mark);
        auto tracks = view.session.tracks();
        int from = tracks.indexOf (dynamic_cast<te::AudioTrack*> (grabbed->getTrack()));
        int to = view.trackIndexAt (e.y);
        if (to < 0) to = e.y < 0 ? 0 : tracks.size() - 1;
        trackShift = from >= 0 ? to - from : 0;
        // only shift when every selected clip lands on a track it belongs on
        for (auto* c : view.selectedClipList())
        {
            auto i = tracks.indexOf (dynamic_cast<te::AudioTrack*> (c->getTrack())) + trackShift;
            if (i < 0 || i >= tracks.size() || ! fits (*c, *tracks[i])) { trackShift = 0; break; }
        }
    }
    else if (mode == Mode::trimStart || mode == Mode::trimEnd)
    {
        double minLen = juce::jmax (1.0 / 64.0, view.snap ? view.effectiveGrid (s0) : 1.0 / 64.0);
        if (mode == Mode::trimStart)
        {
            double lo = 0.0;
            if (auto* w = dynamic_cast<te::WaveAudioClip*> (grabbed.get()))
                lo = view.toBeat (w->getPosition().getStartOfSource());         // can't crop past the start of the file
            double used;
            const auto want = cutBeat (grabbed.get(), e.x, used);
            deltaBeats = juce::jlimit (juce::jmin (juce::jmax (0.0, lo), s0), juce::jmax (s0, e0 - minLen), want) - s0;   // never before 0 or the file start
            setMark (snapMark, std::abs (s0 + deltaBeats - want) < 1.0e-9 ? used : -1.0);
        }
        else
        {
            double hi = 1.0e9;
            if (auto* w = dynamic_cast<te::WaveAudioClip*> (grabbed.get()))
                hi = view.toBeat (w->getPosition().getStartOfSource() + w->getSourceLength());   // or past its end
            hi = juce::jmin (hi, juce::jmax (e0, view.endBeat()));                                  // or the song's end
            double used;
            const auto want = cutBeat (grabbed.get(), e.x, used);
            deltaBeats = juce::jlimit (juce::jmin (e0, s0 + minLen), juce::jmax (e0, hi), want) - e0;
            setMark (snapMark, std::abs (e0 + deltaBeats - want) < 1.0e-9 ? used : -1.0);
        }
    }
    else if (mode == Mode::fadeIn || mode == Mode::fadeOut)
    {
        if (auto* w = dynamic_cast<te::WaveAudioClip*> (grabbed.get()))
        {
            auto t = view.toTime (beat);
            auto len = r.getLength();
            auto f = mode == Mode::fadeIn ? t - r.getStart() : r.getEnd() - t;
            auto other = mode == Mode::fadeIn ? w->getFadeOut() : w->getFadeIn();
            f = juce::jlimit (te::TimeDuration(), juce::jmax (te::TimeDuration(), len - other), f);
            if (mode == Mode::fadeIn) w->setFadeIn (f); else w->setFadeOut (f);
            for (auto* cv : clipViews) if (cv->clip == grabbed) cv->repaint();
        }
        return;
    }
    updatePreviews();
}

void Lanes::updatePreviews()
{
    auto tracks = view.session.tracks();
    for (auto* cv : clipViews)
    {
        cv->preview = {};
        if (mode == Mode::move && view.isSelected (*cv->clip))
        {
            auto b = clipBounds (*cv->clip);
            auto dx = (int) std::round (deltaBeats * view.pxPerBeat);
            int dy = 0;
            if (trackShift != 0)
            {
                auto from = tracks.indexOf (dynamic_cast<te::AudioTrack*> (cv->clip->getTrack()));
                auto to = from + trackShift;
                if (from >= 0 && tracks[to] != nullptr)
                {
                    dy = view.trackTop (to) - view.trackTop (from);
                    b.setHeight (view.heightOf (*tracks[to]) - 4);
                }
            }
            cv->preview = b.translated (dx, dy);
        }
        else if ((mode == Mode::trimStart || mode == Mode::trimEnd) && cv->clip == grabbed)
        {
            auto b = clipBounds (*cv->clip);
            auto d = (int) std::round (deltaBeats * view.pxPerBeat);
            cv->preview = mode == Mode::trimStart ? b.withLeft (b.getX() + d) : b.withRight (b.getRight() + d);
        }
    }
    layoutClips();
}

void Lanes::mouseUp (const juce::MouseEvent& e)
{
    if (mode == Mode::move && ! dragged && grabbed != nullptr && ! e.mods.isShiftDown())
    {
        view.selectedClips = { grabbed->itemID };          // a plain click on one of several selected clips keeps just that one
        view.changed();
    }
    else if (mode == Mode::move && ! dragged && grabbed != nullptr && e.mods.isShiftDown() && view.selectedClips.size() > 1)
    {
        view.selectedClips.erase (grabbed->itemID);
        view.changed();
    }

    if (dragged && (grabbed == nullptr || grabbed->getTrack() != nullptr))
        commit();

    cancelDrag();
    layoutClips();
    repaint();
}

void Lanes::commit()
{
    auto& s = view.session;
    auto tracks = s.tracks();
    switch (mode)
    {
        case Mode::move:
        {
            if (deltaBeats == 0.0 && trackShift == 0) return;
            const bool copy = juce::ModifierKeys::currentModifiers.isAltDown();
            s.mark (copy ? "Copy clips" : "Move clips");
            std::set<te::EditItemID> newSel;
            for (auto* c : view.selectedClipList())
            {
                if (c->getTrack() == nullptr) continue;
                te::Clip::Ptr target = c;
                if (copy)
                    target = te::duplicateClip (*c);
                if (target == nullptr) continue;
                auto r = c->getEditTimeRange();
                auto newStart = view.toTime (view.toBeat (r.getStart()) + deltaBeats);
                if (trackShift != 0)
                {
                    auto to = tracks.indexOf (dynamic_cast<te::AudioTrack*> (c->getTrack())) + trackShift;
                    if (auto* dest = tracks[to])
                        target->moveTo (*dest);
                }
                target->setStart (newStart, false, true);
                newSel.insert (target->itemID);
            }
            view.selectedClips = newSel;
            view.changed();
            break;
        }
        case Mode::trimStart:
        case Mode::trimEnd:
        {
            if (grabbed == nullptr || deltaBeats == 0.0) return;
            s.mark ("Trim clip");
            auto r = grabbed->getEditTimeRange();
            if (mode == Mode::trimStart) grabbed->setStart (view.toTime (view.toBeat (r.getStart()) + deltaBeats), true, false);
            else                         grabbed->setEnd (view.toTime (view.toBeat (r.getEnd()) + deltaBeats), true);
            break;
        }
        case Mode::drawClip:
        {
            auto* t = trackAt (downPos.y);
            if (t == nullptr || band.isEmpty()) return;
            s.mark ("New MIDI clip");
            auto a = view.toTime (view.xToBeat (band.getX())), b = view.toTime (view.xToBeat (band.getRight()));
            if (auto* clip = s.createMidiClip (*t, { a, b }))
            {
                view.selectedClips = { clip->itemID };
                if (onOpenClip) onOpenClip (*clip);
            }
            break;
        }
        default: break;
    }
}

void Lanes::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (auto lane = autoLaneAt (e.getPosition()); lane.param != nullptr)
    {
        auto i = autoPointAt (lane, e.getPosition());
        if (i >= 0)
        {
            view.session.mark ("Remove automation point");
            lane.param->getCurve().removePoint (i);
            repaint (lane.area);
        }
        return;
    }
    auto hit = hitTest (e.getPosition());
    if (hit.clip != nullptr)
    {
        if (onOpenClip) onOpenClip (*hit.clip);
        return;
    }
    if (auto* t = trackAt (e.y); t != nullptr && Session::kindOf (*t) == TrackKind::instrument && view.tool != ViewState::Tool::erase)
    {
        auto a = view.barStart (view.xToBeat (e.x));
        view.session.mark ("New MIDI clip");
        if (auto* clip = view.session.createMidiClip (*t, { view.toTime (a), view.toTime (a + view.barLength (a)) }))
        {
            view.selectedClips = { clip->itemID };
            if (onOpenClip) onOpenClip (*clip);
        }
    }
}

//==============================================================================
bool Lanes::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (view.session.canImport (juce::File (f)))
            return true;
    return false;
}

void Lanes::fileDragMove (const juce::StringArray&, int, int y)
{
    if (dropY != y) { dropY = y; repaint(); }
}

void Lanes::filesDropped (const juce::StringArray& files, int x, int y)
{
    dropY = -1;
    auto& s = view.session;
    s.mark ("Import files");
    auto* track = trackAt (y);
    auto at = view.toTime (view.snapBeat (view.xToBeat (x)));
    std::set<te::EditItemID> sel;

    for (auto& path : files)
    {
        juce::File f (path);
        if (! s.canImport (f) || at >= view.endTime()) continue;          // (nothing goes after the song's end)
        const auto kind = f.hasFileExtension ("mid;midi") ? TrackKind::instrument : TrackKind::audio;
        auto* t = track;
        if (t == nullptr || Session::kindOf (*t) != kind)       // below the tracks, or the wrong kind: a new track per file
        {
            t = s.addTrack (kind, -1, f.getFileNameWithoutExtension());
            if (t != nullptr && track != nullptr && Session::kindOf (*track) == TrackKind::folder)
                s.putInFolder (*t, *track, false);              // dropped on a folder: into the folder
        }
        if (t == nullptr) continue;
        if (auto* clip = s.importFile (f, *t, at))
        {
            sel.insert (clip->itemID);
            if (track != nullptr && t == track)
                at = clip->getEditTimeRange().getEnd();        // several files on one track go one after another
        }
    }
    view.selectedClips = sel;
    view.changed();
    repaint();
}

bool Lanes::isInterestedInDragSource (const SourceDetails& d)
{
    return d.description.toString().startsWith ("plugin:");
}

void Lanes::itemDropped (const SourceDetails& d)
{
    if (onPluginDropped)
        onPluginDropped (d.description.toString().fromFirstOccurrenceOf ("plugin:", false, false), trackAt (d.localPosition.y));
}

//==============================================================================
ArrangeView::ArrangeView (ViewState& v)
    : view (v), vblank (this, [this] { onFrame(); })
{
    addAndMakeVisible (lanes);
    addAndMakeVisible (ruler);
    addAndMakeVisible (playhead);
    addAndMakeVisible (hbar);
    addAndMakeVisible (vbar);
    hbar.addListener (this);
    vbar.addListener (this);
    hbar.setAutoHide (false);
    vbar.setAutoHide (false);
    view.addChangeListener (this);
}

ArrangeView::~ArrangeView()
{
    view.removeChangeListener (this);
    if (watched.isValid()) watched.removeListener (this);
}

void ArrangeView::releaseEdit()
{
    cancelPendingUpdate();
    if (watched.isValid()) watched.removeListener (this);
    watched = {};
    lanes.releaseEdit();
}

void ArrangeView::editChanged()
{
    if (watched.isValid()) watched.removeListener (this);
    watched = view.session.edit().state;
    watched.addListener (this);
    lanes.noteChange ({});      // a different project: everything is new
    lanes.rebuild();
    resized();
}

void ArrangeView::valueTreePropertyChanged (juce::ValueTree& t, const juce::Identifier&)
{
    // a setting changed (a fader): an automation lane's dashed line sits at the setting's value
    if (t.hasType (te::IDs::PLUGIN))
    {
        if (! view.autoShown.empty()) lanes.repaint();
        return;
    }
    // Playback writes the transport position many times a second; that must not rebuild the timeline.
    if (t.hasType (te::IDs::TRANSPORT) || t.hasType (te::IDs::INPUTDEVICES)
        || t.hasType (te::IDs::INPUTDEVICE) || t.hasType (te::IDs::INPUTDEVICEINSTANCE) || t.hasType (te::IDs::INPUTDEVICEDESTINATION))
        return;
    lanes.noteChange (t);
    triggerAsyncUpdate();
}

void ArrangeView::valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree& child)
{
    if (! te::Clip::isClipState (child)) lanes.noteChange (parent);   // a new clip simply gets a new view
    triggerAsyncUpdate();
}

void ArrangeView::valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree& child, int)
{
    if (! te::Clip::isClipState (child)) lanes.noteChange (parent);
    triggerAsyncUpdate();
}

void ArrangeView::valueTreeChildOrderChanged (juce::ValueTree& parent, int, int)
{
    lanes.noteChange (parent);
    triggerAsyncUpdate();
}

void ArrangeView::handleAsyncUpdate()
{
    view.refreshFolders();
    // a tempo or time signature change moves where bar 300 ends: the view and a stopped playhead stay inside
    view.clampScroll();
    {
        auto& tc = view.session.transport();
        if (! tc.isPlaying() && ! tc.isRecording() && tc.getPosition() > view.endTime())
            view.session.setPlayhead (view.endTime());
    }
    lanes.rebuild();
    ruler.repaint();
    updateScrollBars();
    if (onRebuilt) onRebuilt();
}

void ArrangeView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    lanes.repaint();            // first: then moving each clip adds nothing new to what has to be redrawn
    lanes.layoutClips();
    ruler.repaint();
    updateScrollBars();
    lastHeadX = -1;
    onFrame();
}

void ArrangeView::resized()
{
    auto r = getLocalBounds();
    const int sb = 10;
    hbar.setBounds (r.removeFromBottom (sb).withTrimmedRight (sb));
    vbar.setBounds (r.removeFromRight (sb).withTrimmedTop (Ruler::height));
    ruler.setBounds (r.removeFromTop (Ruler::height));
    lanes.setBounds (r);
    playhead.rulerHeight = Ruler::height;
    updateScrollBars();
    lastHeadX = -1;
    onFrame();
}

void ArrangeView::updateScrollBars()
{
    if (lanes.getWidth() <= 0) return;
    view.lanesWidth = lanes.getWidth();
    view.clampScroll();
    auto visibleBeats = lanes.getWidth() / view.pxPerBeat;
    auto total = juce::jmax (view.endBeat(), view.scrollBeats + visibleBeats);
    hbar.setRangeLimits (0.0, total, juce::dontSendNotification);
    hbar.setCurrentRange (view.scrollBeats, visibleBeats, juce::dontSendNotification);

    auto content = view.totalHeight() + 120;
    vbar.setRangeLimits (0.0, juce::jmax (content, view.scrollY + lanes.getHeight()), juce::dontSendNotification);
    vbar.setCurrentRange (view.scrollY, lanes.getHeight(), juce::dontSendNotification);
}

void ArrangeView::scrollBarMoved (juce::ScrollBar* bar, double start)
{
    if (bar == &hbar) view.scrollBeats = juce::jmax (0.0, start);
    else              view.scrollY = juce::jmax (0, (int) start);
    view.changed();
}

void ArrangeView::handleWheel (ViewState& view, const juce::MouseEvent& e, const juce::MouseWheelDetails& w, juce::Component& lanesComp)
{
    auto pos = e.getEventRelativeTo (&lanesComp).position;
    auto delta = std::abs (w.deltaY) >= std::abs (w.deltaX) ? w.deltaY : w.deltaX;
    if (w.isReversed) delta = -delta;

    if (e.mods.isCommandDown())                  // Ctrl + wheel: zoom in time around the mouse
    {
        view.zoomAround (std::exp (delta * 1.4), pos.x);
    }
    else if (e.mods.isShiftDown())               // Shift + wheel: taller or shorter tracks, keeping the track under the mouse in place
    {
        auto contentY = pos.y + view.scrollY;
        auto before = (double) juce::jmax (1, view.totalHeight());
        view.scaleHeights (std::exp (delta * 1.2));
        auto ratio = view.totalHeight() / before;
        view.scrollY = juce::jmax (0, (int) std::round (contentY * ratio - pos.y));
        view.changed();
    }
    else if (e.mods.isAltDown() || std::abs (w.deltaX) > std::abs (w.deltaY))   // Alt + wheel or sideways swipe: scroll in time
    {
        view.scrollBeats = juce::jmax (0.0, view.scrollBeats - delta * 300.0 / view.pxPerBeat);
        view.changed();
    }
    else                                          // wheel: scroll through the tracks
    {
        auto maxY = juce::jmax (0, view.totalHeight() + 120 - lanesComp.getHeight());
        view.scrollY = juce::jlimit (0, maxY, view.scrollY - (int) std::round (delta * 360.0));
        view.changed();
    }
}

void ArrangeView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    handleWheel (view, e, w, lanes);
}

void ArrangeView::mouseMagnify (const juce::MouseEvent& e, float scale)
{
    view.zoomAround (scale, e.getEventRelativeTo (&lanes).position.x);
}

void ArrangeView::zoomToFit()
{
    auto songBeats = juce::jlimit (16.0, view.endBeat(), view.toBeat (te::toPosition (view.session.edit().getLength())));
    view.pxPerBeat = juce::jlimit (ViewState::minZoom, ViewState::maxZoom, (lanes.getWidth() - 30) / songBeats);
    view.scrollBeats = 0;
    view.changed();
}

void ArrangeView::scrollToPlayhead()
{
    auto beat = view.toBeat (view.session.transport().getPosition());
    view.scrollBeats = juce::jmax (0.0, beat - lanes.getWidth() / view.pxPerBeat * 0.25);
    view.changed();
}

void ArrangeView::onFrame()
{
    lanes.updateLiveTakes();
    auto& tc = view.session.transport();
    auto beat = view.toBeat (tc.getPosition());
    auto x = view.beatToX (beat);

    if (view.follow && tc.isPlaying() && lanes.getWidth() > 0 && (x > lanes.getWidth() * 0.92 || x < 0))
    {
        const auto want = juce::jlimit (0.0, view.maxScroll(), beat - lanes.getWidth() / view.pxPerBeat * 0.08);   // page along
        if (std::abs (want - view.scrollBeats) > 1.0e-9)                          // (near the end there's nowhere to go)
        {
            view.scrollBeats = want;
            view.changed();
            return;
        }
    }

    auto px = std::round (x);
    if (px == lastHeadX) return;
    lastHeadX = px;
    const bool show = x >= -5 && x <= lanes.getWidth() + 5;
    playhead.setVisible (show);
    if (show)
        playhead.setBounds ((int) px - 4 + lanes.getX(), 0, 9, lanes.getBottom());
}
