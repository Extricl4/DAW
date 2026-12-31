#include "Mixer.h"
#include "../Core/Headroom.h"
#include "Browser.h"

// the controls panel's bar (.cbar): 36 px, a little lighter, a dark line under it
static constexpr int cbarH = 36;

static void paintCbar (juce::Graphics& g, int width)
{
    g.setColour (juce::Colour (0xff2a2b2e));
    g.fillRect (0, 0, width, cbarH);
    g.setColour (Theme::edge);
    g.fillRect (0, cbarH - 1, width, 1);
}

//==============================================================================
MixerStrip::MixerStrip (ViewState& v, te::AudioTrack* t) : track (t), view (v)
{
    setOpaque (true);
    Faders::setupVolume (fader, true);
    Theme::setKind (fader, "vfader");
    Faders::setupPan (pan.slider, false);
    pan.tagWidth = 24;
    pan.padLeft = 4;
    pan.gap = 3;
    pan.padRight = 4;
    pan.tagColour = Theme::dim;
    addAndMakeVisible (fader);
    addAndMakeVisible (pan);
    fader.onDragStart = [this] { view.session.mark ("Volume"); };
    pan.slider.onDragStart = [this] { view.session.mark ("Pan"); };
    fader.onValueChange = [this]
    {
        if (vol() != nullptr) view.session.setVolumeDb (track.get(), (float) fader.getValue());
        showValues();
    };
    pan.slider.onValueChange = [this]
    {
        if (auto* vp = vol()) vp->setPan ((float) pan.slider.getValue());
        showValues();
    };

    Theme::setKind (rename, "rn");
    rename.setJustification (juce::Justification::centred);
    rename.setFont (Theme::font (11.5f, 600));
    rename.onReturnKey = [this] { commitRename(); };
    rename.onFocusLost = [this] { commitRename(); };
    rename.onEscapeKey = [this] { rename.setVisible (false); };
    addChildComponent (rename);

    if (track == nullptr)
    {
        // the master: the Mix Map (where every track sits in the mix) opens from here
        addAndMakeVisible (mapBtn);
        mapBtn.setTooltip ("Mix Map (Ctrl+Shift+M)");
        mapBtn.onClick = [this] { if (onMixMap) onMixMap(); };
    }
    if (track != nullptr)
    {
        const auto kind = Session::kindOf (*track);
        for (auto* b : { &mute, &solo })
            addAndMakeVisible (b);
        mute.setTooltip ("Mute");
        solo.setTooltip ("Solo");
        mute.onClick = [this] { view.session.mark ("Mute"); track->setMute (! track->isMuted (false)); refresh(); };
        solo.onClick = [this] { view.session.mark ("Solo"); track->setSolo (! track->isSolo (false)); refresh(); };
        if (kind != TrackKind::fx)
        {
            for (auto* b : { &send, &arm, &mon })
                addAndMakeVisible (b);
            arm.setVisible (kind != TrackKind::folder);          // a folder takes no input
            mon.setVisible (kind != TrackKind::folder);
            send.iconSize = 12.0f;
            send.iconStroke = 2.4f;
            mon.iconSize = 11.0f;
            mon.iconStroke = 2.4f;
            arm.setTooltip ("Record arm");
            mon.setTooltip ("Monitor input");
            send.onClick = [this] { Pops::sends (view.session, *track, [safe = juce::Component::SafePointer<MixerStrip> (this)] { if (safe != nullptr) safe->refresh(); }); };
            arm.onClick  = [this] { view.session.setArmed (*track, ! view.session.isArmed (*track)); refresh(); };
            mon.onClick  = [this] { view.session.setMonitoring (*track, ! view.session.isMonitoring (*track)); refresh(); };
        }
        if (kind != TrackKind::fx && kind != TrackKind::folder)
        {
            addAndMakeVisible (channels);
            channels.onClick = [this] { view.session.setStereoInput (*track, ! view.session.isStereoInput (*track)); refresh(); };
        }
        if (auto* lm = track->getLevelMeterPlugin())
            meter.attach (*lm);
    }
    refresh();
}

MixerStrip::~MixerStrip()
{
    // the master meter's measurer belongs to the playback state: only unhook from it if that is still the live one
    if (track == nullptr && (masterCtx == nullptr || view.session.edit().getCurrentPlaybackContext() != masterCtx))
        meter.forget();
}

void MixerStrip::contextChanged()
{
    if (track == nullptr)
    {
        meter.forget();
        masterCtx = nullptr;
    }
}

te::VolumeAndPanPlugin* MixerStrip::vol() const
{
    return track != nullptr ? track->getVolumePlugin() : view.session.edit().getMasterVolumePlugin().get();
}

// the words that go with the fader and the pan: their tooltips, the pan's tag, the dB readout
void MixerStrip::showValues()
{
    fader.setTooltip ("Volume " + Fmt::db (fader.getValue(), 1) + " dB");
    pan.setTag (Fmt::pan (pan.slider.getValue()));
    pan.slider.setTooltip ("Pan " + Fmt::pan (pan.slider.getValue()));
    repaint (readout);
}

void MixerStrip::refresh()
{
    if (auto* vp = vol())
    {
        if (! fader.isMouseButtonDown())       fader.setValue (view.session.volumeDb (track.get()), juce::dontSendNotification);
        if (! pan.slider.isMouseButtonDown())  pan.slider.setValue (vp->getPan(), juce::dontSendNotification);
    }
    showValues();
    twoMeters = true;
    shownName = track != nullptr ? track->getName() : juce::String ("Stereo Out");
    if (track == nullptr)
    {
        pan.setVisible (false);               // the master: a small strip with just its fader and its two meters
        twoMeters = true;
    }
    if (track != nullptr)
    {
        const auto kind = Session::kindOf (*track);
        mute.setPressed (track->isMuted (false));
        solo.setPressed (track->isSolo (false));
        arm.setPressed (view.session.isArmed (*track));
        mon.setPressed (view.session.isMonitoring (*track));
        pan.setVisible (kind != TrackKind::fx);
        if (kind != TrackKind::fx)
        {
            juce::StringArray to;
            for (auto* fx : view.session.fxTracks())
                if (view.session.sendTo (*track, view.session.busOf (*fx)) != nullptr)
                    to.add (fx->getName());
            send.setPressed (! to.isEmpty());
            send.setTooltip (to.isEmpty() ? juce::String ("Send to an FX track") : "Sends to " + to.joinIntoString (", "));
        }
        if (kind != TrackKind::fx)
        {
            const bool st = view.session.isStereoInput (*track);
            channels.stereo = st;
            channels.repaint();
            channels.setTooltip (st ? "Stereo" : "Mono");
            twoMeters = st;
        }
    }
    resized();
    repaint();
}

