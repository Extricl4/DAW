#include "TrackHeaders.h"
#include "Arrangement.h"

TrackHeader::TrackHeader (ViewState& v, te::AudioTrack& t) : track (&t), view (v)
{
    for (auto* b : { &mute, &solo, &arm, &mon, &autoBtn })
        addAndMakeVisible (b);
    autoBtn.setTooltip ("Show automation");
    autoBtn.onClick = [this]
    {
        if (view.showsAuto (*track)) view.autoShown.erase (track->itemID);
        else view.autoShown.insert (track->itemID);
        view.changed();
    };
    addChildComponent (autoParam);
    addChildComponent (autoValue);
    addChildComponent (autoShape);
    autoShape.setTooltip ("How the lane moves between points");
    autoShape.onClick = [this]
    {
        juce::PopupMenu m;
        auto now = view.shapeOf (*track);
        for (auto s : { ViewState::Shape::straight, ViewState::Shape::smooth, ViewState::Shape::steps })
            m.addItem (ViewState::shapeName (s), true, s == now, [safe = juce::Component::SafePointer<TrackHeader> (this), s]
            {
                if (safe == nullptr) return;
                safe->view.session.mark ("Automation shape");
                safe->view.setShape (*safe->track, s);
                safe->refresh (safe->number);
            });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&autoShape));
    };
    autoValue.setFont (Theme::mono (11.0f));
    autoValue.setJustificationType (juce::Justification::centredRight);
    autoValue.setColour (juce::Label::textColourId, Theme::soft);
    autoParam.onChange = [this]
    {
        if (auto p = params[autoParam.getSelectedItemIndex()])
        {
            view.autoParam[track->itemID] = p->paramID;
            view.changed();
        }
    };
    mute.setTooltip ("Mute (M)");
    solo.setTooltip ("Solo (S)");
    arm.setTooltip ("Record-arm");
    mon.setTooltip ("Monitor: hear the input");

    mute.onClick = [this] { view.session.mark ("Mute"); track->setMute (! track->isMuted (false)); refresh (number); };
    solo.onClick = [this] { view.session.mark ("Solo"); track->setSolo (! track->isSolo (false)); refresh (number); };
    arm.onClick  = [this] { view.session.setArmed (*track, ! view.session.isArmed (*track)); refresh (number); };
    mon.onClick  = [this] { view.session.setMonitoring (*track, ! view.session.isMonitoring (*track)); refresh (number); };

    addAndMakeVisible (name);
    name.setFont (Theme::ui (13.0f, true));
    name.setColour (juce::Label::textColourId, Theme::text);
    name.setEditable (false, true, false);
    name.setInterceptsMouseClicks (false, false);       // a single click selects the track; a double-click renames (handled below)
    name.onTextChange = [this] { view.session.mark ("Rename track"); track->setName (name.getText().trim().isEmpty() ? track->getName() : name.getText().trim()); };

    addChildComponent (instrument);
    instrument.onClick = [this] { if (onInstrumentClick) onInstrumentClick (*track); };

    Faders::setupVolume (vol, false);
    Faders::setupPan (pan, false);
    addAndMakeVisible (vol);
    addAndMakeVisible (pan);
    vol.onDragStart = [this] { view.session.mark ("Volume"); };
    pan.onDragStart = [this] { view.session.mark ("Pan"); };
    vol.onValueChange = [this] { if (auto* vp = track->getVolumePlugin()) vp->setVolumeDb ((float) vol.getValue()); };
    pan.onValueChange = [this] { if (auto* vp = track->getVolumePlugin()) vp->setPan ((float) pan.getValue()); };

    if (auto* lm = track->getLevelMeterPlugin())
        meter.attach (*lm);
}

void TrackHeader::refresh (int n)
{
    number = n;
    const bool inst = Session::kindOf (*track) == TrackKind::instrument;
    mute.setLit (track->isMuted (false));
    solo.setLit (track->isSolo (false));
    arm.setLit (view.session.isArmed (*track));
    mon.setLit (view.session.isMonitoring (*track));
    const bool fx = Session::kindOf (*track) == TrackKind::fx;
    mon.setVisible (! inst && ! fx && ! compact());
    arm.setVisible (! fx);
    instrument.setVisible (inst && ! compact());
    if (inst)
    {
        auto* p = view.session.instrumentOf (*track);
        instrument.setButtonText (p != nullptr ? p->getName() : juce::String ("Instrument..."));
    }
    if (! name.isBeingEdited())
        name.setText (track->getName(), juce::dontSendNotification);
    if (auto* vp = track->getVolumePlugin())
    {
        if (! vol.isMouseButtonDown()) vol.setValue (vp->getVolumeDb(), juce::dontSendNotification);
        if (! pan.isMouseButtonDown()) pan.setValue (vp->getPan(), juce::dontSendNotification);
    }
    if (auto* lm = track->getLevelMeterPlugin())
        meter.attach (*lm);

    const bool showAuto = view.showsAuto (*track);
    autoBtn.setLit (showAuto);
    autoParam.setVisible (showAuto);
    autoValue.setVisible (showAuto);
    autoShape.setVisible (showAuto);
    autoShape.setButtonText (ViewState::shapeName (view.shapeOf (*track)));
    if (showAuto)
    {
        params.clear();
        for (auto* p : Session::automationParams (*track))
            params.add (p);
        autoParam.clear (juce::dontSendNotification);
        auto* current = view.autoParamOf (*track);
        for (int i = 0; i < params.size(); ++i)
        {
            auto label = view.session.paramName (*params[i]) + (params[i]->hasAutomationPoints() ? "  *" : "");
            autoParam.addItem (label, i + 1);
            if (params[i].get() == current) autoParam.setSelectedItemIndex (i, juce::dontSendNotification);
        }
        autoValue.setText (current != nullptr ? current->getCurrentValueAsString() : juce::String(), juce::dontSendNotification);
    }
    resized();
    repaint();
}

