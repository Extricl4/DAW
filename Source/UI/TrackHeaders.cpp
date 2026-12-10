#include "TrackHeaders.h"
#include "Arrangement.h"

using namespace Theme;

namespace
{
    const char* kindIcon (TrackKind k)
    {
        return k == TrackKind::instrument ? Icons::inst : k == TrackKind::fx ? Icons::fx : Icons::audio;
    }
    // the lane's shape button: Smooth (a curve), Straight (a line), Steps
    const char* shapeIcon (ViewState::Shape s)
    {
        return s == ViewState::Shape::smooth ? "M1 13C8 13 8 3 15 3" : s == ViewState::Shape::steps ? "M1 13H8V3H15" : "M1 13L15 3";
    }
}

TrackHeader::TrackHeader (ViewState& v, te::AudioTrack& t) : track (&t), view (v)
{
    setInterceptsMouseClicks (true, true);
    for (auto* b : { &mute, &solo, &autoBtn, &arm, &mon, &channels, &chainBtn })
        addAndMakeVisible (b);
    chainBtn.iconSize = 12.0f; chainBtn.iconStroke = 2.0f;
    chainBtn.onClick = [this] { if (onOpenChain) onOpenChain (*track); };
    autoBtn.iconSize = 12.0f; autoBtn.iconStroke = 2.4f;
    mon.iconSize = 11.0f; mon.iconStroke = 2.4f;
    mute.setTooltip ("Mute (M)");
    solo.setTooltip ("Solo (S)");
    autoBtn.setTooltip ("Show automation");
    arm.setTooltip ("Record arm");
    mon.setTooltip ("Monitor input");

    mute.onClick = [this] { view.session.mark ("Mute"); track->setMute (! track->isMuted (false)); refresh (number); };
    solo.onClick = [this] { view.session.mark ("Solo"); track->setSolo (! track->isSolo (false)); refresh (number); };
    arm.onClick  = [this] { view.session.setArmed (*track, ! view.session.isArmed (*track)); refresh (number); };
    mon.onClick  = [this] { view.session.setMonitoring (*track, ! view.session.isMonitoring (*track)); refresh (number); };
    channels.onClick = [this] { view.session.setStereoInput (*track, ! view.session.isStereoInput (*track)); refresh (number); };
    autoBtn.onClick = [this]
    {
        if (view.showsAuto (*track)) view.autoShown.erase (track->itemID);
        else view.autoShown.insert (track->itemID);
        view.changed();
    };

    addAndMakeVisible (name);
    name.setFont (font (12.5f, 500));
    name.setColour (juce::Label::textColourId, text);
    name.setBorderSize ({});
    name.setMinimumHorizontalScale (1.0f);
    name.setInterceptsMouseClicks (false, false);       // a click selects the track; a double-click renames (below)
    name.onEditorShow = [this] { if (auto* e = name.getCurrentTextEditor()) { setKind (*e, "rn"); e->setFont (font (12.5f, 500)); e->setColour (juce::TextEditor::textColourId, juce::Colours::white); e->setIndents (5, 3); } };
    name.onTextChange = [this]
    {
        auto n = name.getText().trim();
        if (n.isNotEmpty() && n != track->getName()) view.session.renameTrack (*track, n);
        name.setText (track->getName(), juce::dontSendNotification);
    };

    for (auto* w : { &vol, &pan })
        addAndMakeVisible (w);
    Faders::setVolumeRange (vol.slider);
    vol.setTooltip ("Volume");
    pan.slider.setRange (-1.0, 1.0, 0.01);
    pan.slider.setDoubleClickReturnValue (true, 0.0);
    vol.slider.onDragStart = [this] { view.session.mark ("Volume"); };
    pan.slider.onDragStart = [this] { view.session.mark ("Pan"); };
    vol.slider.onValueChange = [this]
    {
        view.session.setVolumeDb (track.get(), (float) vol.slider.getValue());
        if (vol.slider.isMouseButtonDown() && onVolumeTip)
        {
            // the design puts it just past the end of the volume bar
            onVolumeTip (*track, (float) vol.slider.getValue(), getParentComponent()->getLocalPoint (&vol, juce::Point<int> (vol.getWidth() - 1, vol.getHeight() / 2)));
        }
    };
    vol.slider.onDragEnd = [this] { if (onVolumeTipEnd) onVolumeTipEnd(); };
    pan.slider.onValueChange = [this]
    {
        if (auto* vp = track->getVolumePlugin()) vp->setPan ((float) pan.slider.getValue());
        pan.setTag (Fmt::pan (pan.slider.getValue()));
        pan.setTooltip ("Pan " + Fmt::pan (pan.slider.getValue()) + " (double-click for centre)");
    };

    // automation row
    addChildComponent (autoParam);
    setKind (autoParam, "fsel");
    autoParam.onChange = [this]
    {
        if (auto p = params[autoParam.getSelectedItemIndex()])
        {
            view.autoParam[track->itemID] = p->paramID;
            view.changed();
        }
    };
    addChildComponent (autoRead);
    autoRead.setTooltip ("Read: follow this line when playing");
    autoRead.onClick = [this]
    {
        if (auto* p = view.autoParamOf (*track))
        {
            auto& c = p->getCurve();
            c.bypass = ! c.bypass.get();
            refresh (number);
        }
    };
    addChildComponent (autoShape);
    autoShape.iconSize = 14.0f; autoShape.iconStroke = 1.8f * 24.0f / 16.0f;
    autoShape.onClick = [this]
    {
        auto next = view.shapeOf (*track) == ViewState::Shape::smooth ? ViewState::Shape::straight
                  : view.shapeOf (*track) == ViewState::Shape::straight ? ViewState::Shape::steps : ViewState::Shape::smooth;
        view.session.mark ("Automation shape");
        view.setShape (*track, next);
        refresh (number);
    };
}