bool MixerStrip::tick()
{
    if (track == nullptr)
    {
        auto* ctx = view.session.edit().getCurrentPlaybackContext();
        if (ctx != masterCtx)
        {
            meter.forget();             // the old playback state may be gone already: never touch it
            masterCtx = ctx;
            if (ctx != nullptr)
                meter.attach (&ctx->masterLevels);
        }
    }
    // Automation moves the fader and the pan while it plays. They only show it: nothing is written back (that
    // would replace the track's own setting with the automation's value, a little rounded, many times a second).
    if (auto* vp = vol())
    {
        const auto shown = view.session.volumeDb (track.get());
        const bool volMoved = ! fader.isMouseButtonDown() && std::abs (fader.getValue() - shown) > 0.005;
        const bool panMoved = ! pan.slider.isMouseButtonDown() && std::abs (pan.slider.getValue() - vp->getPan()) > 0.005;
        if (volMoved) fader.setValue (shown, juce::dontSendNotification);
        if (panMoved) pan.slider.setValue (vp->getPan(), juce::dontSendNotification);
        if (volMoved || panMoved) showValues();
    }
    if (track == nullptr)
        mapBtn.setPressed (isMixMapOpen && isMixMapOpen());
    const bool inMoved = track != nullptr && input.update (view.session.armedInput (*track));
    const bool outMoved = meter.update();
    if (inMoved || (outMoved && ! input.active()))
        repaint (fbox);
    return inMoved || outMoved;
}

void MixerStrip::resized()
{
    // .strip: 6 px padding inside a 1 px border, 5 px between rows
    auto r = getLocalBounds().reduced (7);
    nameArea = r.removeFromTop (16);
    rename.setBounds (nameArea.withSizeKeepingCentre (nameArea.getWidth(), 18));
    r.removeFromTop (5);
    pan.setBounds (r.removeFromTop (20));
    r.removeFromTop (5);

    auto row = [] (juce::Rectangle<int> area, std::initializer_list<DButton*> buttons)
    {
        int n = 0;
        for (auto* b : buttons) if (b->isVisible()) ++n;
        int x = area.getCentreX() - (n * 24 + (n - 1) * 2) / 2;
        for (auto* b : buttons)
            if (b->isVisible()) { b->setBounds (x, area.getY(), 24, 20); x += 26; }
    };
    if (track != nullptr)
    {
        row (r.removeFromTop (20), { &mute, &solo, &send });
        r.removeFromTop (5);
        row (r.removeFromTop (20), { &arm, &mon, &channels });
        r.removeFromTop (5);
    }
    else
    {
        auto area = r.removeFromTop (45 + 5);
        mapBtn.setBounds (area.withTrimmedBottom (5).withSizeKeepingCentre (area.getWidth(), 24));
    }

    readout = r.removeFromBottom (20);
    r.removeFromBottom (5);
    fbox = r;

    // inside .fbox: fader 30, scale 8, meters 7 (3 px apart), 150 tall, centred
    const int w = 30 + 3 + 8 + 3 + 7 + (twoMeters ? 3 + 7 : 0);
    int x = fbox.getCentreX() - w / 2;
    const int y = fbox.getCentreY() - 75;
    fader.setBounds (x, y, 30, 150);          x += 33;
    ticksArea = { x, y, 8, 150 };             x += 11;
    meterL = { x, y, 7, 150 };                x += 10;
    meterR = twoMeters ? juce::Rectangle<int> (x, y, 7, 150) : juce::Rectangle<int>();
}

void MixerStrip::paint (juce::Graphics& g)
{
    auto r = getLocalBounds();
    g.fillAll (Theme::ctl);
    g.setColour (juce::Colour (0xff3e4044));
    g.drawRect (r, 1);

    // the track's colour: the strip tinted with it, a bar along the top and the name row in it;
    // a track in a folder: the folder's colour along the bottom
    if (track != nullptr && Theme::hasColour (*track))
    {
        const auto c = track->getColour();
        g.setColour (c.withAlpha (0.09f));
        g.fillRect (r.reduced (1));
        g.setColour (c.withAlpha (0.22f));
        g.fillRect (nameArea.withX (1).withRight (getWidth() - 1));
        g.setColour (c);
        g.fillRect (r.reduced (1, 0).withTrimmedTop (1).withHeight (4));
    }
    if (track != nullptr)
        if (auto* f = view.session.folderOf (*track))
        {
            g.setColour (Theme::hasColour (*f) ? f->getColour() : juce::Colour (0xff8a8e94));
            g.fillRect (r.reduced (1, 0).withTrimmedBottom (1).withTop (r.getBottom() - 5));
        }

    // .sname
    if (! rename.isVisible())
    {
        g.setColour (Theme::text);
        g.setFont (Theme::font (11.5f, 600));
        g.drawText (shownName, nameArea, juce::Justification::centred, true);
    }

    // the FX tracks' empty pan row and arm row keep the faders level with the others (.sp20)

    // .fbox
    g.setColour (Theme::well);
    g.fillRoundedRectangle (fbox.toFloat(), 3.0f);
    g.setColour (Theme::cline);
    g.drawRoundedRectangle (fbox.toFloat().reduced (0.5f), 3.0f, 1.0f);

    // .ticks: +12, +6, 0, -6, -12, -24, -48 dB, where the fader's middle sits for each
    for (auto db : { 12, 6, 0, -6, -12, -24, -48 })
    {
        const double fromBottom = std::floor (6.5 + Headroom::posFromDb ((float) db) * 137.0 + 0.5) - 0.5;
        const float y = (float) ticksArea.getBottom() - (float) fromBottom - 1.0f;
        g.setColour (db == 0 ? juce::Colour (0xffa7abb1) : juce::Colour (0xff55585e));
        g.fillRect (juce::Rectangle<float> ((float) ticksArea.getX(), y, db == 0 ? 8.0f : 5.0f, 1.0f));
    }

    // .meter: the level as a bar from the bottom (red when it clips) and the held peak as a 2 px line
    auto& m = input.active() ? input.meter : meter;
    auto drawMeter = [&] (juce::Rectangle<int> area, float level, float peak)
    {
        if (area.isEmpty()) return;
        auto a = area.toFloat();
        g.setColour (juce::Colour (0xff0c0d0e));
        g.fillRoundedRectangle (a, 1.0f);
        const float h = a.getHeight() * LevelWatcher::toPos (level);
        g.setColour (level > 0.0f ? Theme::rec : juce::Colour (0xffc9ccd1));
        g.fillRect (a.withTop (a.getBottom() - h));
        if (peak > -60.0f)
        {
            g.setColour (Theme::text);
            g.fillRect (a.withTop (a.getBottom() - a.getHeight() * LevelWatcher::toPos (peak)).withHeight (2.0f));
        }
    };
    if (twoMeters)
    {
        drawMeter (meterL, m.level[0], m.peak[0]);
        drawMeter (meterR, m.level[1], m.peak[1]);
    }
    else
        drawMeter (meterL, juce::jmax (m.level[0], m.level[1]), juce::jmax (m.peak[0], m.peak[1]));

    // .vread
    g.setColour (Theme::well);
    g.fillRoundedRectangle (readout.toFloat(), 3.0f);
    g.setColour (Theme::cline);
    g.drawRoundedRectangle (readout.toFloat().reduced (0.5f), 3.0f, 1.0f);
    g.setColour (Theme::white);
    g.setFont (Theme::mono (11.0f));
    g.drawText (Fmt::db (fader.getValue(), 2) + " dB", readout, juce::Justification::centred, false);
}

