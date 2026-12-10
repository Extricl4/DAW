#include "Mixer.h"

MixerStrip::MixerStrip (ViewState& v, te::AudioTrack* t) : track (t), view (v)
{
    setOpaque (true);
    Faders::setupVolume (fader, true);
    Faders::setupPan (pan, true);
    addAndMakeVisible (fader);
    addAndMakeVisible (pan);
    fader.onDragStart = [this] { view.session.mark ("Volume"); };
    pan.onDragStart = [this] { view.session.mark ("Pan"); };
    fader.onValueChange = [this] { if (auto* vp = vol()) vp->setVolumeDb ((float) fader.getValue()); repaint (dbArea); };
    pan.onValueChange = [this] { if (auto* vp = vol()) vp->setPan ((float) pan.getValue()); };

    if (track != nullptr)
    {
        for (auto* b : { &mute, &solo, &arm, &mon })
            addAndMakeVisible (b);
        mute.onClick = [this] { view.session.mark ("Mute"); track->setMute (! track->isMuted (false)); refresh(); };
        solo.onClick = [this] { view.session.mark ("Solo"); track->setSolo (! track->isSolo (false)); refresh(); };
        arm.onClick  = [this] { view.session.setArmed (*track, ! view.session.isArmed (*track)); refresh(); };
        mon.onClick  = [this] { view.session.setMonitoring (*track, ! view.session.isMonitoring (*track)); refresh(); };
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

void MixerStrip::refresh()
{
    if (auto* vp = vol())
    {
        if (! fader.isMouseButtonDown()) fader.setValue (vp->getVolumeDb(), juce::dontSendNotification);
        if (! pan.isMouseButtonDown())   pan.setValue (vp->getPan(), juce::dontSendNotification);
    }
    if (track != nullptr)
    {
        mute.setLit (track->isMuted (false));
        solo.setLit (track->isSolo (false));
        arm.setLit (view.session.isArmed (*track));
        mon.setLit (view.session.isMonitoring (*track));
        mon.setVisible (Session::kindOf (*track) == TrackKind::audio);
        arm.setVisible (Session::kindOf (*track) != TrackKind::fx);
        buildSends();
    }
    resized();
    repaint();
}

void MixerStrip::buildSends()
{
    juce::Array<int> buses;
    juce::StringArray names;
    if (Session::kindOf (*track) != TrackKind::fx)
        for (auto* fx : view.session.fxTracks())
        {
            buses.add (view.session.busOf (*fx));
            names.add (fx->getName());
        }
    if (buses != sendBuses || names != sendNames)
    {
        sends.clear();
        sendBuses = buses;
        sendNames = names;
        for (int i = 0; i < buses.size(); ++i)
        {
            auto* k = sends.add (new juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox));
            k->setRange (-60.0, 6.0, 0.1);
            k->setSkewFactorFromMidPoint (-12.0);
            k->setDoubleClickReturnValue (true, -60.0);
            k->setPopupDisplayEnabled (true, true, nullptr);
            k->textFromValueFunction = [] (double v) { return v <= -59.9 ? juce::String ("off") : juce::String (v, 1) + " dB"; };
            k->setTooltip ("Send to " + names[i]);
            auto bus = buses[i];
            k->onDragStart = [this] { view.session.mark ("Send level"); };
            k->onValueChange = [this, k, bus]
            {
                auto* as = view.session.sendTo (*track, bus);
                if (as == nullptr && k->getValue() > -59.9)
                    for (auto* fx : view.session.fxTracks())
                        if (view.session.busOf (*fx) == bus) as = view.session.addSend (*track, *fx);
                if (as != nullptr) as->setGainDb ((float) k->getValue());
            };
            addAndMakeVisible (k);
        }
    }
    for (int i = 0; i < sends.size(); ++i)
        if (! sends[i]->isMouseButtonDown())
        {
            auto* as = view.session.sendTo (*track, sendBuses[i]);
            sends[i]->setValue (as != nullptr ? as->getGainDb() : -60.0, juce::dontSendNotification);
        }
}

void MixerStrip::tick()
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
    const bool inMoved = track != nullptr && input.update (view.session.armedInput (*track));
    const bool outMoved = meter.update();
    if (inMoved || (outMoved && ! input.active()))
        repaint (meterArea);
}

