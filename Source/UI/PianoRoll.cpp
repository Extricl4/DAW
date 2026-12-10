#include "PianoRoll.h"

static bool isBlack (int n)    { n %= 12; return n == 1 || n == 3 || n == 6 || n == 8 || n == 10; }

PianoRoll::PianoRoll (ViewState& v) : view (v), vblank (this, [this]
{
    // the playhead line: only the two thin strips it leaves and enters are repainted
    if (clip == nullptr) return;
    auto b = view.toBeat (view.session.transport().getPosition()) - contentStart();
    if (std::abs (b - headBeat) * zoom < 0.5) return;
    auto g = gridArea();
    auto oldX = beatToX (headBeat), newX = beatToX (b);
    headBeat = b;
    repaint (oldX - 1, g.getY() - rulerH, 3, g.getHeight() + rulerH);
    repaint (newX - 1, g.getY() - rulerH, 3, g.getHeight() + rulerH);
})
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    for (auto* b : { &selTool, &drawTool, &eraseTool, &hearBtn, &popBtn })
        addAndMakeVisible (b);
    popBtn.setTooltip ("Open the piano roll in its own window (or put it back)");
    popBtn.onClick = [this] { if (onPopOut) onPopOut(); };
    selTool.setTooltip ("Cursor: select, move and resize notes");
    drawTool.setTooltip ("Pencil: click to add a note, drag to set its length");
    eraseTool.setTooltip ("Eraser: click or drag over notes to remove them");
    hearBtn.setTooltip ("Hear notes while editing");
    auto setTool = [this] (Tool t) { tool = t; selTool.setLit (t == Tool::select); drawTool.setLit (t == Tool::draw); eraseTool.setLit (t == Tool::erase); };
    selTool.onClick = [setTool] { setTool (Tool::select); };
    drawTool.onClick = [setTool] { setTool (Tool::draw); };
    eraseTool.onClick = [setTool] { setTool (Tool::erase); };
    hearBtn.onClick = [this] { hear = ! hear; hearBtn.setLit (hear); };
    setTool (Tool::select);
    hearBtn.setLit (hear);
    view.addChangeListener (this);
}

PianoRoll::~PianoRoll()
{
    view.removeChangeListener (this);
    if (watched.isValid()) watched.removeListener (this);
}

void PianoRoll::setClip (te::MidiClip* c)
{
    if (watched.isValid()) watched.removeListener (this);
    clip = c;
    selected.clear();
    watched = c != nullptr ? c->state : juce::ValueTree();
    if (watched.isValid()) watched.addListener (this);
    view.pianoClip = c != nullptr ? c->itemID : te::EditItemID();
    needsFit = c != nullptr;
    if (needsFit && gridArea().getWidth() > 100) { fit(); needsFit = false; }
    repaint();
}

void PianoRoll::fit()
{
    auto g = gridArea();
    auto len = clip->getLengthInBeats().inBeats();
    zoom = juce::jlimit (8.0, 400.0, (g.getWidth() - 20) / juce::jmax (1.0, len));
    scroll = clip->getStartBeat().inBeats() - contentStart();
    auto range = clip->getSequence().getNoteNumberRange();
    const int rows = juce::jmax (1, g.getHeight() / rowH);
    auto centre = clip->getSequence().getNumNotes() > 0 ? (range.getStart() + range.getEnd()) / 2 : 54;
    topNote = juce::jlimit (juce::jlimit (0, 127, rows - 1), 127, centre + rows / 2);
}

double PianoRoll::contentStart() const
{
    return clip != nullptr ? clip->getContentStartBeat().inBeats() : 0.0;
}

juce::Rectangle<int> PianoRoll::gridArea() const
{
    return getLocalBounds().withTrimmedTop (barH + rulerH).withTrimmedLeft (keyW).withTrimmedBottom (velH + 4);
}

juce::Rectangle<int> PianoRoll::velArea() const
{
    return getLocalBounds().removeFromBottom (velH).withTrimmedLeft (keyW);
}