void MixerStrip::mouseDown (const juce::MouseEvent& e)
{
    if (track == nullptr) return;
    if (e.mods.isPopupMenu())
    {
        if (onMenu) onMenu (*track);
        return;
    }
    if (nameArea.contains (e.getPosition()))
        view.selectTrack (track.get());
}

void MixerStrip::mouseUp (const juce::MouseEvent&) {}

void MixerStrip::mouseDoubleClick (const juce::MouseEvent& e)
{
    // double-click the name to rename it (.rn.c)
    if (track == nullptr || ! nameArea.contains (e.getPosition())) return;
    rename.setText (track->getName(), false);
    rename.setVisible (true);
    rename.grabKeyboardFocus();
    rename.selectAll();
    repaint (nameArea);
}

void MixerStrip::commitRename()
{
    if (! rename.isVisible()) return;
    rename.setVisible (false);
    auto name = rename.getText().trim().substring (0, 40);
    if (track != nullptr && name.isNotEmpty() && name != track->getName())
        view.session.renameTrack (*track, name);
    refresh();
}

//==============================================================================
MixerPanel::MixerPanel (ViewState& v) : view (v)
{
    setOpaque (true);
    addAndMakeVisible (viewport);
    viewport.setViewedComponent (&content, false);
    content.painter = [this] (juce::Graphics& g) { paintFolders (g); };
    content.onEmptyClick = [this] { if (view.selectedTrack.isValid()) view.selectTrack (nullptr); };   // between the strips: nothing selected
    viewport.setScrollBarsShown (false, true);
    viewport.setScrollBarThickness (8);
}

MixerPanel::~MixerPanel()
{
    releaseEdit();
}

void MixerPanel::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
    paintCbar (g, getWidth());
    if (master != nullptr)
    {
        g.setColour (Theme::edge);             // the line between the tracks and the master
        g.fillRect (getWidth() - masterStripW - 16 - 1, cbarH, 1, getHeight() - cbarH);
    }
    g.setColour (Theme::text);
    g.setFont (Theme::font (12.0f, 600));
    g.drawText ("Mixer", juce::Rectangle<int> (8, 0, 200, cbarH - 1), juce::Justification::centredLeft, false);
}

void MixerPanel::releaseEdit()
{
    cancelPendingUpdate();
    if (watched.isValid()) watched.removeListener (this);
    watched = {};
    if (transport != nullptr) transport->removeListener (this);
    transport = nullptr;
    strips.clear();
    master.reset();
}

void MixerPanel::editChanged()
{
    releaseEdit();
    watched = view.session.edit().state;
    watched.addListener (this);
    transport = &view.session.transport();
    transport->addListener (this);
    rebuild();
}

void MixerPanel::rebuild()
{
    auto tracks = view.session.tracks();
    tracks.removeIf ([] (te::AudioTrack* t) { return Session::isFolder (*t); });     // folders hold tracks; they have no strip
    juce::OwnedArray<MixerStrip> next;
    for (auto* t : tracks)
    {
        MixerStrip* s = nullptr;
        for (int i = 0; i < strips.size(); ++i)
            if (strips[i]->track.get() == t) { s = strips.removeAndReturn (i); break; }
        if (s == nullptr)
        {
            s = new MixerStrip (view, t);
            s->onMenu = [this] (te::AudioTrack& tr) { if (onMenu) onMenu (tr); };
            content.addAndMakeVisible (s);
        }
        next.add (s);
    }
    strips.clear();
    strips.swapWith (next);
    if (master == nullptr)
    {
        master = std::make_unique<MixerStrip> (view, nullptr);
        master->onMixMap = [this] { if (onMixMap) onMixMap(); };
        master->isMixMapOpen = [this] { return isMixMapOpen && isMixMapOpen(); };
        addAndMakeVisible (*master);            // not in the scrolling part: always at the right edge
    }
    for (auto* s : strips) s->refresh();
    master->refresh();
    resized();
}

void MixerPanel::resized()
{
    // .mix: strips 104 px wide, 5 px apart, 8 px in from the edges; the master (Stereo Out, a narrow strip)
    // locked to the right edge, the tracks scrolling to the left of it
    const int masterW = master != nullptr ? masterStripW + 8 + 8 + 1 : 0;
    viewport.setBounds (getLocalBounds().withTrimmedTop (cbarH).withTrimmedRight (masterW));
    const int h = juce::jmax (240, viewport.getHeight() - (viewport.isHorizontalScrollBarShown() ? 8 : 0));
    // tracks in folders: a row on top for the folders' names
    bool folders = false;
    for (auto* s : strips) if (s->track != nullptr && view.session.folderOf (*s->track) != nullptr) { folders = true; break; }
    const int top = folders ? 28 : 8;
    int x = 8;
    for (auto* s : strips) { s->setBounds (x, top, 104, h - top - 8); x += 104 + 5; }
    content.setSize (juce::jmax (x + 3, viewport.getWidth()), h);
    content.repaint();
    if (master != nullptr)
    {
        master->setBounds (getWidth() - 8 - masterStripW, cbarH + top, masterStripW, juce::jmax (120, juce::jmin (h, getHeight() - cbarH) - top - 8));
        master->setVisible (true);
        master->toFront (false);                    // always above the tracks' strips
    }
    repaint();
}