void MixerStrip::resized()
{
    auto r = getLocalBounds().reduced (6);
    nameArea = r.removeFromTop (20);
    r.removeFromTop (4);
    pan.setBounds (r.removeFromTop (34).withSizeKeepingCentre (34, 34));
    r.removeFromTop (6);
    for (auto* k : sends)
    {
        auto row = r.removeFromTop (24);
        k->setBounds (row.removeFromLeft (24));
        r.removeFromTop (2);
    }
    if (! sends.isEmpty()) r.removeFromTop (4);
    if (track != nullptr)
    {
        auto row = r.removeFromTop (20);
        auto w = (row.getWidth() - 4) / 2;
        mute.setBounds (row.removeFromLeft (w));
        solo.setBounds (row.removeFromRight (w));
        r.removeFromTop (4);
        row = r.removeFromTop (20);
        arm.setBounds (row.removeFromLeft (w));
        mon.setBounds (row.removeFromRight (w));
        r.removeFromTop (8);
    }
    dbArea = r.removeFromBottom (18);
    r.removeFromBottom (4);
    meterArea = r.removeFromRight (12).reduced (0, 4);
    r.removeFromRight (4);
    fader.setBounds (r);
}

void MixerStrip::paint (juce::Graphics& g)
{
    const bool sel = track != nullptr && track->itemID == view.selectedTrack;
    g.fillAll (sel ? juce::Colour (0xff2d2f33) : juce::Colour (0xff27282b));
    g.setColour (Theme::line);
    g.drawRect (getLocalBounds(), 1);
    g.setColour (Theme::text);
    g.setFont (Theme::ui (12.0f, true));
    g.drawText (track != nullptr ? track->getName() : juce::String ("Master"), nameArea, juce::Justification::centred, true);
    g.setFont (Theme::ui (10.5f));
    g.setColour (Theme::dim);
    for (int i = 0; i < sends.size(); ++i)
        g.drawText (sendNames[i], sends[i]->getBounds().withX (sends[i]->getRight() + 4).withWidth (getWidth() - sends[i]->getRight() - 8), juce::Justification::centredLeft, true);
    (input.active() ? input.meter : meter).draw (g, meterArea.toFloat());
    g.setColour (Theme::well);
    g.fillRoundedRectangle (dbArea.toFloat(), 3.0f);
    g.setColour (Theme::soft);
    g.setFont (Theme::mono (11.0f));
    if (auto* vp = vol())
        g.drawText (Faders::dbText (vp->getVolumeDb()) + " dB", dbArea, juce::Justification::centred, false);
}

void MixerStrip::mouseDown (const juce::MouseEvent& e)
{
    if (track == nullptr) return;
    if (e.mods.isPopupMenu()) { if (onMenu) onMenu (e, *track); return; }
    view.selectTrack (track.get());
}

//==============================================================================
MixerPanel::MixerPanel (ViewState& v) : view (v)
{
    addAndMakeVisible (viewport);
    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (false, true);
}

MixerPanel::~MixerPanel()
{
    releaseEdit();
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
    juce::OwnedArray<MixerStrip> next;
    for (auto* t : tracks)
    {
        MixerStrip* s = nullptr;
        for (int i = 0; i < strips.size(); ++i)
            if (strips[i]->track.get() == t) { s = strips.removeAndReturn (i); break; }
        if (s == nullptr)
        {
            s = new MixerStrip (view, t);
            s->onMenu = [this] (const juce::MouseEvent& e, te::AudioTrack& tr) { if (onMenu) onMenu (e, tr); };
            content.addAndMakeVisible (s);
        }
        next.add (s);
    }
    strips.clear();
    strips.swapWith (next);
    if (master == nullptr)
    {
        master = std::make_unique<MixerStrip> (view, nullptr);
        content.addAndMakeVisible (*master);
    }
    for (auto* s : strips) s->refresh();
    master->refresh();
    resized();
}

void MixerPanel::resized()
{
    viewport.setBounds (getLocalBounds());
    const int w = 96, h = juce::jmax (200, getHeight() - (viewport.isHorizontalScrollBarShown() ? 10 : 0));
    int x = 6;
    for (auto* s : strips) { s->setBounds (x, 0, w, h); x += w + 4; }
    if (master != nullptr) { x += 10; master->setBounds (x, 0, w, h); x += w + 6; }
    content.setSize (juce::jmax (x, getWidth()), h);
}