PianoRoll::FastSelection::FastSelection (const PianoRoll& r) : roll (r)
{
    if (r.fastSel != nullptr || r.clip == nullptr || r.selected.size() < 16)
        return;                                       // already worked out, or so few that searching is just as quick
    // notes are matched by pitch and start first, then by identity
    auto spot = [] (const juce::ValueTree& v)
    {
        return std::hash<double>() ((double) v.getProperty (te::IDs::b)) ^ ((size_t) (int) v.getProperty (te::IDs::p) * (size_t) 0x9e3779b97f4a7c15ull);
    };
    std::unordered_multimap<size_t, int> bySpot;
    bySpot.reserve ((size_t) r.selected.size());
    for (int i = 0; i < r.selected.size(); ++i)
        bySpot.emplace (spot (r.selected.getReference (i)), i);
    for (auto* n : r.clip->getSequence().getNotes())
    {
        auto range = bySpot.equal_range (spot (n->state));
        for (auto it = range.first; it != range.second; ++it)
            if (r.selected.getReference (it->second) == n->state) { notes.insert (n); break; }
    }
    r.fastSel = &notes;
    active = true;
}

PianoRoll::FastSelection::~FastSelection()
{
    if (active) roll.fastSel = nullptr;
}

te::MidiNote* PianoRoll::find (const juce::ValueTree& s) const
{
    if (clip != nullptr)
        for (auto* n : clip->getSequence().getNotes())
            if (n->state == s) return n;
    return nullptr;
}

juce::Array<te::MidiNote*> PianoRoll::selectedNotes() const
{
    juce::Array<te::MidiNote*> list;
    FastSelection fast (*this);
    if (clip != nullptr)
        for (auto* n : clip->getSequence().getNotes())
            if (isSel (*n)) list.add (n);
    return list;
}

juce::Rectangle<int> PianoRoll::noteRect (te::MidiNote& n) const
{
    double s = n.getStartBeat().inBeats(), l = n.getLengthBeats().inBeats();
    int p = n.getNoteNumber();
    if (isSel (n) && mode == Mode::move)   { s += dBeat; p += dPitch; }
    if (isSel (n) && mode == Mode::resize) { l = juce::jmax (step() * 0.25, l + dLen); }
    auto x0 = beatToX (s), x1 = beatToX (s + l);
    return { x0, noteToY (p) + 1, juce::jmax (3, x1 - x0 - 1), rowH - 2 };
}

te::MidiNote* PianoRoll::noteAt (juce::Point<int> p, bool& onEdge) const
{
    onEdge = false;
    if (clip == nullptr) return nullptr;
    FastSelection fast (*this);
    auto& notes = clip->getSequence().getNotes();
    for (int i = notes.size(); --i >= 0;)
    {
        auto r = noteRect (*notes[i]);
        if (r.expanded (0, 1).contains (p))
        {
            onEdge = p.x >= r.getRight() - juce::jmin (6, r.getWidth() / 3);
            return notes[i];
        }
    }
    return nullptr;
}

void PianoRoll::play (int note, int vel)
{
    if (! hear || clip == nullptr || note == lastHeard) return;
    lastHeard = note;
    if (auto* t = dynamic_cast<te::AudioTrack*> (clip->getTrack()))
        t->playGuideNote (note, te::MidiChannel (1), vel, true, false, true);
}

void PianoRoll::resized()
{
    if (needsFit && clip != nullptr && gridArea().getWidth() > 100) { fit(); needsFit = false; }
    auto r = getLocalBounds().removeFromTop (barH).reduced (8, 6);
    for (auto* b : { &selTool, &drawTool, &eraseTool })
    {
        b->setBounds (r.removeFromLeft (26));
        r.removeFromLeft (2);
    }
    r.removeFromLeft (10);
    hearBtn.setBounds (r.removeFromLeft (26));
    popBtn.setBounds (r.removeFromRight (26));
}

void PianoRoll::quantize()
{
    if (clip == nullptr) return;
    auto list = selectedNotes();
    if (list.isEmpty()) for (auto* n : clip->getSequence().getNotes()) list.add (n);
    if (list.isEmpty()) return;
    view.session.mark ("Quantize");
    auto g = view.grid > 0 ? view.grid : 0.25;
    for (auto* n : list)
        n->setStartAndLength (te::BeatPosition::fromBeats (std::round (n->getStartBeat().inBeats() / g) * g), n->getLengthBeats(), um());
}