void MixerPanel::paintFolders (juce::Graphics& g)
{
    // one bar over each run of strips from the same folder
    for (int i = 0; i < strips.size();)
    {
        auto* f = strips[i]->track != nullptr ? view.session.folderOf (*strips[i]->track) : nullptr;
        int j = i + 1;
        while (j < strips.size() && f != nullptr && strips[j]->track != nullptr && view.session.folderOf (*strips[j]->track) == f) ++j;
        if (f != nullptr)
        {
            const auto c = Theme::hasColour (*f) ? f->getColour() : juce::Colour (0xff8a8e94);
            auto r = juce::Rectangle<int> (strips[i]->getX(), 6, strips[j - 1]->getRight() - strips[i]->getX(), 18);
            g.setColour (c.withAlpha (0.30f));
            g.fillRoundedRectangle (r.toFloat(), 4.0f);
            g.setColour (c);
            g.fillRoundedRectangle (r.toFloat().withWidth (4.0f), 1.5f);
            auto in = r.reduced (9, 0);
            Theme::icon (g, Theme::Icons::folder, in.removeFromLeft (12).withSizeKeepingCentre (12, 12).toFloat(), c, 2.2f);
            in.removeFromLeft (5);
            g.setColour (c.brighter (0.25f));
            g.setFont (Theme::font (11.0f, 600));
            g.drawText (f->getName(), in, juce::Justification::centredLeft, true);
        }
        i = j;
    }
}

void MixerPanel::timerCallback()
{
    if (! isShowing()) return;                     // minimised, or covered by another tab: nothing to show
    bool moved = false;
    for (auto* s : strips) moved = s->tick() || moved;
    if (master != nullptr) moved = master->tick() || moved;
    // quiet (stopped, no sound coming in): a few looks a second are enough to notice sound starting
    auto& tc = view.session.transport();
    quietTicks = moved || tc.isPlaying() || tc.isRecording() ? 0 : quietTicks + 1;
    const int want = quietTicks > 60 ? 6 : 30;
    if (getTimerInterval() != 1000 / want)
        startTimerHz (want);
}

//==============================================================================
// The chain's pieces
namespace
{
    // .pill: "Input 1" at the start, "Master" at the end
    struct Pill : public juce::Component, public juce::SettableTooltipClient
    {
        juce::String text;
        bool iconFirst = true;
        std::function<void()> onClick;
        int idealWidth() const    { return 12 + 13 + 7 + juce::GlyphArrangement::getStringWidthInt (Theme::font (11.5f), text) + 12 + 1; }
        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            g.setColour (juce::Colour (0xff1c1d1f));
            g.fillRoundedRectangle (r, 15.0f);
            g.setColour (isMouseOver() && onClick ? Theme::cline.brighter (0.2f) : juce::Colour (0xff3e4044));
            g.drawRoundedRectangle (r.reduced (0.5f), 15.0f, 1.0f);
            auto a = getLocalBounds().reduced (12, 0);
            auto ic = iconFirst ? a.removeFromLeft (13) : a.removeFromRight (13);
            Theme::icon (g, iconFirst ? Theme::Icons::in : Theme::Icons::out, ic.withSizeKeepingCentre (13, 13).toFloat(), Theme::dim);
            if (iconFirst) a.removeFromLeft (7); else a.removeFromRight (7);
            g.setColour (Theme::soft);
            g.setFont (Theme::font (11.5f));
            g.drawText (text, a, juce::Justification::centredLeft, false);
        }
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { repaint(); }
        void mouseUp (const juce::MouseEvent& e) override  { if (onClick && getLocalBounds().contains (e.getPosition())) onClick(); }
    };

    // .islot: the instrument of an instrument track (click to choose another)
    struct InstSlot : public juce::Component, public juce::SettableTooltipClient
    {
        juce::String name, patch;
        bool has = false;
        std::function<void()> onClick;
        InstSlot()   { setRepaintsOnMouseActivity (true); setTooltip ("Choose a VST instrument"); }
        int idealWidth() const
        {
            auto w = juce::jmax (juce::GlyphArrangement::getStringWidthInt (Theme::font (12.5f, 600), name),
                                 juce::GlyphArrangement::getStringWidthInt (Theme::font (11.0f), patch));
            return 6 + 24 + 9 + w + 9 + 11 + 14 + 1;
        }
        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            g.setColour (juce::Colour (0xff1c1d1f));
            g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
            g.setColour (has ? juce::Colour (0xff55585e) : Theme::cline);
            g.drawRoundedRectangle (r.reduced (0.5f), r.getHeight() * 0.5f, 1.0f);
            auto a = getLocalBounds().withTrimmedLeft (6).withTrimmedRight (14);
            auto ic = a.removeFromLeft (24).withSizeKeepingCentre (24, 24).toFloat();
            g.setColour (juce::Colour (0xff36383c));
            g.fillEllipse (ic);
            Theme::icon (g, Theme::Icons::kb, ic.withSizeKeepingCentre (13, 13), Theme::text);
            a.removeFromLeft (9);
            Theme::icon (g, Theme::Icons::down, a.removeFromRight (11).withSizeKeepingCentre (11, 11).toFloat(), has ? Theme::white : juce::Colour (0xffb9bcc2), 2.4f);
            a.removeFromRight (9);
            g.setColour (has ? Theme::white : juce::Colour (0xffb9bcc2));
            g.setFont (Theme::font (12.5f, 600));
            if (patch.isEmpty())
                g.drawText (name, a, juce::Justification::centredLeft, true);
            else
            {
                g.drawText (name, a.withHeight (16).withY (a.getCentreY() - 15), juce::Justification::centredLeft, true);
                g.setColour (Theme::dim);
                g.setFont (Theme::font (11.0f));
                g.drawText (patch, a.withHeight (14).withY (a.getCentreY() + 1), juce::Justification::centredLeft, true);
            }
        }
        void mouseUp (const juce::MouseEvent& e) override  { if (onClick && getLocalBounds().contains (e.getPosition())) onClick(); }
    };
}

// .card: one plugin; drag it to move it
struct ChainCard : public juce::Component, public juce::SettableTooltipClient
{
    te::Plugin::Ptr plugin;
    int index = 0;
    bool dragging = false;
    DButton power { DButton::Kind::cbtn, {}, Theme::Icons::power, DButton::Tone::pw }, remove { DButton::Kind::cbtn, {}, Theme::Icons::x },
            open { DButton::Kind::open, "Open" };
    juce::String kind;
    const char* icon = Theme::Icons::utility;
    std::function<void()> onRemove, onToggle;

