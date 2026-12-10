#include "Bars.h"
#include "Core/AudioSetup.h"

PositionDisplay::PositionDisplay (ViewState& v) : view (v), vblank (this, [this] { update(); })
{
    setOpaque (false);
}

void PositionDisplay::update()
{
    auto& ts = view.tempo();
    auto t = view.session.transport().getPosition();
    if (t == lastPos && time.isNotEmpty()) return;      // nothing moved: no work this frame
    lastPos = t;
    auto bb = ts.toBarsAndBeats (t);
    auto& sig = ts.getTimeSigAt (t);
    const int beatsInBar = juce::jmax (1, (int) sig.numerator);
    auto beatLen = 4.0 / juce::jmax (1, sig.denominator.get());          // one beat of the signature, in quarter notes
    auto inBar = bb.beats.inBeats();
    int whole = juce::jlimit (0, beatsInBar - 1, (int) std::floor (inBar / beatLen));
    int sixteenth = (int) std::floor ((inBar - whole * beatLen) / 0.25) + 1;

    auto secs = t.inSeconds();
    auto nb = juce::String (bb.bars + 1), nbeat = juce::String (whole + 1), ns = juce::String (sixteenth);
    auto nt = juce::String ((int) secs / 60) + ":" + juce::String ((int) secs % 60).paddedLeft ('0', 2) + "." + juce::String ((int) (std::fmod (secs, 1.0) * 100)).paddedLeft ('0', 2);
    if (nb != bar || nbeat != beat || ns != sub || nt != time)
    {
        bar = nb; beat = nbeat; sub = ns; time = nt;
        repaint();
    }
}

void PositionDisplay::paint (juce::Graphics& g)
{
    // .posd: a box with bar / beat / 16th / time, big mono numbers over small caps labels
    auto r = getLocalBounds().toFloat();
    g.setColour (Theme::well);
    g.fillRoundedRectangle (r, 7.0f);
    g.setColour (Theme::cline);
    g.drawRoundedRectangle (r.reduced (0.5f), 7.0f, 1.0f);

    auto cell = [&] (juce::Rectangle<int> c, const juce::String& big, const char* small)
    {
        auto top = c.withHeight (16).withY (c.getCentreY() - 13);
        g.setColour (Theme::white);
        g.setFont (Theme::mono (14.0f, 600));
        g.drawText (big, top, juce::Justification::centred, false);
        g.setColour (Theme::mute);
        g.setFont (Theme::font (8.5f, 700).withExtraKerningFactor (0.05f));
        g.drawText (juce::String (small).toUpperCase(), top.translated (0, 16).withHeight (10), juce::Justification::centred, false);
    };
    auto a = getLocalBounds().reduced (8, 0);
    cell (a.removeFromLeft (30), bar, "Bar");   a.removeFromLeft (2);
    cell (a.removeFromLeft (30), beat, "Beat"); a.removeFromLeft (2);
    cell (a.removeFromLeft (30), sub, "16th");  a.removeFromLeft (2);
    a.removeFromLeft (6);
    g.setColour (Theme::cline);
    g.fillRect (a.removeFromLeft (1).withSizeKeepingCentre (1, 22));
    a.removeFromLeft (8);
    cell (a.removeFromLeft (72), time, "Time");
}

//==============================================================================
TopBar::TopBar (ViewState& v) : view (v)
{
    setOpaque (true);
    for (auto* c : std::initializer_list<juce::Component*> { &file, &settings, &undo, &redo, &snap, &grid, &loop, &zoomOut, &zoomIn,
                                                           &position, &panelTracks, &panelBottom, &panelBrowser })
        addAndMakeVisible (c);
    for (auto& t : tools) addAndMakeVisible (t);

    settings.setTooltip ("Settings (Ctrl+,)");
    undo.setTooltip ("Undo (Ctrl+Z)");
    redo.setTooltip ("Redo (Ctrl+Y)");
    file.onClick = [this] { if (onFileMenu) onFileMenu(); };
    settings.onClick = [this] { if (onSettings) onSettings(); };
    undo.onClick = [this] { if (onUndo) onUndo(); };
    redo.onClick = [this] { if (onRedo) onRedo(); };

    const char* tips[] = { "Select (1)", "Pencil (2)", "Eraser (3)", "Split (4)" };
    for (int i = 0; i < 4; ++i)
    {
        tools[i].setTooltip (tips[i]);
        tools[i].onClick = [this, i] { view.tool = (ViewState::Tool) i; view.changed(); };
    }
    snap.setTooltip ("Snap to grid");
    snap.onClick = [this] { view.snap = ! view.snap; view.changed(); };
    Theme::setKind (grid, "gsel");
    grid.setTooltip ("Grid size");
    grid.addItemList (ViewState::gridNames(), 1);
    grid.onChange = [this]
    {
        view.grid = ViewState::gridValue (grid.getSelectedItemIndex());
        view.changed();
    };
    loop.setTooltip ("Loop on / off (L)");
    loop.onClick = [this] { auto& tc = view.session.transport(); tc.looping = ! tc.looping.get(); view.changed(); };
    zoomOut.setTooltip (juce::String::fromUTF8 ("Zoom out (\xe2\x88\x92)"));
    zoomIn.setTooltip ("Zoom in (+)");
    zoomOut.onClick = [this] { if (onZoomOut) onZoomOut(); };
    zoomIn.onClick = [this] { if (onZoomIn) onZoomIn(); };
    position.setTooltip ("Where the playhead is: bar, beat, sixteenth and time");
    panelTracks.setTooltip ("Tracks");
    panelBottom.setTooltip ("Controls");
    panelBrowser.setTooltip ("Browser");
    panelTracks.onClick = [this] { if (onToggleTracks) onToggleTracks(); };
    panelBottom.onClick = [this] { if (onToggleBottom) onToggleBottom(); };
    panelBrowser.onClick = [this] { if (onToggleBrowser) onToggleBrowser(); };
    view.addChangeListener (this);
    refresh();
    startTimerHz (5);
}