void PianoRoll::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
    auto grid = gridArea();
    g.setColour (Theme::line);
    g.fillRect (0, barH - 1, getWidth(), 1);

    if (clip == nullptr)
        return;                                  // nothing open: an empty editor, no text

    // ---- rows and keyboard
    g.saveState();
    g.reduceClipRegion (grid.withLeft (0));
    for (int n = topNote; noteToY (n) < grid.getBottom() && n >= 0; --n)
    {
        auto y = noteToY (n);
        g.setColour (isBlack (n) ? juce::Colour (0xff1c1d1f) : juce::Colour (0xff222326));
        g.fillRect (grid.getX(), y, grid.getWidth(), rowH);
        g.setColour (n % 12 == 0 ? Theme::line2 : juce::Colour (0xff2a2c2f));
        g.fillRect (grid.getX(), y + rowH - 1, grid.getWidth(), 1);

        // keys
        auto key = juce::Rectangle<int> (0, y, keyW, rowH);
        g.setColour (isBlack (n) ? juce::Colour (0xff17181a) : juce::Colour (0xffd8dadd));
        g.fillRect (key.withTrimmedBottom (1));
        if (n % 12 == 0)
        {
            g.setColour (Theme::dark);
            g.setFont (Theme::ui (10.0f, true));
            g.drawText ("C" + juce::String (n / 12 - 2), key.withTrimmedRight (4), juce::Justification::centredRight, false);
        }
    }
    g.restoreState();

    // ---- beat grid and the clip's extent
    g.saveState();
    g.reduceClipRegion (grid.withTop (grid.getY() - rulerH));
    const double first = std::floor (xToBeat (grid.getX())), last = xToBeat (grid.getRight());
    const double cs = contentStart();
    const double st = step();
    for (double b = std::floor (first / st) * st; b <= last; b += st)
    {
        auto editBeat = cs + b;
        const bool bar = std::abs (editBeat - view.barStart (editBeat + 1e-6)) < 1e-6;
        const bool beat = std::abs (b - std::round (b)) < 1e-6;
        g.setColour (bar ? juce::Colour (0xff4a4d52) : beat ? juce::Colour (0xff303236) : juce::Colour (0xff27292c));
        g.fillRect (beatToX (b), grid.getY(), 1, grid.getHeight());
        if (bar)
        {
            g.setColour (Theme::text);
            g.setFont (Theme::ui (11.0f, true));
            auto barNo = view.tempo().toBarsAndBeats (view.toTime (editBeat)).bars + 1;
            g.drawText (juce::String (barNo), beatToX (b) + 4, grid.getY() - rulerH, 40, rulerH, juce::Justification::centredLeft, false);
        }
    }
    // shade outside the clip
    auto cStart = clip->getStartBeat().inBeats() - cs, cEnd = clip->getEndBeat().inBeats() - cs;
    g.setColour (juce::Colour (0x66000000));
    g.fillRect (juce::Rectangle<int>::leftTopRightBottom (grid.getX(), grid.getY(), juce::jmax (grid.getX(), beatToX (cStart)), grid.getBottom()));
    g.fillRect (juce::Rectangle<int>::leftTopRightBottom (juce::jmin (grid.getRight(), beatToX (cEnd)), grid.getY(), grid.getRight(), grid.getBottom()));

    // ---- notes: record red, brighter when louder
    FastSelection fast (*this);
    for (auto* n : clip->getSequence().getNotes())
    {
        auto r = noteRect (*n);
        if (! r.intersects (grid)) continue;
        auto a = 0.45f + 0.55f * n->getVelocity() / 127.0f;
        g.setColour (Theme::rec.withAlpha (a));
        g.fillRect (r);
        if (isSel (*n))
        {
            g.setColour (juce::Colours::white);
            g.drawRect (r, 1);
        }
    }
    if (mode == Mode::box || mode == Mode::erase)
    {
        g.setColour (Theme::blue.withAlpha (0.15f));
        g.fillRect (band);
        g.setColour (Theme::blue);
        g.drawRect (band, 1);
    }

    // playhead
    auto hx = beatToX (view.toBeat (view.session.transport().getPosition()) - cs);
    g.setColour (juce::Colours::white);
    g.fillRect (hx, grid.getY() - rulerH, 1, grid.getHeight() + rulerH);
    g.restoreState();

    // ---- velocity lane
    auto va = velArea();
    g.setColour (Theme::well);
    g.fillRect (va);
    g.saveState();
    g.reduceClipRegion (va);
    for (auto* n : clip->getSequence().getNotes())
    {
        auto r = noteRect (*n);
        auto h = (int) std::round ((va.getHeight() - 6) * n->getVelocity() / 127.0);
        g.setColour (isSel (*n) ? Theme::text : Theme::rec);
        g.fillRect (r.getX(), va.getBottom() - h, 3, h);
        g.fillRect (r.getX(), va.getBottom() - h, juce::jmin (r.getWidth(), 10), 2);
    }
    g.restoreState();
}