    ChainCard (te::Plugin& p, int i) : plugin (&p), index (i)
    {
        setTooltip ("Drag to move");
        power.iconSize = 13.0f;   power.iconStroke = 2.6f;
        remove.iconSize = 11.0f;  remove.iconStroke = 2.4f;
        power.setTooltip ("On / off");
        remove.setTooltip ("Remove");
        open.setTooltip ("Open the plugin window");
        for (auto* b : { &power, &remove, &open }) addAndMakeVisible (b);
        power.setPressed (p.isEnabled());
        power.onClick = [this] { if (onToggle) onToggle(); };
        remove.onClick = [this] { if (auto f = onRemove) f(); };     // (a copy: removing the plugin deletes this card)
        open.onClick = [this] { plugin->showWindowExplicitly(); };
        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (&p))
        {
            auto k = PluginKinds::of (ext->desc);
            kind = k.group;
            icon = k.icon;
        }
        else
        {
            auto k = PluginKinds::of (p.getName(), {}, {}, p.isSynth());
            kind = k.group;
            icon = k.icon;
        }
    }
    void resized() override
    {
        auto head = getLocalBounds().removeFromTop (32).withTrimmedLeft (6).withTrimmedRight (4);
        power.setBounds (head.removeFromLeft (22).withSizeKeepingCentre (22, 22));
        remove.setBounds (head.removeFromRight (22).withSizeKeepingCentre (22, 22));
        auto body = getLocalBounds().withTrimmedTop (32).withTrimmedLeft (10).withTrimmedRight (8);
        const int ow = juce::GlyphArrangement::getStringWidthInt (Theme::font (11.0f), "Open") + 18;
        open.setBounds (body.removeFromRight (ow).withSizeKeepingCentre (ow, 24));
    }
    void paint (juce::Graphics& g) override
    {
        const bool on = plugin->isEnabled();
        juce::Graphics::ScopedSaveState s (g);
        if (dragging) g.setOpacity (0.35f);
        auto r = getLocalBounds().toFloat();
        juce::Path shape;
        shape.addRoundedRectangle (r, 8.0f);
        g.setColour (Theme::panel);
        g.fillPath (shape);
        {
            juce::Graphics::ScopedSaveState s2 (g);
            g.reduceClipRegion (shape);
            g.setColour (on ? juce::Colour (0xff2c2e31) : Theme::rail);
            g.fillRect (r.withHeight (32.0f));
            g.setColour (Theme::line);
            g.fillRect (r.withY (31.0f).withHeight (1.0f));
        }
        g.setColour (on ? juce::Colour (0xff3e4044) : juce::Colour (0xff2c2e31));
        g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);

        auto name = juce::Rectangle<int> (6 + 22 + 6, 0, getWidth() - (6 + 22 + 6) - (4 + 22 + 6), 32);
        g.setColour (on ? juce::Colour (0xffeceef0) : Theme::faint);
        g.setFont (Theme::font (12.5f, 600));
        g.drawText (plugin->getName(), name, juce::Justification::centredLeft, true);

        auto body = getLocalBounds().withTrimmedTop (32).withTrimmedLeft (10).withTrimmedRight (8);
        Theme::icon (g, icon, body.removeFromLeft (16).withSizeKeepingCentre (16, 16).toFloat(), on ? juce::Colour (0xffb9bcc2) : juce::Colour (0xff55585e), 1.8f);
        body.removeFromLeft (8);
        body.removeFromRight (open.getWidth() + 8);
        g.setColour (Theme::mute);
        g.setFont (Theme::font (11.0f));
        g.drawText (kind, body, juce::Justification::centredLeft, true);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging || e.getDistanceFromDragStart() < 5) return;
        if (auto* c = juce::DragAndDropContainer::findParentDragContainerFor (this))
        {
            dragging = true;
            repaint();
            juce::Image img (juce::Image::ARGB, getWidth(), getHeight(), true);
            {
                juce::Graphics g (img);
                dragging = false;
                paintEntireComponent (g, false);
                dragging = true;
            }
            c->startDragging ("chaincard:" + juce::String (index), this, juce::ScaledImage (img), true);
        }
    }
    void mouseUp (const juce::MouseEvent&) override  { if (dragging) { dragging = false; repaint(); } }
};

// The row of pieces; it also takes the drops (plugins from the browser, cards being moved).
class ChainPanel::Row : public juce::Component, public juce::DragAndDropTarget
{
public:
    explicit Row (ChainPanel& p) : owner (p)
    {
        addAndMakeVisible (inPill);
        addAndMakeVisible (outPill);
        addChildComponent (slot);
        addChildComponent (openInst);
        addAndMakeVisible (dropZone);
        outPill.iconFirst = false;
        openInst.setTooltip ("Open the instrument window");
        dropZone.setTooltip ("Add a plugin");
        dropZone.setMouseCursor (juce::MouseCursor::PointingHandCursor);
        dropZone.addMouseListener (this, false);
    }

