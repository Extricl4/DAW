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
    auto r = getLocalBounds().toFloat();
    g.setColour (Theme::dark);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (Theme::line2);
    g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);

    auto cell = [&] (juce::Rectangle<int> c, const juce::String& big, const char* small)
    {
        g.setColour (Theme::text);
        g.setFont (Theme::mono (16.0f, true));
        g.drawText (big, c.withTrimmedBottom (11), juce::Justification::centredBottom, false);
        g.setColour (Theme::dim);
        g.setFont (Theme::ui (8.5f, true));
        g.drawText (small, c.removeFromBottom (12), juce::Justification::centred, false);
    };
    auto a = getLocalBounds().reduced (6, 2);
    cell (a.removeFromLeft (32), bar, "BAR");
    cell (a.removeFromLeft (32), beat, "BEAT");
    cell (a.removeFromLeft (32), sub, "16TH");
    g.setColour (Theme::line2);
    g.fillRect (a.removeFromLeft (8).withSizeKeepingCentre (1, 24));
    cell (a, time, "TIME");
}

//==============================================================================
TopBar::TopBar (ViewState& v) : view (v)
{
    setOpaque (true);
    for (auto* c : std::initializer_list<juce::Component*> { &file, &settings, &undo, &redo, &snap, &grid, &loop, &zoomOut, &zoomIn, &zoomFit,
                                                           &position, &browserBtn, &bottomBtn })
        addAndMakeVisible (c);
    for (auto& t : tools) addAndMakeVisible (t);

    undo.text = juce::String::fromUTF8 ("\xe2\x86\xb6");
    redo.text = juce::String::fromUTF8 ("\xe2\x86\xb7");
    undo.setTooltip ("Undo (Ctrl+Z)");
    redo.setTooltip ("Redo (Ctrl+Y)");
    file.onClick = [this] { if (onFileMenu) onFileMenu(); };
    settings.onClick = [this] { if (onSettings) onSettings(); };
    undo.onClick = [this] { if (onUndo) onUndo(); };
    redo.onClick = [this] { if (onRedo) onRedo(); };

    const char* tips[] = { "Select (1)", "Pencil (2): draw MIDI clips on instrument tracks", "Eraser (3)", "Split (4)" };
    for (int i = 0; i < 4; ++i)
    {
        tools[i].setTooltip (tips[i]);
        tools[i].onClick = [this, i] { view.tool = (ViewState::Tool) i; view.changed(); };
    }
    snap.setTooltip ("Snap to grid");
    snap.onClick = [this] { view.snap = ! view.snap; view.changed(); };
    grid.addItemList ({ "Bar", "1/2", "1/4", "1/8", "1/16", "1/32" }, 1);
    grid.onChange = [this]
    {
        const double g[] = { 0.0, 2.0, 1.0, 0.5, 0.25, 0.125 };
        view.grid = g[juce::jlimit (0, 5, grid.getSelectedItemIndex())];
        view.changed();
    };
    loop.setTooltip ("Loop (L)");
    loop.onClick = [this] { auto& tc = view.session.transport(); tc.looping = ! tc.looping.get(); view.changed(); };
    zoomOut.setTooltip ("Zoom out (-)");
    zoomIn.setTooltip ("Zoom in (+)");
    zoomFit.setTooltip ("Show the whole song (F)");
    zoomOut.onClick = [this] { if (onZoomOut) onZoomOut(); };
    zoomIn.onClick = [this] { if (onZoomIn) onZoomIn(); };
    zoomFit.onClick = [this] { if (onZoomFit) onZoomFit(); };
    browserBtn.setTooltip ("Show or hide the plugin browser");
    bottomBtn.setTooltip ("Show or hide the bottom panel");
    browserBtn.onClick = [this] { if (onToggleBrowser) onToggleBrowser(); };
    bottomBtn.onClick = [this] { if (onToggleBottom) onToggleBottom(); };
    view.addChangeListener (this);
    refresh();
    startTimerHz (5);
}

TopBar::~TopBar()   { view.removeChangeListener (this); }