TopBar::~TopBar()   { view.removeChangeListener (this); }

void TopBar::setPanels (bool left, bool bottom, bool right)
{
    panelTracks.setPressed (left);
    panelBottom.setPressed (bottom);
    panelBrowser.setPressed (right);
}

void TopBar::timerCallback()
{
    auto& um = view.session.edit().getUndoManager();
    undo.setEnabled (um.canUndo());
    redo.setEnabled (um.canRedo());
}

void TopBar::refresh()
{
    for (int i = 0; i < 4; ++i) tools[i].setPressed ((int) view.tool == i);
    snap.setPressed (view.snap);
    loop.setPressed (view.session.transport().looping.get());
    grid.setSelectedItemIndex (ViewState::gridIndex (view.grid), juce::dontSendNotification);
}

void TopBar::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bar);
    for (auto* grp : { &toolGrp, &snapGrp, &loopGrp })
        paintGroup (g, *grp);
    for (auto x : seps)
        paintSep (g, { x, 0, 1, getHeight() });
    Theme::drawGem (g, gem.toFloat());               // the Obsidian logo, before File
    g.setColour (Theme::line);
    g.fillRect (0, getHeight() - 1, getWidth(), 1);
}

void TopBar::resized()
{
    // .top: 44 px, 8 px in from the sides; .topl: 6 px between things; a divider is 1 px with 4 px either side
    auto r = getLocalBounds().withTrimmedBottom (1).reduced (8, 0);
    const int cy = r.getCentreY();
    int x = r.getX();
    seps.clear();
    auto put = [&] (juce::Component& c, int w, int h, int gapAfter) { c.setBounds (x, cy - h / 2, w, h); x += w + gapAfter; };
    auto sep = [&] { x += 4; seps.push_back (x); x += 1 + 4 + 6; };

    gem = { x + 2, cy - 10, 19, 20 };
    x += 2 + 19 + 10;
    put (file, juce::GlyphArrangement::getStringWidthInt (Theme::font (13.0f, 500), "File") + 20, 30, 2);
    put (settings, juce::GlyphArrangement::getStringWidthInt (Theme::font (13.0f, 500), "Settings") + 20, 30, 6);
    sep();
    put (undo, 30, 30, 2);
    put (redo, 30, 30, 6);
    sep();
    toolGrp = { x, cy - 15, 4 * 30 + 3 * 2 + 4, 30 };
    x += 2;
    for (auto& t : tools) put (t, 30, 26, 2);
    x += 6;
    sep();
    const int gridW = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), "1/16 T") + 4 + 16;
    snapGrp = { x, cy - 15, 2 + 30 + 2 + gridW + 2, 30 };
    x += 2;
    put (snap, 30, 26, 2);
    put (grid, gridW, 26, 2 + 6);
    sep();
    loopGrp = { x, cy - 15, 34, 30 };
    x += 2;
    put (loop, 30, 26, 2 + 6);
    sep();
    put (zoomOut, 30, 30, 2);
    put (zoomIn, 30, 30, 10);

    // at the right: the three panel buttons, and the position display just before them
    int rx = r.getRight();
    for (auto* b : { &panelBrowser, &panelBottom, &panelTracks })
    {
        rx -= 32;
        b->setBounds (rx, cy - 15, 32, 30);
        rx -= 2;
    }
    // .posd and the panel buttons both push right ("margin-left: auto"): the position sits halfway between
    rx += 2 - 10;
    const int posW = 8 + 30 * 3 + 2 * 3 + 6 + 1 + 8 + 72 + 8;
    const int free = juce::jmax (0, rx - x - posW);
    position.setBounds (x + free / 2, cy - 17, posW, 34);
}