void TrackHeader::startRename()
{
    name.showEditor();
}

void TrackHeader::refresh (int n)
{
    number = n;
    const auto kind = Session::kindOf (*track);
    const bool fx = kind == TrackKind::fx;
    mute.setPressed (track->isMuted (false));
    solo.setPressed (track->isSolo (false));
    arm.setPressed (view.session.isArmed (*track));
    mon.setPressed (view.session.isMonitoring (*track));
    channels.stereo = view.session.isStereoInput (*track);
    channels.repaint();
    channels.setTooltip (channels.stereo ? "Stereo (click for mono)" : "Mono (click for stereo)");
    arm.setVisible (! fx && ! compact());
    mon.setVisible (! fx && ! compact());
    channels.setVisible (! fx && ! compact());       // audio and instrument tracks
    chainBtn.setVisible (! compact());
    {
        const int n = Session::userPlugins (*track).size();
        chainBtn.setTooltip ("Open its chain" + (n == 0 ? juce::String (" (no plugins yet)") : " (" + juce::String (n) + (n == 1 ? " plugin)" : " plugins)")));
    }
    pan.setVisible (! fx && ! compact());
    if (! name.isBeingEdited())
        name.setText (track->getName(), juce::dontSendNotification);
    name.setTooltip ("Double-click to rename");
    if (auto* vp = track->getVolumePlugin())
    {
        if (! vol.slider.isMouseButtonDown()) vol.slider.setValue (view.session.volumeDb (track.get()), juce::dontSendNotification);
        if (! pan.slider.isMouseButtonDown()) pan.slider.setValue (vp->getPan(), juce::dontSendNotification);
    }
    pan.setTag (Fmt::pan (pan.slider.getValue()));

    const bool showAuto = view.showsAuto (*track);
    autoBtn.setPressed (showAuto);
    for (juce::Component* c : { (juce::Component*) &autoParam, (juce::Component*) &autoRead, (juce::Component*) &autoShape })
        c->setVisible (showAuto);
    if (showAuto)
    {
        params.clear();
        for (auto* p : Session::automationParams (*track))
            params.add (p);
        autoParam.clear (juce::dontSendNotification);
        auto* current = view.autoParamOf (*track);
        for (int i = 0; i < params.size(); ++i)
        {
            autoParam.addItem (view.session.paramName (*params[i]), i + 1);
            if (params[i].get() == current) autoParam.setSelectedItemIndex (i, juce::dontSendNotification);
        }
        autoRead.setPressed (current != nullptr && ! current->getCurve().bypass.get());
        auto shape = view.shapeOf (*track);
        autoShape.iconPath = shapeIcon (shape);
        autoShape.setTooltip (juce::String (shape == ViewState::Shape::smooth ? "Smooth curves" : shape == ViewState::Shape::steps ? "Steps" : "Straight lines")
                              + " (click to change)");
        autoShape.repaint();
        autoValue = current != nullptr ? Session::valueText (*current, current->getCurrentValue()) : juce::String();
    }
    resized();
    repaint();
}