void PianoRoll::mouseMove (const juce::MouseEvent& e)
{
    bool edge = false;
    auto* n = gridArea().contains (e.getPosition()) ? noteAt (e.getPosition(), edge) : nullptr;
    using MC = juce::MouseCursor;
    if (velArea().contains (e.getPosition()))  setMouseCursor (MC::UpDownResizeCursor);
    else if (tool == Tool::draw)               setMouseCursor (n != nullptr && edge ? MC::LeftRightResizeCursor : MC::CrosshairCursor);
    else if (tool == Tool::erase)              setMouseCursor (MC::PointingHandCursor);
    else                                       setMouseCursor (n == nullptr ? MC::NormalCursor : edge ? MC::LeftRightResizeCursor : MC::DraggingHandCursor);
}

void PianoRoll::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    mode = Mode::none;
    dragged = false;
    dBeat = dLen = 0; dPitch = 0;
    lastHeard = -1;
    if (clip == nullptr) return;
    downPos = e.getPosition();
    downBeat = xToBeat (e.x);
    auto& seq = clip->getSequence();

    if (velArea().contains (downPos))
    {
        view.session.mark ("Velocity");
        mode = Mode::velocity;
        mouseDrag (e);
        return;
    }
    if (e.x < keyW && e.y >= gridArea().getY())                   // click a key to hear it
    {
        lastHeard = -1;
        play (yToNote (e.y));
        return;
    }
    if (! gridArea().contains (downPos)) return;

    bool edge = false;
    auto* n = noteAt (downPos, edge);

    if (tool == Tool::erase || e.mods.isPopupMenu())
    {
        view.session.mark ("Delete notes");
        mode = Mode::erase;
        band = { downPos, downPos };
        if (n != nullptr) { selected.removeFirstMatchingValue (n->state); seq.removeNote (*n, um()); }
        return;
    }

    if (n == nullptr && tool == Tool::draw)
    {
        view.session.mark ("Add note");
        auto start = juce::jmax (0.0, view.snap ? std::floor (downBeat / step()) * step() : downBeat);
        auto pitch = juce::jlimit (0, 127, yToNote (e.y));
        if (auto* added = seq.addNote (pitch, te::BeatPosition::fromBeats (start), te::BeatDuration::fromBeats (lastLen), 100, 0, um()))
        {
            selected = { added->state };
            grabbed = added->state;
            grabStart = start; grabLen = lastLen; grabPitch = pitch;
            mode = Mode::resize;
            play (pitch);
        }
        return;
    }

    if (n == nullptr)
    {
        mode = Mode::box;
        band = { downPos, downPos };
        if (! e.mods.isShiftDown()) selected.clear();
        repaint();
        return;
    }

    if (! isSel (*n))
    {
        if (! e.mods.isShiftDown()) selected.clear();
        selected.add (n->state);
    }
    else if (e.mods.isShiftDown())
    {
        selected.removeFirstMatchingValue (n->state);
        repaint();
        return;
    }
    grabbed = n->state;
    grabStart = n->getStartBeat().inBeats();
    grabLen = n->getLengthBeats().inBeats();
    grabPitch = n->getNoteNumber();
    mode = edge ? Mode::resize : Mode::move;
    if (mode == Mode::move && e.mods.isAltDown())          // Alt-drag copies
    {
        view.session.mark ("Copy notes");
        juce::Array<juce::ValueTree> copies;
        for (auto* s : selectedNotes())
            if (auto* c = seq.addNote (s->getNoteNumber(), s->getStartBeat(), s->getLengthBeats(), s->getVelocity(), 0, um()))
                copies.add (c->state);
        juce::ignoreUnused (copies);     // the originals move; the copies stay behind
    }
    else
        view.session.mark (mode == Mode::move ? "Move notes" : "Resize notes");
    play (grabPitch, n->getVelocity());
    repaint();
}