void MixerPanel::timerCallback()
{
    for (auto* s : strips) s->tick();
    if (master != nullptr) master->tick();
}

//==============================================================================
ChainPanel::Row::Row (ChainPanel& o, te::Plugin& p) : owner (o), plugin (&p)
{
    for (auto* c : std::initializer_list<juce::Component*> { &power, &open, &up, &down, &remove })
        addAndMakeVisible (c);
    power.setTooltip ("On / bypass");
    power.setLit (p.isEnabled());
    power.onClick = [this] { owner.view.session.mark ("Bypass"); plugin->setEnabled (! plugin->isEnabled()); power.setLit (plugin->isEnabled()); };
    open.onClick = [this] { plugin->showWindowExplicitly(); };
    up.onClick = [this] { owner.move (*plugin, -1); };
    down.onClick = [this] { owner.move (*plugin, 1); };
    remove.onClick = [this] { owner.view.session.mark ("Remove plugin"); plugin->deleteFromParent(); };
}

void ChainPanel::Row::paint (juce::Graphics& g)
{
    g.setColour (juce::Colour (0xff2a2b2e));
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 5.0f);
    g.setColour (Theme::line2);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 5.0f, 1.0f);
    g.setColour (plugin->isEnabled() ? Theme::text : Theme::dim);
    g.setFont (Theme::ui (13.0f, true));
    g.drawText (plugin->getName(), getLocalBounds().withTrimmedLeft (40).withTrimmedRight (280), juce::Justification::centredLeft, true);
    if (plugin->isSynth())
    {
        g.setColour (Theme::dim);
        g.setFont (Theme::ui (11.0f));
        g.drawText ("Instrument", getLocalBounds().withTrimmedRight (284), juce::Justification::centredRight, false);
    }
}

void ChainPanel::Row::resized()
{
    auto r = getLocalBounds().reduced (8, 7);
    power.setBounds (r.removeFromLeft (22));
    remove.setBounds (r.removeFromRight (70));
    r.removeFromRight (4);
    down.setBounds (r.removeFromRight (52));
    r.removeFromRight (4);
    up.setBounds (r.removeFromRight (40));
    r.removeFromRight (4);
    open.setBounds (r.removeFromRight (60));
}

ChainPanel::ChainPanel (ViewState& v) : view (v)
{
    addAndMakeVisible (title);
    addAndMakeVisible (add);
    title.setFont (Theme::ui (13.0f, true));
    add.onClick = [this] { if (onAddPlugin) onAddPlugin(); };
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
    rows.clear();
}

void ChainPanel::editChanged()
{
    releaseEdit();
    watched = view.session.edit().state;
    watched.addListener (this);
    rebuild();
}

void ChainPanel::rebuild()
{
    rows.clear();
    auto* t = view.selected();
    title.setText (t != nullptr ? t->getName() : juce::String(), juce::dontSendNotification);
    add.setVisible (t != nullptr);
    if (t != nullptr)
        for (auto* p : Session::userPlugins (*t))
            addAndMakeVisible (rows.add (new Row (*this, *p)));
    resized();
    repaint();
}

void ChainPanel::move (te::Plugin& p, int delta)
{
    auto* t = view.selected();
    if (t == nullptr) return;
    auto list = Session::userPlugins (*t);
    auto i = list.indexOf (&p), j = i + delta;
    if (i < 0 || j < 0 || j >= list.size() || p.isSynth() || list[j]->isSynth()) return;
    auto parent = p.state.getParent();
    view.session.mark ("Move plugin");
    parent.moveChild (parent.indexOf (p.state), parent.indexOf (list[j]->state), &view.session.edit().getUndoManager());
}

void ChainPanel::itemDropped (const SourceDetails& d)
{
    if (onPluginDropped)
        onPluginDropped (d.description.toString().fromFirstOccurrenceOf ("plugin:", false, false), view.selected());
}

void ChainPanel::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
}

void ChainPanel::resized()
{
    auto r = getLocalBounds().reduced (12, 10);
    auto top = r.removeFromTop (26);
    add.setBounds (top.removeFromRight (120));
    title.setBounds (top);
    r.removeFromTop (8);
    for (auto* row : rows)
    {
        row->setBounds (r.removeFromTop (38).withWidth (juce::jmin (r.getWidth(), 640)));
        r.removeFromTop (6);
    }
}