void TrackHeader::tick()
{
    // the faders and the automation value follow the automation while playing
    if (auto* vp = track->getVolumePlugin())
    {
        auto v = view.session.volumeDb (track.get()), p = vp->getPan();
        if (std::abs (v - shownVol) > 0.01f && ! vol.slider.isMouseButtonDown()) { shownVol = v; vol.slider.setValue (v, juce::dontSendNotification); }
        if (std::abs (p - shownPan) > 0.001f && ! pan.slider.isMouseButtonDown()) { shownPan = p; pan.slider.setValue (p, juce::dontSendNotification); pan.setTag (Fmt::pan (p)); }
    }
    if (view.showsAuto (*track))
        if (auto* p = view.autoParamOf (*track))
            if (auto s = Session::valueText (*p, p->getCurrentValue()); s != autoValue)
            {
                autoValue = s;
                repaint (getLocalBounds().withTrimmedTop (view.heightOf (*track)));
            }
}

// the two rows of controls (.r): 8 px from the top, 22 then 20 px tall, 8 px apart; centred when compact
juce::Rectangle<int> TrackHeader::row (int which) const
{
    const int h = view.heightOf (*track);
    if (compact())
        return { 10, (h - 1 - 22) / 2, getWidth() - 20, 22 };
    return which == 0 ? juce::Rectangle<int> (10, 8, getWidth() - 20, 22) : juce::Rectangle<int> (10, 38, getWidth() - 20, 20);
}

void TrackHeader::resized()
{
    auto centred = [] (juce::Rectangle<int> r, int w, int h) { return r.withWidth (w).withSizeKeepingCentre (w, h); };
    auto r1 = row (0);
    r1.removeFromLeft (14 + 4 + 16 + 4);              // icon and number
    mute.setBounds (centred (r1.removeFromLeft (22), 22, 20)); r1.removeFromLeft (4);
    solo.setBounds (centred (r1.removeFromLeft (22), 22, 20)); r1.removeFromLeft (4);
    autoBtn.setBounds (centred (r1.removeFromLeft (22), 22, 20)); r1.removeFromLeft (4);
    vol.setBounds (centred (r1.removeFromRight (124), 124, 20));
    r1.removeFromRight (4);
    nameArea = r1;
    name.setBounds (r1);

    auto r2 = row (1);
    r2.removeFromLeft (34 + 4);
    arm.setBounds (centred (r2.removeFromLeft (22), 22, 20)); r2.removeFromLeft (4);
    mon.setBounds (centred (r2.removeFromLeft (22), 22, 20)); r2.removeFromLeft (4);
    if (Session::kindOf (*track) == TrackKind::fx)
        chainBtn.setBounds (centred (r2.removeFromLeft (22), 22, 20));       // FX tracks: where arm would be
    else
    {
        channels.setBounds (centred (r2.removeFromLeft (22), 22, 20)); r2.removeFromLeft (4);
        chainBtn.setBounds (centred (r2.removeFromLeft (22), 22, 20));
    }
    pan.setBounds (centred (r2.removeFromRight (124), 124, 20));

    if (view.showsAuto (*track))
    {
        // .arow: 56 px, the indent, the lane icon, the setting, R, the shape, and the value at the right
        auto a = getLocalBounds().withTrimmedTop (view.heightOf (*track)).withTrimmedBottom (1).reduced (10, 0);
        a.removeFromLeft (34 + 6 + 13 + 6);
        // .fsel: as wide as its text, at most 150
        const int pw = juce::jmin (150, juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), autoParam.getText()) + 8 + 22 + 2);
        autoParam.setBounds (a.removeFromLeft (pw).withSizeKeepingCentre (pw, 26)); a.removeFromLeft (6);
        autoRead.setBounds (a.removeFromLeft (22).withSizeKeepingCentre (22, 20)); a.removeFromLeft (6);
        autoShape.setBounds (a.removeFromLeft (22).withSizeKeepingCentre (22, 20));
    }
}