    void build (te::AudioTrack* track, bool master, const juce::Array<te::Plugin*>& fx, Session& s)
    {
        cards.clear();
        over = -1;
        isInst = track != nullptr && Session::kindOf (*track) == TrackKind::instrument;
        isFolder = track != nullptr && Session::isFolder (*track);
        // a folder holds tracks, not plugins: just a line saying so
        for (juce::Component* c : { (juce::Component*) &dropZone, (juce::Component*) &outPill })
            c->setVisible (! isFolder);
        inPill.setVisible (! isInst && ! isFolder);
        if (isFolder) { openInst.setVisible (false); slot.setVisible (false); layout(); return; }
        slot.setVisible (isInst);
        inPill.onClick = nullptr;
        inPill.setTooltip ({});
        if (master)                 inPill.text = "All tracks";
        else if (track == nullptr)  inPill.text = {};
        else if (Session::kindOf (*track) == TrackKind::fx) inPill.text = "Sends";
        else if (! isInst)
        {
            auto i = s.inputChoice (*track);
            auto names = s.inputChoices (*track);
            inPill.text = i >= 0 && i < names.size() ? names[i] : juce::String ("No input");
            inPill.setTooltip ("Input");
            inPill.onClick = [this, id = track->itemID, &s]
            {
                auto* t = dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.edit(), id));
                if (t == nullptr) return;
                juce::PopupMenu m;
                m.addSectionHeader ("Input for " + t->getName());
                auto names2 = s.inputChoices (*t);
                auto cur = s.inputChoice (*t);
                DButton::addItem (m, 1, "None", nullptr, true, {}, cur < 0 ? juce::String::fromUTF8 ("\xe2\x9c\x93") : juce::String());
                for (int k = 0; k < names2.size(); ++k)
                    DButton::addItem (m, 2 + k, names2[k], nullptr, true, {}, k == cur ? juce::String::fromUTF8 ("\xe2\x9c\x93") : juce::String());
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&inPill).withMinimumWidth (200),
                                 [&s, id] (int r)
                {
                    if (r <= 0) return;
                    if (auto* tr = dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.edit(), id)))
                    {
                        s.mark ("Input");
                        s.setInputChoice (*tr, r - 2);
                    }
                });
            };
        }
        if (isInst)
        {
            auto* inst = s.instrumentOf (*track);
            slot.has = inst != nullptr;
            slot.name = inst != nullptr ? inst->getName() : juce::String ("Choose instrument");
            slot.patch = {};
            if (auto* ext = dynamic_cast<te::ExternalPlugin*> (inst))
            {
                auto pn = ext->getNumPrograms() > 0 ? ext->getCurrentProgramName().trim() : juce::String();
                slot.patch = pn.isNotEmpty() && pn != "Default" && pn != "Init" ? pn : juce::String();
            }
            slot.onClick = [this, id = track->itemID, &s]
            {
                if (auto* t = dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.edit(), id)); t != nullptr && owner.onChooseInstrument)
                    owner.onChooseInstrument (*t);
            };
            openInst.setVisible (inst != nullptr);
            // looked up when clicked: nothing here may keep a plugin alive after its project closes
            openInst.onClick = [id = track->itemID, &s]
            {
                if (auto* t = dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.edit(), id)))
                    if (auto* p = s.instrumentOf (*t)) p->showWindowExplicitly();
            };
        }
        else
            openInst.setVisible (false);

        for (int i = 0; i < fx.size(); ++i)
        {
            auto* c = cards.add (new ChainCard (*fx[i], i));
            addAndMakeVisible (c);
            c->onToggle = [this, c] { owner.view.session.mark ("Bypass"); c->plugin->setEnabled (! c->plugin->isEnabled()); };
            c->onRemove = [this, c]
            {
                owner.view.session.mark ("Remove plugin");
                te::Plugin::Ptr p = c->plugin;          // the card goes when the chain rebuilds; the plugin is removed first
                p->deleteFromParent();
            };
        }
        outPill.text = master ? "Speakers" : "Master";
        layout();
    }

    void clear()
    {
        cards.clear();
        slot.onClick = nullptr;
        openInst.onClick = nullptr;
        inPill.onClick = nullptr;
        isInst = false;
        slot.setVisible (false);
        openInst.setVisible (false);
        inPill.text = {};
        layout();
    }

    int layout()
    {
        // .chainw: 24 px in from the sides; everything 96 tall and centred
        const int cy = getHeight() / 2;
        int x = 24;
        links.clear();
        if (isFolder) { wireX = -1000; repaint(); return 0; }
        if (isInst)
        {
            const int w = slot.idealWidth();
            slot.setBounds (x, cy - 18, w, 36);
            x += w;
            if (openInst.isVisible())
            {
                x += 6;
                const int ow = juce::GlyphArrangement::getStringWidthInt (Theme::font (11.0f), "Open") + 18;
                openInst.setBounds (x, cy - 12, ow, 24);
                x += ow;
            }
        }
        else
        {
            const int w = inPill.idealWidth();
            inPill.setBounds (x, cy - 15, w, 30);
            x += w;
        }
        for (auto* c : cards)
        {
            links.push_back (x);
            x += 28;
            c->setBounds (x, cy - 48, 150, 96);
            x += 150;
        }
        links.push_back (x);
        x += 28;
        dropZone.setBounds (x, cy - 48, 112, 96);
        x += 112;
        wireX = x;
        x += 28;
        const int w = outPill.idealWidth();
        outPill.setBounds (x, cy - 15, w, 30);
        x += w + 24;
        repaint();
        return x;
    }

    void resized() override  { layout(); }

    void paint (juce::Graphics& g) override
    {
        const float cy = (float) (getHeight() / 2);
        if (isFolder) return;               // a folder holds no plugins: nothing to show
        // .link: a 1.5 px line; where a drop would go, a 2 px bar in the middle
        for (int i = 0; i < (int) links.size(); ++i)
        {
            g.setColour (juce::Colour (0xff4a4c51));
            g.fillRect (juce::Rectangle<float> ((float) links[(size_t) i], cy - 0.75f, 28.0f, 1.5f));
            if (i == over)
            {
                g.setColour (Theme::text);
                g.fillRoundedRectangle (juce::Rectangle<float> ((float) links[(size_t) i] + 13.0f, cy - 48.0f, 2.0f, 96.0f), 1.0f);
            }
        }
        g.setColour (juce::Colour (0xff4a4c51));
        g.fillRect (juce::Rectangle<float> ((float) wireX, cy - 0.75f, 28.0f, 1.5f));

        // .dropz: dashed, "Drop a plugin"
        auto dz = dropZone.getBounds().toFloat().reduced (0.75f);
        juce::Path box, dashed;
        box.addRoundedRectangle (dz, 8.0f);
        const float dashes[] = { 4.0f, 3.0f };
        juce::PathStrokeType (1.5f).createDashedStroke (dashed, box, dashes, 2);
        g.setColour (over == (int) links.size() - 1 ? Theme::text : Theme::line2);
        g.fillPath (dashed);
        Theme::icon (g, Theme::Icons::plus, juce::Rectangle<float> (16.0f, 16.0f).withCentre ({ dz.getCentreX(), dz.getCentreY() - 10.0f }), Theme::faint);
        g.setColour (Theme::faint);
        g.setFont (Theme::font (11.0f));
        g.drawText ("Drop a plugin", dz.withTop (dz.getCentreY() + 1.0f).withHeight (16.0f), juce::Justification::centred, false);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.eventComponent == &dropZone && dropZone.getLocalBounds().contains (e.getPosition()) && owner.onAddPlugin)
            owner.onAddPlugin();
    }

    // ---- drops
    bool isInterestedInDragSource (const SourceDetails& d) override
    {
        auto s = d.description.toString();
        return ! isFolder && (s.startsWith ("plugin:") || s.startsWith ("chaincard:"));
    }
    int slotAt (juce::Point<int> p) const
    {
        // the gap nearest the mouse; past the last card, the end
        int best = (int) links.size() - 1, bestD = INT_MAX;
        for (int i = 0; i < (int) links.size(); ++i)
            if (auto dist = std::abs (p.x - (links[(size_t) i] + 14)); dist < bestD) { bestD = dist; best = i; }
        if (dropZone.getBounds().contains (p)) best = (int) links.size() - 1;
        return best;
    }
    void itemDragMove (const SourceDetails& d) override
    {
        auto s = d.description.toString();
        int o = slotAt (d.localPosition);
        if (s.startsWith ("plugin:") && isInst && slot.getBounds().expanded (8).contains (d.localPosition)) o = -2;
        if (o != over) { over = o; repaint(); }
    }
    void itemDragExit (const SourceDetails&) override   { over = -1; repaint(); }
    void itemDropped (const SourceDetails& d) override
    {
        auto s = d.description.toString();
        const int at = over == -2 ? -2 : slotAt (d.localPosition);
        over = -1;
        repaint();
        if (s.startsWith ("chaincard:"))
        {
            const int from = s.fromFirstOccurrenceOf (":", false, false).getIntValue();
            for (auto* c : cards) if (c->dragging) { c->dragging = false; c->repaint(); }
            owner.moveCard (from, at);
            return;
        }
        if (owner.onPluginDropped)
            owner.onPluginDropped (s.fromFirstOccurrenceOf ("plugin:", false, false), owner.master ? nullptr : owner.view.selected(), at == -2 ? -1 : at);
    }

    juce::OwnedArray<ChainCard> cards;