void TopBar::timerCallback()
{
    auto& um = view.session.edit().getUndoManager();
    auto u = um.canUndo() ? "1" + um.getUndoDescription() : juce::String ("0");
    auto r = um.canRedo() ? "1" + um.getRedoDescription() : juce::String ("0");
    if (u != lastUndo)
    {
        lastUndo = u;
        undo.setEnabled (um.canUndo());
        auto what = u.substring (1);
        undo.setTooltip (um.canUndo() ? "Undo " + (what.isNotEmpty() ? what.toLowerCase() : juce::String ("the last change")) + " (Ctrl+Z)" : juce::String ("Nothing to undo"));
    }
    if (r != lastRedo)
    {
        lastRedo = r;
        redo.setEnabled (um.canRedo());
        auto what = r.substring (1);
        redo.setTooltip (um.canRedo() ? "Redo " + (what.isNotEmpty() ? what.toLowerCase() : juce::String ("the last change")) + " (Ctrl+Y)" : juce::String ("Nothing to redo"));
    }
}

void TopBar::refresh()
{
    for (int i = 0; i < 4; ++i) tools[i].setLit ((int) view.tool == i);
    snap.setLit (view.snap);
    loop.setLit (view.session.transport().looping.get());
    const double g[] = { 0.0, 2.0, 1.0, 0.5, 0.25, 0.125 };
    for (int i = 0; i < 6; ++i)
        if (std::abs (g[i] - view.grid) < 1e-9) grid.setSelectedItemIndex (i, juce::dontSendNotification);
}

void TopBar::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bar);
    g.setColour (Theme::line);
    g.fillRect (0, getHeight() - 1, getWidth(), 1);
}

void TopBar::resized()
{
    auto r = getLocalBounds().reduced (8, 7);
    auto gap = [&] (int w) { r.removeFromLeft (w); };
    file.setBounds (r.removeFromLeft (48)); gap (2);
    settings.setBounds (r.removeFromLeft (72)); gap (12);
    undo.setBounds (r.removeFromLeft (28)); gap (2);
    redo.setBounds (r.removeFromLeft (28)); gap (12);
    for (auto& t : tools) { t.setBounds (r.removeFromLeft (28)); gap (2); }
    gap (10);
    snap.setBounds (r.removeFromLeft (28)); gap (4);
    grid.setBounds (r.removeFromLeft (64)); gap (10);
    loop.setBounds (r.removeFromLeft (28)); gap (10);
    zoomOut.setBounds (r.removeFromLeft (28)); gap (2);
    zoomIn.setBounds (r.removeFromLeft (28)); gap (2);
    zoomFit.setBounds (r.removeFromLeft (28));

    bottomBtn.setBounds (r.removeFromRight (28)); r.removeFromRight (2);
    browserBtn.setBounds (r.removeFromRight (28));
    auto centre = getLocalBounds().withSizeKeepingCentre (200, 36);
    if (centre.getX() < zoomFit.getRight() + 10) centre.setX (zoomFit.getRight() + 10);
    position.setBounds (centre);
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
    click.setTooltip ("Metronome (C). Right-click for volume, accent and count-in");
    play.onClick = [this] { if (onPlay) onPlay(); };
    record.onClick = [this] { if (onRecord) onRecord(); };
    click.onClick = [this] { auto& e = view.session.edit(); e.clickTrackEnabled = ! e.clickTrackEnabled.get(); refresh(); };
    click.onRightClick = [this] { metronomeMenu(); };

    for (auto* l : { &bpm, &sig })
    {
        addAndMakeVisible (l);
        l->setEditable (false, true, false);
        l->setJustificationType (juce::Justification::centred);
        l->setFont (Theme::mono (14.0f, true));
        l->setColour (juce::Label::backgroundColourId, Theme::dark);
        l->setColour (juce::Label::outlineColourId, Theme::line2);
    }
    bpm.setTooltip ("Tempo. Double-click to type");
    sig.setTooltip ("Time signature. Double-click to type");
    bpm.onTextChange = [this]
    {
        auto val = bpm.getText().getDoubleValue();
        if (val >= 20.0 && val <= 300.0) { view.session.mark ("Tempo"); view.session.setBpm (val); }
        refresh();
    };
    sig.onTextChange = [this]
    {
        auto t = sig.getText().removeCharacters (" ");
        auto n = t.upToFirstOccurrenceOf ("/", false, false).getIntValue(), d = t.fromFirstOccurrenceOf ("/", false, false).getIntValue();
        if (n >= 1 && n <= 32 && (d == 1 || d == 2 || d == 4 || d == 8 || d == 16 || d == 32))
        {
            view.session.mark ("Time signature");
            view.session.setTimeSig (juce::String (n) + "/" + juce::String (d));
        }
        refresh();
    };
    addAndMakeVisible (device);
    device.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    refreshDevice();
    startTimerHz (4);
}