void TrackHeader::paint (juce::Graphics& g)
{
    const int h = view.heightOf (*track);
    const bool picked = track->itemID == view.selectedTrack;
    auto main = getLocalBounds().withHeight (h);
    g.setColour (picked ? sel : (number % 2 == 0 ? rail2 : rail));
    g.fillRect (main);
    g.setColour (line2);
    g.fillRect (main.removeFromBottom (1));

    // the kind of track and its number
    auto r1 = row (0);
    icon (g, kindIcon (Session::kindOf (*track)), r1.removeFromLeft (14).withSizeKeepingCentre (14, 14).toFloat(), dim);
    r1.removeFromLeft (4);
    g.setColour (Theme::mute);
    g.setFont (Theme::mono (11.0f));
    g.drawText (juce::String (number), r1.removeFromLeft (16), juce::Justification::centred, false);

    if (view.showsAuto (*track))
    {
        auto a = getLocalBounds().withTrimmedTop (h);
        g.setColour (juce::Colour (0xff1d1e20));
        g.fillRect (a);
        g.setColour (line2);
        g.fillRect (a.removeFromBottom (1));
        auto in = a.reduced (10, 0);
        in.removeFromLeft (34 + 6);
        icon (g, Icons::autoLine, in.removeFromLeft (13).withSizeKeepingCentre (13, 13).toFloat(), dim, 2.2f);
        g.setColour (soft);
        g.setFont (Theme::mono (11.0f, 500));
        g.drawText (autoValue, in.withLeft (autoShape.getRight() + 6), juce::Justification::centredRight, true);
    }
}

te::AudioTrack* TrackHeader::edgeAt (int y) const
{
    // the bottom edge of this row is this track's; the top edge is the bottom of the track above
    if (y >= getHeight() - 5)
        return track.get();
    if (y <= 3)
    {
        auto list = view.session.tracks();
        const int i = list.indexOf (track.get());
        if (i > 0) return list[i - 1];
    }
    return nullptr;
}

void TrackHeader::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (edgeAt (e.y) != nullptr ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
}

void TrackHeader::mouseDrag (const juce::MouseEvent& e)
{
    if (resizing.isValid())
        if (auto* t = te::findTrackForID (view.session.edit(), resizing))
            view.setHeight (*t, resizeStart + (e.getScreenY() - resizeDownY));    // screen position: this row itself may move
}

void TrackHeader::mouseUp (const juce::MouseEvent&)
{
    resizing = {};
}

void TrackHeader::mouseDown (const juce::MouseEvent& e)
{
    resizing = {};
    if (! e.mods.isPopupMenu())
        if (auto* t = edgeAt (e.y))
        {
            resizing = t->itemID;
            resizeStart = view.heightOf (*t);
            resizeDownY = e.getScreenY();
            return;
        }
    if (e.mods.isPopupMenu())
    {
        view.selectTrack (track.get());
        if (onMenu) onMenu (e, *track);
        return;
    }
    if (e.getNumberOfClicks() >= 2 && nameArea.contains (e.getPosition()))
    {
        name.showEditor();
        return;
    }
    view.selectTrack (track.get());
}