private:
    ChainPanel& owner;
    Pill inPill, outPill;
    InstSlot slot;
    DButton openInst { DButton::Kind::open, "Open" };
    struct DropZone : juce::Component, juce::SettableTooltipClient {} dropZone;
    std::vector<int> links;
    int wireX = 0, over = -1;
    bool isInst = false, isFolder = false;
};

ChainPanel::ChainPanel (ViewState& v) : view (v), row (std::make_unique<Row> (*this))
{
    setOpaque (true);
    addAndMakeVisible (target);
    addAndMakeVisible (bypassAll);
    addAndMakeVisible (scroller);
    scroller.setViewedComponent (row.get(), false);
    scroller.setScrollBarsShown (false, true);
    scroller.setScrollBarThickness (8);
    Theme::setKind (target, "fsel");
    target.getProperties().set ("bold", true);
    target.setTooltip ("Chain for");
    target.onChange = [this]
    {
        auto id = target.getSelectedId();
        if (id == 1) { master = true; rebuild(); return; }
        master = false;
        auto tracks = view.session.tracks();
        if (auto* t = tracks[id - 2]) view.selectTrack (t);
        rebuild();
    };
    bypassAll.onClick = [this]
    {
        auto list = effects();
        bool any = false;
        for (auto* p : list) any = any || p->isEnabled();
        view.session.mark ("Bypass all");
        for (auto* p : list) p->setEnabled (! any);
    };
    view.addChangeListener (this);
}

ChainPanel::~ChainPanel()
{
    view.removeChangeListener (this);
    releaseEdit();
}

void ChainPanel::releaseEdit()
{
    cancelPendingUpdate();
    if (watched.isValid()) watched.removeListener (this);
    watched = {};
    row->cards.clear();
    row->clear();
}

void ChainPanel::editChanged()
{
    releaseEdit();
    master = false;
    watched = view.session.edit().state;
    watched.addListener (this);
    rebuild();
}

void ChainPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // picking a track anywhere shows its chain
    if (view.selectedTrack != lastSelected)
    {
        lastSelected = view.selectedTrack;
        master = false;
        triggerAsyncUpdate();
    }
}

juce::Array<te::Plugin*> ChainPanel::effects() const
{
    juce::Array<te::Plugin*> out;
    if (master)
    {
        for (auto* p : view.session.edit().getMasterPluginList().getPlugins())
            if (dynamic_cast<te::VolumeAndPanPlugin*> (p) == nullptr && dynamic_cast<te::LevelMeterPlugin*> (p) == nullptr
                && dynamic_cast<HeadroomPlugin*> (p) == nullptr)
                out.add (p);
        return out;
    }
    if (auto* t = view.selected())
        for (auto* p : Session::userPlugins (*t))
            if (! p->isSynth()) out.add (p);
    return out;
}

void ChainPanel::moveCard (int from, int to)
{
    auto list = effects();
    if (from < 0 || from >= list.size() || to < 0 || to == from || to == from + 1) return;
    auto parent = list[from]->state.getParent();
    const int a = parent.indexOf (list[from]->state);
    const int b = to > from ? parent.indexOf (list[to - 1]->state) : parent.indexOf (list[to]->state);
    if (a < 0 || b < 0) return;
    view.session.mark ("Move plugin");
    parent.moveChild (a, b, &view.session.edit().getUndoManager());
}

void ChainPanel::fillTarget()
{
    target.clear (juce::dontSendNotification);
    auto tracks = view.session.tracks();
    for (int i = 0; i < tracks.size(); ++i)
        if (! Session::isFolder (*tracks[i]))
            target.addItem (tracks[i]->getName(), i + 2);
    target.addItem ("Stereo out (Master)", 1);
    if (master) target.setSelectedId (1, juce::dontSendNotification);
    else if (auto* t = view.selected())
    {
        if (Session::isFolder (*t)) target.setText (t->getName(), juce::dontSendNotification);
        else                        target.setSelectedId (tracks.indexOf (t) + 2, juce::dontSendNotification);
    }
}

void ChainPanel::rebuild()
{
    lastSelected = view.selectedTrack;
    fillTarget();
    auto list = effects();
    int on = 0;
    for (auto* p : list) if (p->isEnabled()) ++on;
    bypassAll.setPressed (list.size() > 0 && on == 0);
    bypassAll.setVisible (master || view.selected() == nullptr || ! Session::isFolder (*view.selected()));
    row->build (master ? nullptr : view.selected(), master, list, view.session);
    resized();
    repaint();
}

void ChainPanel::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
    paintCbar (g, getWidth());
}

void ChainPanel::resized()
{
    auto bar = getLocalBounds().removeFromTop (cbarH - 1).reduced (8, 0);
    const int bw = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), "Bypass all") + 22;
    bypassAll.setBounds (bar.removeFromRight (bw).withSizeKeepingCentre (bw, 26));
    int tw = 60;
    for (int i = 0; i < target.getNumItems(); ++i)
        tw = juce::jmax (tw, juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f, 600), target.getItemText (i)) + 16 + 22);
    target.setBounds (bar.removeFromLeft (juce::jmin (tw, bar.getWidth() - 8)).withSizeKeepingCentre (juce::jmin (tw, bar.getWidth() - 8), 26));

    scroller.setBounds (getLocalBounds().withTrimmedTop (cbarH));
    const int h = scroller.getHeight() - 8;
    row->setSize (getWidth(), h);
    const int w = row->layout();
    row->setSize (juce::jmax (w, scroller.getWidth()), h);
}

//==============================================================================
// Pop-ups
namespace Pops
{
    // the rows belong to the box: deleted with it
    struct Holder : juce::Component
    {
        ~Holder() override { deleteAllChildren(); }
    };