void BottomBar::refreshDevice()
{
    if (auto* a = view.session.audio)
    {
        auto st = a->status();
        auto* dev = view.session.engine.getDeviceManager().deviceManager.getCurrentAudioDevice();
        device.set ((int) st.level, dev != nullptr ? dev->getName() : juce::String(), st.text, st.detail, st.dropouts > 0);
    }
}

void DeviceStatus::set (int newLevel, const juce::String& newName, const juce::String& newText, const juce::String& detail, bool newWarn)
{
    if (newLevel == level && newName == name && newText == text && detail == getTooltip() && newWarn == warn)
        return;
    level = newLevel; name = newName; text = newText; warn = newWarn;
    setTooltip (detail);
    repaint();
}

void DeviceStatus::paint (juce::Graphics& g)
{
    if (level < 0) return;
    auto r = getLocalBounds();
    auto colour = level == 0 ? Theme::autoOn : level == 1 ? juce::Colour (0xffe8a33d) : Theme::rec;
    g.setColour (colour);
    g.fillEllipse (r.removeFromLeft (10).withSizeKeepingCentre (8, 8).toFloat());
    r.removeFromLeft (6);

    g.setFont (Theme::mono (11.0f));
    auto textW = (int) juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 4;
    g.setColour (level == 0 ? (warn ? juce::Colour (0xffe8a33d) : Theme::soft) : colour);
    if (name.isNotEmpty() && r.getWidth() > textW + 80)
    {
        g.drawText (text, r.removeFromRight (textW), juce::Justification::centredRight, false);
        g.setFont (Theme::ui (11.5f, true));
        g.setColour (Theme::text);
        g.drawText (name, r.withTrimmedRight (10), juce::Justification::centredLeft, true);
    }
    else
    {
        g.drawText (text, r, juce::Justification::centredLeft, true);
    }
}

void BottomBar::metronomeMenu()
{
    auto& e = view.session.edit();
    juce::PopupMenu m;
    m.addItem ("Metronome on", true, e.clickTrackEnabled.get(), [this] { auto& ed = view.session.edit(); ed.clickTrackEnabled = ! ed.clickTrackEnabled.get(); refresh(); });
    juce::PopupMenu vol;
    const float levels[] = { 0.2f, 0.4f, 0.6f, 0.8f, 1.0f };
    for (auto l : levels)
        vol.addItem (juce::String (juce::roundToInt (l * 100)) + "%", true, std::abs (e.getClickTrackVolume() - l) < 0.05f,
                     [this, l] { view.session.edit().clickTrackGain = l; });
    m.addSubMenu ("Volume", vol);
    m.addItem ("Accent the first beat of each bar", true, e.clickTrackEmphasiseBars.get(),
               [this] { auto& ed = view.session.edit(); ed.clickTrackEmphasiseBars = ! ed.clickTrackEmphasiseBars.get(); });
    m.addItem ("Only while recording", true, e.clickTrackRecordingOnly.get(),
               [this] { auto& ed = view.session.edit(); ed.clickTrackRecordingOnly = ! ed.clickTrackRecordingOnly.get(); });
    m.addSeparator();
    juce::PopupMenu count;
    const char* names[] = { "Off", "1 bar", "2 bars", "1 beat", "2 beats" };
    const int modes[] = { 0, 1, 2, 4, 3 };
    auto current = view.session.settings.getIntValue ("countIn", 0);
    for (int i = 0; i < 5; ++i)
    {
        auto mode = modes[i];
        count.addItem (names[i], true, mode == current, [this, mode]
        {
            view.session.settings.setValue ("countIn", mode);
            view.session.edit().setCountInMode ((te::Edit::CountIn) mode);
        });
    }
    m.addSubMenu ("Count-in before recording", count);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&click));
}