void PianoRoll::mouseDrag (const juce::MouseEvent& e)
{
    if (clip == nullptr) return;
    if (mode == Mode::velocity)
    {
        auto va = velArea();
        auto vel = juce::jlimit (1, 127, (int) std::round ((va.getBottom() - e.y) / (double) (va.getHeight() - 6) * 127.0));
        // with notes selected, only those change; otherwise the notes under the mouse
        auto list = selectedNotes();
        if (list.isEmpty())
            for (auto* n : clip->getSequence().getNotes())
            {
                auto r = noteRect (*n);
                if (e.x >= r.getX() - 2 && e.x <= r.getX() + juce::jmax (8, r.getWidth())) list.add (n);
            }
        for (auto* n : list) n->setVelocity (vel, um());
        return;
    }
    if (! dragged && e.getDistanceFromDragStart() < 4) return;
    dragged = true;
    auto beat = xToBeat (e.x);

    switch (mode)
    {
        case Mode::move:
        {
            dBeat = snap (grabStart + (beat - downBeat)) - grabStart;
            auto minStart = 1e9;
            for (auto* n : selectedNotes()) minStart = juce::jmin (minStart, n->getStartBeat().inBeats());
            if (minStart + dBeat < 0) dBeat = -minStart;
            auto newPitch = juce::jlimit (0, 127, grabPitch + (yToNote (e.y) - yToNote (downPos.y)));
            dPitch = newPitch - grabPitch;
            play (newPitch);
            break;
        }
        case Mode::resize:
        {
            auto end = view.snap ? std::max (grabStart + step(), snap (beat)) : juce::jmax (grabStart + 1.0 / 64.0, beat);
            dLen = end - (grabStart + grabLen);
            break;
        }
        case Mode::box:
        {
            band = juce::Rectangle<int> (downPos, e.getPosition());
            juce::Array<juce::ValueTree> sel;
            for (auto* n : clip->getSequence().getNotes())
                if (noteRect (*n).intersects (band)) sel.add (n->state);
            selected = sel;
            break;
        }
        case Mode::erase:
        {
            band = juce::Rectangle<int> (downPos, e.getPosition());
            juce::Array<te::MidiNote*> gone;
            for (auto* n : clip->getSequence().getNotes())
                if (noteRect (*n).intersects (band)) gone.add (n);
            for (auto* n : gone) clip->getSequence().removeNote (*n, um());
            break;
        }
        default: break;
    }
    repaint();
}

void PianoRoll::mouseUp (const juce::MouseEvent&)
{
    if (clip != nullptr && dragged)
    {
        if (mode == Mode::move && (dBeat != 0.0 || dPitch != 0))
            for (auto* n : selectedNotes())
            {
                n->setStartAndLength (te::BeatPosition::fromBeats (n->getStartBeat().inBeats() + dBeat), n->getLengthBeats(), um());
                n->setNoteNumber (juce::jlimit (0, 127, n->getNoteNumber() + dPitch), um());
            }
        if (mode == Mode::resize && dLen != 0.0)
            for (auto* n : selectedNotes())
            {
                auto len = juce::jmax (1.0 / 64.0, n->getLengthBeats().inBeats() + dLen);
                n->setStartAndLength (n->getStartBeat(), te::BeatDuration::fromBeats (len), um());
                if (n->state == grabbed) lastLen = len;
            }
    }
    else if (clip != nullptr && mode == Mode::resize && ! dragged)
    {
        if (auto* n = find (grabbed)) lastLen = n->getLengthBeats().inBeats();
    }
    if (mode == Mode::move && ! dragged && clip != nullptr)
        if (auto* n = find (grabbed)) lastLen = n->getLengthBeats().inBeats();
    mode = Mode::none;
    dBeat = dLen = 0; dPitch = 0;
    band = {};
    lastHeard = -1;
    repaint();
}

void PianoRoll::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (clip == nullptr || tool != Tool::select || ! gridArea().contains (e.getPosition())) return;
    bool edge = false;
    auto& seq = clip->getSequence();
    if (auto* n = noteAt (e.getPosition(), edge))           // double-click a note: remove it
    {
        view.session.mark ("Delete note");
        selected.removeFirstMatchingValue (n->state);
        seq.removeNote (*n, um());
        return;
    }
    view.session.mark ("Add note");
    auto start = juce::jmax (0.0, std::floor (xToBeat (e.x) / step()) * step());      // notes never start before the clip
    if (auto* added = seq.addNote (juce::jlimit (0, 127, yToNote (e.y)), te::BeatPosition::fromBeats (start), te::BeatDuration::fromBeats (lastLen), 100, 0, um()))
        selected = { added->state };
}