//==============================================================================
BottomBar::BottomBar (ViewState& v) : view (v)
{
    setOpaque (true);
    for (int i = 0; i < 4; ++i)
    {
        addAndMakeVisible (tabs[i]);
        tabs[i].onClick = [this, i] { if (onTab) onTab (i); };
    }
    for (auto* b : { &play, &record, &click })
        addAndMakeVisible (b);
    play.setTooltip ("Play / stop (Space)");
    record.setTooltip ("Record (R)");
    click.setTooltip ("Metronome (C)");
    play.onClick = [this] { if (onPlay) onPlay(); };
    record.onClick = [this] { if (onRecord) onRecord(); };
    click.onClick = [this] { auto& e = view.session.edit(); e.clickTrackEnabled = ! e.clickTrackEnabled.get(); refresh(); };

    for (auto* e : { &bpm, &sig })
    {
        addAndMakeVisible (e);
        Theme::setKind (*e, "num");
        e->setJustification (juce::Justification::centred);
        e->setFont (Theme::mono (14.0f));
        e->setIndents (6, 4);
        e->setSelectAllWhenFocused (true);
        e->setColour (juce::TextEditor::textColourId, Theme::text);
    }
    bpm.setTooltip ("Tempo where the playhead is. Type a new one and press Enter");
    sig.setTooltip ("Time signature where the playhead is. Type one like 3/4, 6/8 or 7/8 and press Enter");
    bpm.onReturnKey = [this] { commitBpm(); unfocusAllComponents(); };
    bpm.onFocusLost = [this] { commitBpm(); };
    bpm.onEscapeKey = [this] { refresh(); unfocusAllComponents(); };
    sig.onReturnKey = [this] { commitSig(); unfocusAllComponents(); };
    sig.onFocusLost = [this] { commitSig(); };
    sig.onEscapeKey = [this] { refresh(); unfocusAllComponents(); };
    startTimerHz (4);
}

void BottomBar::commitBpm()
{
    auto val = bpm.getText().getDoubleValue();
    if (val >= 20.0 && val <= 300.0 && std::abs (val - view.session.bpm()) > 1e-6) { view.session.mark ("Tempo"); view.session.setBpm (val); }
    refresh();
}

void BottomBar::commitSig()
{
    auto t = sig.getText().removeCharacters (" ");
    auto n = t.upToFirstOccurrenceOf ("/", false, false).getIntValue(), d = t.fromFirstOccurrenceOf ("/", false, false).getIntValue();
    if (n >= 1 && n <= 32 && (d == 1 || d == 2 || d == 4 || d == 8 || d == 16 || d == 32) && t != view.session.timeSig())
    {
        view.session.mark ("Time signature");
        view.session.setTimeSig (juce::String (n) + "/" + juce::String (d));
    }
    refresh();
}

void BottomBar::setTab (int t)
{
    tab = t;
    for (int i = 0; i < 4; ++i)
    {
        tabs[i].setVisible (t >= 0);
        tabs[i].setPressed (i == tab);
    }
    resized();
}

void BottomBar::refresh()
{
    auto& tc = view.session.transport();
    play.setPressed (tc.isPlaying());
    record.setPressed (tc.isRecording());
    click.setPressed (view.session.edit().clickTrackEnabled.get());
    if (! bpm.hasKeyboardFocus (true))
        bpm.setText (juce::String (view.session.bpm(), view.session.bpm() == std::floor (view.session.bpm()) ? 0 : 2), false);
    if (! sig.hasKeyboardFocus (true))
        sig.setText (view.session.timeSig(), false);
}

void BottomBar::timerCallback()
{
    refresh();
    auto c = view.session.engine.getDeviceManager().getCpuUsage() * 100.0f;
    if (std::abs (c - cpu) > 0.1f) { cpu = c; repaint (cpuArea); }
    const bool none = view.session.audio != nullptr && ! view.session.audio->running();
    if (none != noAudio)
    {
        noAudio = none;
        if (noAudio)
        {
            auto name = view.session.audio->deviceName();
            setTooltip ((name.isEmpty() ? juce::String ("No audio device is open.") : name + " isn't running (no sound is flowing).")
                        + (view.session.audio->problem.isNotEmpty() ? "\n" + view.session.audio->problem : juce::String())
                        + "\nClick to try again or choose one in Settings > Audio.");
        }
        else
            setTooltip ({});
        repaint (cpuArea);
    }
}