void BottomBar::setTab (int t)
{
    tab = t;
    for (int i = 0; i < 4; ++i) tabs[i].setToggleState (i == tab, juce::dontSendNotification);
}

void BottomBar::refresh()
{
    auto& tc = view.session.transport();
    play.glyph = tc.isPlaying() ? SquareButton::Glyph::stop : SquareButton::Glyph::play;
    play.setLit (tc.isPlaying());
    play.repaint();
    record.setLit (tc.isRecording());
    click.setLit (view.session.edit().clickTrackEnabled.get());
    if (! bpm.isBeingEdited()) bpm.setText (juce::String (view.session.bpm(), view.session.bpm() == std::floor (view.session.bpm()) ? 0 : 2), juce::dontSendNotification);
    if (! sig.isBeingEdited()) sig.setText (view.session.timeSig(), juce::dontSendNotification);
}

void BottomBar::timerCallback()
{
    refresh();
    refreshDevice();
    auto c = view.session.engine.getDeviceManager().getCpuUsage() * 100.0f;
    if (std::abs (c - cpu) > 0.1f) { cpu = c; repaint (cpuArea); }
}

void BottomBar::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bar);
    g.setColour (Theme::line);
    g.fillRect (0, 0, getWidth(), 1);
    auto r = cpuArea;
    g.setColour (Theme::dim);
    g.setFont (Theme::ui (10.5f, true));
    g.drawText ("CPU", r.removeFromLeft (34), juce::Justification::centredLeft, false);
    auto text = r.removeFromRight (52);
    auto meter = r.withSizeKeepingCentre (r.getWidth(), 6).toFloat();
    g.setColour (Theme::dark);
    g.fillRoundedRectangle (meter, 3.0f);
    g.setColour (cpu > 85.0f ? Theme::rec : Theme::soft);
    g.fillRoundedRectangle (meter.withWidth (meter.getWidth() * juce::jlimit (0.0f, 1.0f, cpu / 100.0f)), 3.0f);
    g.setColour (Theme::soft);
    g.setFont (Theme::mono (11.0f));
    g.drawText (juce::String (cpu, 1) + "%", text, juce::Justification::centredRight, false);
}

void BottomBar::resized()
{
    auto r = getLocalBounds().reduced (8, 6);
    const int tabW = getWidth() < 1100 ? 70 : 86;              // narrower tabs on a small window
    for (auto& t : tabs) { t.setBounds (r.removeFromLeft (tabW)); r.removeFromLeft (4); }
    cpuArea = r.removeFromRight (getWidth() < 1100 ? 150 : 190);
    // the transport sits in the middle, but never on top of the tabs
    auto c = getLocalBounds().withSizeKeepingCentre (250, getHeight() - 12);
    c.setX (juce::jmax (c.getX(), tabs[3].getRight() + 12));
    play.setBounds (c.removeFromLeft (40)); c.removeFromLeft (4);
    record.setBounds (c.removeFromLeft (40)); c.removeFromLeft (10);
    click.setBounds (c.removeFromLeft (32)); c.removeFromLeft (8);
    bpm.setBounds (c.removeFromLeft (64)); c.removeFromLeft (6);
    sig.setBounds (c.removeFromLeft (52));

    // the device readout fills the room between the transport and the CPU meter
    auto left = sig.getRight() + 16;
    auto right = cpuArea.getX() - 16;
    device.setBounds (left, 6, juce::jmax (0, right - left), getHeight() - 12);
    device.setVisible (right - left > 70);
}