void PianoRoll::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    auto delta = std::abs (w.deltaY) >= std::abs (w.deltaX) ? w.deltaY : w.deltaX;
    if (e.mods.isCommandDown())
    {
        auto anchor = xToBeat (e.x);
        zoom = juce::jlimit (8.0, 600.0, zoom * std::exp (delta * 1.4));
        scroll = anchor - (e.x - gridArea().getX()) / zoom;
    }
    else if (e.mods.isShiftDown() || e.mods.isAltDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
        scroll -= delta * 240.0 / zoom;
    else
    {
        const int rows = gridArea().getHeight() / rowH;
        topNote = juce::jlimit (juce::jlimit (0, 127, rows - 1), 127, topNote + (int) std::round (delta * 24.0));
    }
    scroll = juce::jmax (-4.0, scroll);                 // a little room before the clip, never endlessly far
    repaint();
}

bool PianoRoll::deleteSelected()
{
    auto list = selectedNotes();
    if (clip == nullptr || list.isEmpty()) return false;
    view.session.mark ("Delete notes");
    for (auto* n : list) clip->getSequence().removeNote (*n, um());
    selected.clear();
    return true;
}

bool PianoRoll::keyPressed (const juce::KeyPress& k)
{
    if (clip == nullptr) return onOtherKey && onOtherKey (k);
    if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
    {
        deleteSelected();
        return true;                  // with the roll in focus, Delete never removes clips in the arrangement
    }
    if (juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) k.getKeyCode()) == 'Q' && ! k.getModifiers().isAnyModifierKeyDown()) { quantize(); return true; }
    if (k == juce::KeyPress::escapeKey) { selected.clear(); repaint(); return true; }
    if (k.getModifiers().isCommandDown() && juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) k.getKeyCode()) == 'A')
    {
        selected.clear();
        for (auto* n : clip->getSequence().getNotes()) selected.add (n->state);
        repaint();
        return true;
    }
    // arrows: left / right move the selected notes by the grid (Shift: a bar), up / down transpose (Shift: an octave)
    if ((k.isKeyCode (juce::KeyPress::leftKey) || k.isKeyCode (juce::KeyPress::rightKey)) && ! selected.isEmpty())
    {
        auto list = selectedNotes();
        double first = 1e18;
        for (auto* n : list) first = juce::jmin (first, n->getStartBeat().inBeats());
        auto delta = (k.isKeyCode (juce::KeyPress::rightKey) ? 1.0 : -1.0) * (k.getModifiers().isShiftDown() ? view.barLength (0) : step());
        if (first + delta < 0) delta = -first;
        if (delta != 0.0)
        {
            view.session.mark ("Move notes");
            for (auto* n : list) n->setStartAndLength (te::BeatPosition::fromBeats (n->getStartBeat().inBeats() + delta), n->getLengthBeats(), um());
        }
        return true;
    }
    if ((k.isKeyCode (juce::KeyPress::upKey) || k.isKeyCode (juce::KeyPress::downKey)) && ! selected.isEmpty())
    {
        const int d = (k.isKeyCode (juce::KeyPress::upKey) ? 1 : -1) * (k.getModifiers().isShiftDown() ? 12 : 1);
        view.session.mark ("Transpose");
        int last = -1;
        for (auto* n : selectedNotes()) { n->setNoteNumber (juce::jlimit (0, 127, n->getNoteNumber() + d), um()); last = n->getNoteNumber(); }
        lastHeard = -1;
        if (last >= 0) play (last);
        return true;
    }
    if ((k == juce::KeyPress::homeKey || k == juce::KeyPress::endKey) && ! selected.isEmpty())
    {
        const int d = k == juce::KeyPress::homeKey ? 1 : -1;   // Home: a half step up, End: a half step down
        view.session.mark ("Transpose");
        int last = -1;
        for (auto* n : selectedNotes()) { n->setNoteNumber (juce::jlimit (0, 127, n->getNoteNumber() + d), um()); last = n->getNoteNumber(); }
        lastHeard = -1;
        if (last >= 0) play (last);
        return true;
    }
    if (getParentComponent() != nullptr && dynamic_cast<juce::DocumentWindow*> (getTopLevelComponent()) != nullptr
        && getTopLevelComponent()->getName() == "Piano roll")
        return onOtherKey && onOtherKey (k);          // popped out: pass the rest on (the main window can't see these keys)
    return false;
}