void BottomBar::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bar);
    g.setColour (Theme::edge);
    g.fillRect (0, 0, getWidth(), 1);
    paintGroup (g, transportGrp, 8.0f);
    paintGroup (g, metroGrp, 8.0f);
    for (auto x : seps)
        paintSep (g, { x, 0, 1, getHeight() }, juce::Colour (0xff34363a));
    g.setColour (Theme::dim);
    g.setFont (Theme::font (12.0f));
    g.drawText ("BPM", bpmLabel, juce::Justification::centredLeft, false);

    if (noAudio)
    {
        // no sound is flowing: say so where the CPU meter is (click it to fix)
        auto r = cpuArea.toFloat();
        auto chip = r.withLeft (r.getRight() - 120.0f).reduced (0.0f, 0.5f);
        g.setColour (Theme::rec.withAlpha (0.14f));
        g.fillRoundedRectangle (chip, 5.0f);
        g.setColour (Theme::rec.withAlpha (0.55f));
        g.drawRoundedRectangle (chip.reduced (0.5f), 5.0f, 1.0f);
        g.setColour (Theme::rec);
        g.fillEllipse (chip.getX() + 10.0f, chip.getCentreY() - 3.5f, 7.0f, 7.0f);
        g.setColour (Theme::text);
        g.setFont (Theme::font (12.0f, 600));
        g.drawText ("No audio", chip.withTrimmedLeft (24.0f), juce::Justification::centredLeft, false);
        return;
    }

    // CPU: a 90 px bar, light; amber when busy, red when it can't keep up
    auto r = cpuArea;
    g.setColour (Theme::mute);
    g.setFont (Theme::font (10.5f, 700).withExtraKerningFactor (0.04f));
    g.drawText ("CPU", r.removeFromLeft (26), juce::Justification::centredLeft, false);
    r.removeFromLeft (8);
    auto meter = r.removeFromLeft (90).withSizeKeepingCentre (90, 8).toFloat();
    g.setColour (juce::Colour (0xff0d0e0f));
    g.fillRoundedRectangle (meter, 2.0f);
    g.setColour (cpu >= 90.0f ? Theme::rec : cpu >= 70.0f ? Theme::mon : juce::Colour (0xffc9ccd1));
    g.fillRect (meter.withWidth (meter.getWidth() * juce::jlimit (0.0f, 1.0f, cpu / 100.0f)));
    r.removeFromLeft (8);
    g.setColour (Theme::soft);
    g.setFont (Theme::mono (11.0f, 500));
    g.drawText (juce::String (cpu, 1) + "%", r, juce::Justification::centredRight, false);
}

void BottomBar::mouseUp (const juce::MouseEvent& e)
{
    if (noAudio && cpuArea.contains (e.getPosition()) && onNoAudio)
        onNoAudio();
}

void BottomBar::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (noAudio && cpuArea.contains (e.getPosition()) ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void BottomBar::resized()
{
    // .foot: tabs | transport and tempo | CPU
    const int cy = getHeight() / 2 + 1;
    int x = 8;
    for (auto& t : tabs)
    {
        const int w = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.5f, 600), t.text) + 32;
        t.setBounds (x, 0, w, 36);
        x += w + 3;
    }
    cpuArea = { getWidth() - 8 - (26 + 8 + 90 + 8 + 42), cy - 10, 26 + 8 + 90 + 8 + 42, 20 };

    // the centre: [play rec] [metronome | 120 BPM | 4/4]
    const int numW = 56, bpmW = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), "BPM");
    const int tW = 2 + 40 + 2 + 40 + 2, mW = 3 + 26 + 6 + 1 + 6 + numW + 6 + bpmW + 6 + 1 + 6 + numW + 6;
    int cx = getWidth() / 2 - (tW + 12 + mW) / 2;
    cx = juce::jmax (cx, x + 12);
    transportGrp = { cx, cy - 17, tW, 34 };
    play.setBounds (cx + 2, cy - 15, 40, 30);
    record.setBounds (cx + 2 + 40 + 2, cy - 15, 40, 30);
    cx += tW + 12;
    metroGrp = { cx, cy - 16, mW, 32 };
    seps.clear();
    int m = cx + 3;
    click.setBounds (m, cy - 13, 26, 26); m += 26 + 6;
    seps.push_back (m); m += 1 + 6;
    bpm.setBounds (m, cy - 13, numW, 26); m += numW + 6;
    bpmLabel = { m, cy - 10, bpmW, 20 }; m += bpmW + 6;
    seps.push_back (m); m += 1 + 6;
    sig.setBounds (m, cy - 13, numW, 26);
}