bool TrackHeader::tickMeter()
{
    // faders and the automation value follow the automation while playing
    if (auto* vp = track->getVolumePlugin())
    {
        auto v = vp->getVolumeDb(), p = vp->getPan();
        if (std::abs (v - shownVol) > 0.01f && ! vol.isMouseButtonDown()) { shownVol = v; vol.setValue (v, juce::dontSendNotification); }
        if (std::abs (p - shownPan) > 0.001f && ! pan.isMouseButtonDown()) { shownPan = p; pan.setValue (p, juce::dontSendNotification); }
    }
    if (autoValue.isVisible())
        if (auto* p = view.autoParamOf (*track))
            autoValue.setText (p->getCurrentValueAsString(), juce::dontSendNotification);
    const bool inMoved = input.update (view.session.armedInput (*track));
    const bool outMoved = meter.update();
    if (inMoved || (outMoved && ! input.active())) { repaint (meterArea); return true; }
    return false;
}

void TrackHeader::resized()
{
    auto main = getLocalBounds().withHeight (view.heightOf (*track));
    if (view.showsAuto (*track))
    {
        auto a = getLocalBounds().withTrimmedTop (main.getHeight()).reduced (8, 0).withTrimmedLeft (20);
        auto row = a.withSizeKeepingCentre (a.getWidth(), 22);
        autoValue.setBounds (row.removeFromRight (64));
        row.removeFromRight (4);
        autoShape.setBounds (row.removeFromRight (66));
        row.removeFromRight (4);
        autoParam.setBounds (row.withWidth (juce::jmin (row.getWidth(), 170)));
    }
    auto r = main.reduced (6, 0).withTrimmedRight (6);
    meterArea = main.removeFromRight (6).reduced (1, 4);
    const int bh = 20, bw = 22;
    auto place = [] (juce::Component& c, juce::Rectangle<int>& row, int w) { c.setBounds (row.removeFromLeft (w)); row.removeFromLeft (4); };

    if (compact())
    {
        auto row = r.withSizeKeepingCentre (r.getWidth(), bh);
        row.removeFromLeft (20);
        place (mute, row, bw);
        place (solo, row, bw);
        place (autoBtn, row, bw);
        place (arm, row, bw);
        vol.setBounds (row.removeFromRight (juce::jmin (100, row.getWidth() / 2)));
        name.setBounds (row);
        pan.setBounds ({});
        instrument.setBounds ({});
        mon.setBounds ({});
        return;
    }

    auto row1 = juce::Rectangle<int> (r.getX(), juce::jmax (4, r.getHeight() / 2 - bh - 3), r.getWidth(), bh);
    auto row2 = row1.translated (0, bh + 6);
    row1.removeFromLeft (20);
    row2.removeFromLeft (20);
    place (mute, row1, bw);
    place (solo, row1, bw);
    place (autoBtn, row1, bw);
    vol.setBounds (row1.removeFromRight (110));
    row1.removeFromRight (6);
    name.setBounds (row1);

    place (arm, row2, bw);
    pan.setBounds (row2.removeFromRight (110));
    row2.removeFromRight (6);
    if (Session::kindOf (*track) == TrackKind::instrument)
        instrument.setBounds (row2.withWidth (juce::jmin (row2.getWidth(), 150)));
    else
        place (mon, row2, bw);
}