//==============================================================================
TrackHeaders::TrackHeaders (ViewState& v) : view (v)
{
    setOpaque (true);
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

void TrackHeaders::renameTrack (te::AudioTrack& t)
{
    for (auto* h : headers)
        if (h->track.get() == &t)
            h->startRename();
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
            h->onVolumeTip = [this] (te::AudioTrack&, float db, juce::Point<int> at)
            {
                // the bubble floats over the timeline too, so it lives on the window, not in this list
                if (Pop::host == nullptr) return;
                if (bubble.getParentComponent() != Pop::host.getComponent()) Pop::host->addAndMakeVisible (bubble);
                auto p = Pop::host->getLocalPoint (this, at);
                bubble.text = Fmt::db (db, 2) + " dB";
                bubble.setBounds (p.x, p.y - 11, 78, 26);
                bubble.setVisible (true);
                bubble.toFront (false);
                bubble.repaint();
            };
            h->onVolumeTipEnd = [this] { bubble.setVisible (false); };
            h->onOpenChain = [this] (te::AudioTrack& tr) { if (onOpenChain) onOpenChain (tr); };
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
    int y = capH - view.scrollY;
    for (auto* h : headers)
    {
        auto th = view.rowHeight (*h->track);
        auto b = juce::Rectangle<int> (0, y, getWidth(), th);
        if (h->getBounds() != b)
        {
            h->setBounds (b);
            h->refresh (headers.indexOf (h) + 1);
        }
        h->setVisible (y + th > capH && y < getHeight());
        y += th;
    }
}

void TrackHeaders::paint (juce::Graphics& g)
{
    g.fillAll (rail);
}

void TrackHeaders::paintOverChildren (juce::Graphics& g)
{
    // the cap: level with the ruler, the same colour, the same line under it
    g.setColour (ruler);
    g.fillRect (0, 0, getWidth(), capH);
    g.setColour (rulerLine);
    g.fillRect (0, capH - 1, getWidth(), 1);

}

void TrackHeaders::Bubble::paint (juce::Graphics& g)
{
    // .tip: a dark box with a point on its left, at the end of the volume bar
    juce::Path p;
    p.startNewSubPath (0.5f, 11.0f);
    p.lineTo (7.5f, 0.5f);
    p.lineTo (73.5f, 0.5f);
    p.quadraticTo (77.5f, 0.5f, 77.5f, 4.5f);
    p.lineTo (77.5f, 17.5f);
    p.quadraticTo (77.5f, 21.5f, 73.5f, 21.5f);
    p.lineTo (7.5f, 21.5f);
    p.closeSubPath();
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillPath (p, juce::AffineTransform::translation (0.0f, 3.0f));
    g.setColour (juce::Colour (0xff2c2d30));
    g.fillPath (p);
    g.setColour (juce::Colour (0xff5f6267));
    g.strokePath (p, juce::PathStrokeType (1.0f));
    g.setColour (Theme::white);
    g.setFont (Theme::mono (11.0f));
    g.drawText (text, juce::Rectangle<float> (7.0f, 0.0f, 71.0f, 22.0f), juce::Justification::centred, false);
}

void TrackHeaders::mouseDown (const juce::MouseEvent& e)
{
    // right-click below the tracks: Add track (with no tracks yet, any click does it)
    if (onMenu && e.y > capH && (e.mods.isPopupMenu() || headers.isEmpty()))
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
                         view.session.tracks()[view.trackIndexAt (d.localPosition.y - capH)]);
}

void TrackHeaders::timerCallback()
{
    for (auto* h : headers)
        if (h->isVisible())
            h->tick();
}