    void sends (Session& s, te::AudioTrack& t, std::function<void()> changed)
    {
        // "Send <track> to": tick an FX track to send to it (at -6 dB; its level is in the automation lane)
        auto body = std::make_unique<Holder>();
        auto fx = s.fxTracks();
        const int w = 220 - 12;
        if (fx.isEmpty())
        {
            auto* l = new juce::Label ({}, "No FX tracks yet");
            l->setFont (Theme::font (12.0f));
            l->setColour (juce::Label::textColourId, Theme::mute);
            l->setBorderSize ({ 2, 8, 8, 8 });
            l->setBounds (0, 0, w, 28);
            body->addAndMakeVisible (l);
            body->setSize (w, 28);
        }
        int y = 0;
        for (auto* f : fx)
        {
            const int bus = s.busOf (*f);
            auto* row = new CheckRow (f->getName(), s.sendTo (t, bus) != nullptr);
            row->setBounds (0, y, w, 28);
            y += 28;
            row->onToggle = [&s, id = t.itemID, fxId = f->itemID, bus, changed] (bool on)
            {
                auto* tr = dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.edit(), id));
                auto* fxt = dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.edit(), fxId));
                if (tr == nullptr || fxt == nullptr) return;
                s.mark ("Send");
                if (on) { if (auto* as = s.addSend (*tr, *fxt)) as->setGainDb (-6.0f); }
                else    s.removeSend (*tr, bus);
                if (changed) changed();
            };
            body->addAndMakeVisible (row);
        }
        if (! fx.isEmpty()) body->setSize (w, y);
        Pop::show (std::move (body), "Send " + t.getName() + " to");
    }

    // "Instrument for <track>": a search box over your VST instruments; the one in use is ticked
    class InstrumentList : public juce::Component
    {
    public:
        InstrumentList (juce::Array<juce::PluginDescription> all, juce::String now, std::function<void (const juce::String&)> pickFn)
            : items (std::move (all)), current (std::move (now)), pick (std::move (pickFn)), list (*this)
        {
            addAndMakeVisible (search);
            addAndMakeVisible (scroller);
            scroller.setViewedComponent (&list, false);
            scroller.setScrollBarsShown (true, false);
            scroller.setScrollBarThickness (8);
            Theme::setKind (search, "srch");
            search.setFont (Theme::font (12.0f));
            search.setIndents (8, 6);
            search.setTextToShowWhenEmpty ("Search instruments", Theme::faint);
            search.onTextChange = [this] { filter(); };
            search.onEscapeKey = [] { Pop::close(); };
            search.onReturnKey = [this] { if (shown.size() == 1) choose (0); };
            filter();
            setSize (280 - 12, juce::jmin (400 - 12 - 25, 34 + juce::jmax (38, shown.size() * 38)));
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<juce::TextEditor> (&search)] { if (safe != nullptr) safe->grabKeyboardFocus(); });
        }
        void resized() override
        {
            search.setBounds (2, 0, getWidth() - 4, 28);
            scroller.setBounds (0, 34, getWidth(), getHeight() - 34);
            list.setSize (scroller.getWidth() - (list.getHeight() > scroller.getHeight() ? 8 : 0), juce::jmax (38, shown.size() * 38));
        }
        void choose (int i)
        {
            if (i < 0 || i >= shown.size()) return;
            auto key = "ext:" + items.getReference (shown[i]).createIdentifierString();
            auto fn = pick;
            Pop::close();
            if (fn) fn (key);
        }
    private:
        struct List : public juce::Component
        {
            InstrumentList& o;
            int hover = -1;
            explicit List (InstrumentList& x) : o (x) {}
            void paint (juce::Graphics& g) override
            {
                if (o.shown.isEmpty())
                {
                    g.setColour (Theme::mute);
                    g.setFont (Theme::font (12.0f));
                    g.drawFittedText (o.items.isEmpty() ? "No instruments found" : "Nothing matches",
                                      getLocalBounds().reduced (8, 0), juce::Justification::centredLeft, 2);
                    return;
                }
                for (int i = 0; i < o.shown.size(); ++i)
                {
                    auto r = juce::Rectangle<int> (0, i * 38, getWidth(), 38);
                    if (! g.clipRegionIntersects (r)) continue;
                    auto& d = o.items.getReference (o.shown[i]);
                    const bool on = d.name == o.current;
                    if (on)         { g.setColour (juce::Colour (0xff36383c)); g.fillRoundedRectangle (r.toFloat(), 6.0f); }
                    if (i == hover) { g.setColour (Theme::line2); g.fillRoundedRectangle (r.toFloat(), 6.0f); }
                    auto box = juce::Rectangle<float> (8.0f, (float) r.getY() + 5.0f, 28.0f, 28.0f);
                    g.setColour (juce::Colour (0xff36383c));
                    g.fillRoundedRectangle (box, 7.0f);
                    Theme::icon (g, PluginKinds::of (d).icon, box.withSizeKeepingCentre (15.0f, 15.0f), Theme::text);
                    auto t = r.withTrimmedLeft (46).withTrimmedRight (on ? 28 : 8);
                    g.setColour (Theme::text);
                    g.setFont (Theme::font (12.5f, 500));
                    g.drawText (d.name, t, juce::Justification::centredLeft, true);
                    if (on)
                        Theme::icon (g, Theme::Icons::check, juce::Rectangle<float> (14.0f, 14.0f).withCentre ({ (float) r.getRight() - 16.0f, (float) r.getCentreY() }), Theme::text, 2.6f);
                }
            }
            void mouseMove (const juce::MouseEvent& e) override { auto h = e.y / 38; if (h >= o.shown.size()) h = -1; if (h != hover) { hover = h; repaint(); } }
            void mouseExit (const juce::MouseEvent&) override   { hover = -1; repaint(); }
            void mouseUp (const juce::MouseEvent& e) override   { if (getLocalBounds().contains (e.getPosition())) o.choose (e.y / 38); }
        };
        void filter()
        {
            auto q = search.getText().trim().toLowerCase();
            shown.clear();
            for (int i = 0; i < items.size(); ++i)
                if (q.isEmpty() || (items[i].name + " " + items[i].manufacturerName).toLowerCase().contains (q))
                    shown.add (i);
            resized();
            list.repaint();
        }
        juce::Array<juce::PluginDescription> items;
        juce::Array<int> shown;
        juce::String current;
        std::function<void (const juce::String&)> pick;
        juce::TextEditor search;
        juce::Viewport scroller;
        List list;
    };

    void instruments (te::Engine& e, te::AudioTrack& t, te::Plugin* now, std::function<void (const juce::String&)> pick)
    {
        Pop::show (std::make_unique<InstrumentList> (Browser::instrumentList (e), now != nullptr ? now->getName() : juce::String(), std::move (pick)),
                   "Instrument for " + t.getName());
    }
}