void TrackHeader::paint (juce::Graphics& g)
{
    const bool sel = track->itemID == view.selectedTrack;
    g.fillAll (sel ? juce::Colour (0xff2d2f33) : Theme::panel);
    if (sel)
    {
        g.setColour (Theme::blue);
        g.fillRect (0, 0, 2, getHeight());
    }
    g.setColour (Theme::dim);
    g.setFont (Theme::mono (11.0f));
    const int mh = view.heightOf (*track);
    auto numArea = juce::Rectangle<int> (6, compact() ? 0 : juce::jmax (4, mh / 2 - 23), 18, compact() ? mh : 20);
    g.drawText (juce::String (number), numArea, juce::Justification::centred, false);
    (input.active() ? input.meter : meter).draw (g, meterArea.toFloat());   // armed: what comes in
    if (view.showsAuto (*track))
    {
        g.setColour (juce::Colour (0xff1d1e20));
        g.fillRect (0, mh, getWidth(), getHeight() - mh);
        g.setColour (Theme::line);
        g.fillRect (0, mh, getWidth(), 1);
    }
    g.setColour (Theme::line);
    g.fillRect (0, getHeight() - 1, getWidth(), 1);
}

void TrackHeader::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (e.y >= getHeight() - 4 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
}

void TrackHeader::mouseDown (const juce::MouseEvent& e)
{
    resizeFrom = -1;
    if (e.mods.isPopupMenu())
    {
        if (onMenu) onMenu (e, *track);
        return;
    }
    if (e.y >= getHeight() - 4)           // the line under a track: drag to make that track taller or shorter
    {
        resizeFrom = view.heightOf (*track);   // the line under the whole row resizes the track itself
        return;
    }
    if (e.getNumberOfClicks() >= 2 && name.getBounds().contains (e.getPosition()))
    {
        name.showEditor();
        return;
    }
    view.selectTrack (track.get());
}

void TrackHeader::mouseDrag (const juce::MouseEvent& e)
{
    if (resizeFrom > 0)
        view.setHeight (*track, resizeFrom + e.getDistanceFromDragStartY());
}

void TrackHeader::mouseUp (const juce::MouseEvent&)  { resizeFrom = -1; }

//==============================================================================
TrackHeaders::TrackHeaders (ViewState& v) : view (v)
{
    setOpaque (true);
    addAndMakeVisible (add);
    add.setTooltip ("Add a track");
    add.onClick = [this] { if (onAddTrack) onAddTrack(); };
    view.addChangeListener (this);
    view.session.addChangeListener (this);
    startTimerHz (30);
}

TrackHeaders::~TrackHeaders()
{
    view.removeChangeListener (this);
    view.session.removeChangeListener (this);
    releaseEdit();
}

void TrackHeaders::releaseEdit()
{
    cancelPendingUpdate();
    if (watched.isValid()) watched.removeListener (this);
    watched = {};
    headers.clear();
}

void TrackHeaders::editChanged()
{
    releaseEdit();
    watched = view.session.edit().state;
    watched.addListener (this);
    rebuild();
}

void TrackHeaders::valueTreePropertyChanged (juce::ValueTree& t, const juce::Identifier&)
{
    if (t.hasType (te::IDs::TRANSPORT)) return;
    triggerAsyncUpdate();
}

void TrackHeaders::rebuild()
{
    auto tracks = view.session.tracks();
    juce::OwnedArray<TrackHeader> next;
    for (auto* t : tracks)
    {
        TrackHeader* h = nullptr;
        for (int i = 0; i < headers.size(); ++i)
            if (headers[i]->track.get() == t) { h = headers.removeAndReturn (i); break; }
        if (h == nullptr)
        {
            h = new TrackHeader (view, *t);
            h->onMenu = [this] (const juce::MouseEvent& e, te::AudioTrack& tr) { if (onMenu) onMenu (e, &tr); };
            h->onInstrumentClick = [this] (te::AudioTrack& tr) { if (onInstrumentClick) onInstrumentClick (tr); };
            addAndMakeVisible (h);
        }
        next.add (h);
    }
    headers.clear();
    headers.swapWith (next);
    layout();
    for (int i = 0; i < headers.size(); ++i)
        headers[i]->refresh (i + 1);
}

void TrackHeaders::layout()
{
    int y = -view.scrollY;
    for (auto* h : headers)
    {
        auto th = view.rowHeight (*h->track);
        auto b = juce::Rectangle<int> (0, y, getWidth(), th);
        if (h->getBounds() != b)
        {
            h->setBounds (b);
            h->refresh (headers.indexOf (h) + 1);
        }
        h->setVisible (y + th > 0 && y < getHeight());
        y += th;
    }
    add.setBounds (8, y + 8, 26, 22);
}

void TrackHeaders::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff1b1c1e));
}

void TrackHeaders::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() && onMenu)
        onMenu (e, nullptr);
}

void TrackHeaders::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (lanes != nullptr)
        ArrangeView::handleWheel (view, e, w, *lanes);
}

void TrackHeaders::itemDropped (const SourceDetails& d)
{
    if (onPluginDropped)
        onPluginDropped (d.description.toString().fromFirstOccurrenceOf ("plugin:", false, false),
                         view.session.tracks()[view.trackIndexAt (d.localPosition.y)]);
}

void TrackHeaders::timerCallback()
{
    for (auto* h : headers)
        if (h->isVisible())
            h->tickMeter();
}
