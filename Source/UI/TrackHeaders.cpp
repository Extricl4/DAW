#include "TrackHeaders.h"
#include "Arrangement.h"

using namespace Theme;

namespace
{
    const char* kindIcon (TrackKind k)
    {
        return k == TrackKind::instrument ? Icons::inst : k == TrackKind::fx ? Icons::fx
             : k == TrackKind::folder ? Icons::folder : Icons::audio;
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
    isFolder = Session::isFolder (t);
    addChildComponent (folderBtn);
    folderBtn.iconStroke = 3.2f;
    folderBtn.setTooltip ("Folder settings");
    folderBtn.onClick = [this] { if (onFolderMenu) onFolderMenu (*track); };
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
        pan.setTooltip ("Pan " + Fmt::pan (pan.slider.getValue()));
    };

    // automation row
    addChildComponent (autoParam);
    setKind (autoParam, "fsel");
    autoParam.onChange = [this]
    {
        if (auto p = params[autoParam.getSelectedItemIndex()])
        {
            view.autoParam[track->itemID] = ViewState::laneKey (*p);
            view.changed();
        }
    };
    addChildComponent (autoRead);
    autoRead.setTooltip ("Read automation");
    autoRead.onClick = [this]
    {
        if (auto* p = view.autoParamOf (*track))
        {
            view.session.mark ("Read automation");      // its own undo step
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
    const bool folder = kind == TrackKind::folder;
    const bool fx = kind == TrackKind::fx || folder;              // folders, like FX tracks, take no input
    indent = view.session.folderOf (*track) != nullptr ? 12 : 0;
    folderBtn.setVisible (folder);
    if (folder)
    {
        // a folder's row: its arrow, its icon, its name, how many tracks, and its settings. Nothing else.
        for (juce::Component* c : { (juce::Component*) &mute, (juce::Component*) &solo, (juce::Component*) &autoBtn, (juce::Component*) &arm,
                                    (juce::Component*) &mon, (juce::Component*) &channels, (juce::Component*) &chainBtn, (juce::Component*) &vol,
                                    (juce::Component*) &pan, (juce::Component*) &autoParam, (juce::Component*) &autoRead, (juce::Component*) &autoShape })
            c->setVisible (false);
        if (! name.isBeingEdited())
            name.setText (track->getName(), juce::dontSendNotification);
        name.setFont (font (12.5f, 700));
        name.setTooltip ("Double-click to rename");
        resized();
        repaint();
        return;
    }
    mute.setPressed (track->isMuted (false));
    solo.setPressed (track->isSolo (false));
    arm.setPressed (view.session.isArmed (*track));
    mon.setPressed (view.session.isMonitoring (*track));
    channels.stereo = view.session.isStereoInput (*track);
    channels.repaint();
    channels.setTooltip (channels.stereo ? "Stereo" : "Mono");
    arm.setVisible (! fx && ! compact());
    mon.setVisible (! fx && ! compact());
    channels.setVisible (! fx && ! compact());       // audio and instrument tracks
    chainBtn.setVisible (! compact());
    {
        const int count = Session::userPlugins (*track).size();
        chainBtn.setTooltip (count == 0 ? juce::String ("Plugins") : "Plugins (" + juce::String (count) + ")");
    }
    pan.setVisible ((! fx || folder) && ! compact());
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
);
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
        return { 10 + indent, (h - 1 - 22) / 2, getWidth() - 20 - indent, 22 };
    return which == 0 ? juce::Rectangle<int> (10 + indent, 8, getWidth() - 20 - indent, 22) : juce::Rectangle<int> (10 + indent, 38, getWidth() - 20 - indent, 20);
}

void TrackHeader::resized()
{
    auto centred = [] (juce::Rectangle<int> r, int w, int h) { return r.withWidth (w).withSizeKeepingCentre (w, h); };
    if (isFolder)
    {
        // [>] [icon] Name  3 tracks ............ [...]
        auto r = getLocalBounds().withHeight (view.heightOf (*track) - 1).reduced (8, 0);
        foldBox = r.removeFromLeft (18).withSizeKeepingCentre (18, 22);
        r.removeFromLeft (4);
        colourBox = r.removeFromLeft (20).withSizeKeepingCentre (20, 20);
        r.removeFromLeft (8);
        folderBtn.setBounds (r.removeFromRight (28).withSizeKeepingCentre (28, 24));
        r.removeFromRight (4);
        nameArea = r.withSizeKeepingCentre (r.getWidth(), 22);
        name.setBounds (nameArea.withTrimmedRight (juce::jmin (110, nameArea.getWidth() / 3)));   // room to type; the count shows after the text
        return;
    }
    auto r1 = row (0);
    colourBox = r1.withWidth (14).withSizeKeepingCentre (20, 20);
    foldBox = Session::kindOf (*track) == TrackKind::folder ? r1.withTrimmedLeft (18).withWidth (16).withSizeKeepingCentre (18, 20) : juce::Rectangle<int>();
    r1.removeFromLeft (14 + 4 + 16 + 4);              // icon and number
    mute.setBounds (centred (r1.removeFromLeft (22), 22, 20)); r1.removeFromLeft (4);
    solo.setBounds (centred (r1.removeFromLeft (22), 22, 20)); r1.removeFromLeft (4);
    autoBtn.setBounds (centred (r1.removeFromLeft (22), 22, 20)); r1.removeFromLeft (4);
    vol.setBounds (centred (r1.removeFromRight (124), 124, 20));
    r1.removeFromRight (4);
    nameArea = r1;
    // in a folder: room for the folder's name at the right, if the name still fits beside it
    folderTag = {};
    if (auto* f = indent > 0 ? view.session.folderOf (*track) : nullptr)
    {
        const int tw = juce::jmin (96, juce::GlyphArrangement::getStringWidthInt (font (10.5f, 600), f->getName()) + 6 + 11 + 4 + 6);
        const int nw = juce::GlyphArrangement::getStringWidthInt (font (12.5f, 500), track->getName()) + 10;
        if (r1.getWidth() - tw - 6 >= juce::jmin (nw, 70))
            folderTag = r1.removeFromRight (tw).withSizeKeepingCentre (tw, 18);
        r1.removeFromRight (folderTag.isEmpty() ? 0 : 6);
    }
    name.setBounds (r1);

    auto r2 = row (1);
    r2.removeFromLeft (34 + 4);
    arm.setBounds (centred (r2.removeFromLeft (22), 22, 20)); r2.removeFromLeft (4);
    mon.setBounds (centred (r2.removeFromLeft (22), 22, 20)); r2.removeFromLeft (4);
    if (Session::kindOf (*track) == TrackKind::fx || Session::kindOf (*track) == TrackKind::folder)
        chainBtn.setBounds (centred (r2.removeFromLeft (22), 22, 20));       // FX tracks and folders: where arm would be
    else
    {
        channels.setBounds (centred (r2.removeFromLeft (22), 22, 20)); r2.removeFromLeft (4);
        chainBtn.setBounds (centred (r2.removeFromLeft (22), 22, 20));
    }
    pan.setBounds (centred (r2.removeFromRight (124), 124, 20));
    folderMark = {};
    if (folderTag.isEmpty() && indent > 0 && ! compact())
    {
        auto free = r2.withLeft (chainBtn.getRight() + 4).withRight (pan.getX() - 4);
        if (free.getWidth() >= 16) folderMark = free.withWidth (18).withSizeKeepingCentre (18, 18);
    }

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
    if (isFolder)
    {
        // the folder's row: its colour as a band, the arrow, the icon on the colour, the name, how many tracks
        const auto c = hasColour (*track) ? track->getColour() : juce::Colour (0xff8a8e94);
        g.setColour (picked ? sel : rail);
        g.fillRect (main);
        g.setColour (c.withAlpha (picked ? 0.32f : 0.24f));
        g.fillRect (main);
        g.setColour (c);
        g.fillRect (main.withWidth (5));
        g.setColour (line2);
        g.fillRect (main.withTop (h - 1));
        const bool folded = view.session.isFolded (*track);
        const bool overFold = foldBox.contains (getMouseXYRelative()) && isMouseOver (true);
        icon (g, folded ? Icons::chev : Icons::down, foldBox.toFloat().withSizeKeepingCentre (12.0f, 12.0f), overFold ? Theme::white : Theme::soft, 2.6f);
        const bool overBox = colourBox.contains (getMouseXYRelative()) && isMouseOver (true);
        g.setColour (overBox ? c.brighter (0.15f) : c);
        g.fillRoundedRectangle (colourBox.toFloat(), 4.0f);
        icon (g, kindIcon (TrackKind::folder), colourBox.toFloat().withSizeKeepingCentre (14.0f, 14.0f), textOn (c).withAlpha (0.85f));
        // after the name: how many tracks, and M / S when the folder mutes or solos them
        const int n = view.session.tracksIn (*track).size();
        juce::String info = juce::String (n) + (n == 1 ? " track" : " tracks");
        const int textW = juce::GlyphArrangement::getStringWidthInt (font (12.5f, 700), track->getName()) + 10;
        auto infoArea = nameArea.withTrimmedLeft (juce::jmin (textW, name.getWidth()) + 6);
        g.setFont (font (11.0f));
        g.setColour (Theme::dim);
        const int iw = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), info);
        g.drawText (info, infoArea, juce::Justification::centredLeft, true);
        auto tags = infoArea.withTrimmedLeft (iw + 8);
        auto tag = [&] (const char* t, juce::Colour col)
        {
            auto r = tags.removeFromLeft (18).withSizeKeepingCentre (18, 16).toFloat();
            tags.removeFromLeft (4);
            g.setColour (col);
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (juce::Colour (0xff17181a));
            g.setFont (font (10.0f, 700));
            g.drawText (t, r, juce::Justification::centred, false);
        };
        if (track->isMuted (false)) tag ("M", Theme::muteOn);
        if (track->isSolo (false))  tag ("S", Theme::soloOn);
        return;
    }
    g.setColour (picked ? sel : (number % 2 == 0 ? rail2 : rail));
    g.fillRect (main);
    if (hasColour (*track))
    {
        g.setColour (track->getColour().withAlpha (picked ? 0.14f : 0.10f));          // the track's colour, softly, behind it all
        g.fillRect (main);
    }
    else if (auto* f = indent > 0 ? view.session.folderOf (*track) : nullptr)
    {
        g.setColour ((hasColour (*f) ? f->getColour() : juce::Colour (0xff8a8e94)).withAlpha (0.08f));   // its folder's colour
        g.fillRect (main);
    }
    g.setColour (line2);
    g.fillRect (main.removeFromBottom (1));

    // the track's colour: a strip down the left, and the box around its icon (click it to pick a colour)
    const bool coloured = hasColour (*track);
    const auto colour = track->getColour();
    if (coloured)
    {
        g.setColour (colour);
        g.fillRect (main.withX (indent > 0 ? 6 : 0).withWidth (5).withTrimmedBottom (1));
    }
    {
        auto box = colourBox.toFloat();
        const bool over = colourBox.contains (getMouseXYRelative()) && isMouseOver (true);
        if (coloured)
        {
            g.setColour (over ? colour.brighter (0.15f) : colour);
            g.fillRoundedRectangle (box, 4.0f);
        }
        else
        {
            g.setColour (over ? juce::Colour (0xff34373c) : juce::Colour (0x00000000));
            g.fillRoundedRectangle (box, 4.0f);
            g.setColour (over ? juce::Colour (0xff6a6e74) : juce::Colour (0xff45484d));
            g.drawRoundedRectangle (box.reduced (0.5f), 4.0f, 1.0f);
        }
    }
    auto r1 = row (0);
    icon (g, kindIcon (Session::kindOf (*track)), r1.removeFromLeft (14).withSizeKeepingCentre (14, 14).toFloat(),
          coloured ? textOn (colour).withAlpha (0.85f) : dim);
    r1.removeFromLeft (4);
    if (Session::kindOf (*track) == TrackKind::folder)
    {
        // the folder's arrow: down when open, right when folded
        const bool folded = view.session.isFolded (*track);
        const bool over = foldBox.contains (getMouseXYRelative()) && isMouseOver (true);
        icon (g, folded ? Icons::chev : Icons::down, foldBox.toFloat().withSizeKeepingCentre (11.0f, 11.0f), over ? Theme::white : Theme::soft, 2.6f);
        r1.removeFromLeft (16);
    }
    else
    {
        g.setColour (coloured ? colour.interpolatedWith (Theme::white, 0.25f) : Theme::mute);   // the number in the track's colour
        g.setFont (Theme::mono (11.0f));
        g.drawText (juce::String (number), r1.removeFromLeft (16), juce::Justification::centred, false);
    }
    if (indent > 0)
        if (auto* f = view.session.folderOf (*track))
        {
            // in a folder: a bar down the left in the folder's colour, and the folder's name in the second row
            const auto fc = Theme::hasColour (*f) ? f->getColour() : juce::Colour (0xff8a8e94);
            g.setColour (fc);
            g.fillRect (0, 0, 5, getHeight());
            if (folderTag.isEmpty() && ! folderMark.isEmpty())
                icon (g, kindIcon (TrackKind::folder), folderMark.toFloat().withSizeKeepingCentre (13.0f, 13.0f), fc, 2.2f);   // no room for its name
            if (! folderTag.isEmpty())
            {
                // a small chip with the folder's name, at the right of the name
                auto chip = folderTag.toFloat();
                g.setColour (fc.withAlpha (0.16f));
                g.fillRoundedRectangle (chip, 4.0f);
                auto in = folderTag.reduced (6, 0);
                icon (g, kindIcon (TrackKind::folder), in.removeFromLeft (11).withSizeKeepingCentre (11, 11).toFloat(), fc, 2.2f);
                in.removeFromLeft (4);
                g.setColour (fc.brighter (0.25f));
                g.setFont (font (10.5f, 600));
                g.drawText (f->getName(), in, juce::Justification::centredLeft, true);
            }
        }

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
    // the bottom edge of this row is this track's; the top edge is the bottom of the track shown above it.
    // Folders keep their slim row: their edges don't resize.
    te::AudioTrack* t = nullptr;
    if (y >= getHeight() - 5)
        t = track.get();
    else if (y <= 3)
    {
        auto list = view.session.tracks();
        for (int i = list.indexOf (track.get()) - 1; i >= 0 && t == nullptr; --i)
            if (! view.isFoldedAway (*list[i])) t = list[i];
    }
    return t != nullptr && ! Session::isFolder (*t) ? t : nullptr;
}

void TrackHeader::mouseMove (const juce::MouseEvent& e)
{
    const bool onBox = colourBox.contains (e.getPosition()), onFold = foldBox.contains (e.getPosition());
    setMouseCursor (edgeAt (e.y) != nullptr ? juce::MouseCursor::UpDownResizeCursor
                    : onBox || onFold ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    juce::String tip = onBox ? (isFolder ? "Folder colour" : "Track colour") : onFold ? (view.session.isFolded (*track) ? "Unfold" : "Fold") : juce::String();
    if (tip.isEmpty() && (e.x < 12 || folderMark.contains (e.getPosition()) || folderTag.contains (e.getPosition())))
        if (auto* f = indent > 0 ? view.session.folderOf (*track) : nullptr)
            tip = "In the folder \"" + f->getName() + "\"";
    setTooltip (tip);
    repaint (colourBox.getUnion (foldBox).expanded (2));
}

void TrackHeader::mouseExit (const juce::MouseEvent&)
{
    repaint (colourBox.expanded (2));
}

namespace
{
    // the colour picker (.cpick): ten swatches in two rows, and No colour
    struct ColourPicker : public juce::Component
    {
        ColourPicker (juce::Colour now, std::function<void (juce::Colour)> pick) : current (now), onPick (std::move (pick))
        {
            setSize (5 * 26 + 4 * 6, 2 * 26 + 6 + 8 + 26);
        }
        juce::Colour current;
        std::function<void (juce::Colour)> onPick;
        int hover = -1;
        juce::Rectangle<int> swatch (int i) const   { return { (i % 5) * 32, (i / 5) * 32, 26, 26 }; }
        juce::Rectangle<int> none() const           { return { 0, 2 * 26 + 6 + 8, getWidth(), 26 }; }
        int at (juce::Point<int> p) const
        {
            for (int i = 0; i < 10; ++i) if (swatch (i).contains (p)) return i;
            return none().contains (p) ? 10 : -1;
        }
        void paint (juce::Graphics& g) override
        {
            for (int i = 0; i < 10; ++i)
            {
                auto r = swatch (i).toFloat();
                const auto c = Theme::trackColours[i];
                g.setColour (i == hover ? c.brighter (0.15f) : c);
                g.fillRoundedRectangle (r, 6.0f);
                if (c == current)
                {
                    g.setColour (juce::Colours::white);
                    g.drawRoundedRectangle (r.reduced (1.0f), 5.0f, 2.0f);
                    juce::Path tick;
                    tick.startNewSubPath (r.getCentreX() - 5.0f, r.getCentreY());
                    tick.lineTo (r.getCentreX() - 1.5f, r.getCentreY() + 3.5f);
                    tick.lineTo (r.getCentreX() + 5.0f, r.getCentreY() - 4.0f);
                    g.setColour (Theme::textOn (c));
                    g.strokePath (tick, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
            }
            auto n = none().toFloat();
            g.setColour (hover == 10 ? juce::Colour (0xff34373c) : juce::Colour (0xff2a2c30));
            g.fillRoundedRectangle (n, 6.0f);
            g.setColour (current.getAlpha() == 0 ? juce::Colour (0xff8a8e94) : juce::Colour (0xff45484d));
            g.drawRoundedRectangle (n.reduced (0.5f), 6.0f, 1.0f);
            g.setColour (Theme::soft);
            g.setFont (Theme::font (12.0f));
            g.drawText ("No colour", n, juce::Justification::centred, false);
        }
        void mouseMove (const juce::MouseEvent& e) override  { auto h = at (e.getPosition()); if (h != hover) { hover = h; repaint(); } }
        void mouseExit (const juce::MouseEvent&) override    { hover = -1; repaint(); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            const int i = at (e.getPosition());
            if (i < 0 || ! onPick) return;
            onPick (i < 10 ? Theme::trackColours[i] : juce::Colour());
        }
    };
}

void TrackHeader::pickColour()
{
    auto id = track->itemID;
    auto& v = view;
    auto picker = std::make_unique<ColourPicker> (track->getColour(), [&v, id] (juce::Colour c)
    {
        if (auto* t = te::findTrackForID (v.session.edit(), id))
        {
            if (t->getColour() != c)
            {
                v.session.mark ("Track colour");
                t->setColour (c);
            }
        }
        Pop::close();
        v.changed();
    });
    Pop::show (std::move (picker), "Track colour", localPointToGlobal (colourBox.getBottomLeft().translated (0, 4)));
}

void TrackHeader::mouseDrag (const juce::MouseEvent& e)
{
    if (resizing.isValid())
    {
        if (auto* t = te::findTrackForID (view.session.edit(), resizing))
            view.setHeight (*t, ViewState::snapHeight (resizeStart + (e.getScreenY() - resizeDownY)));    // screen position: this row itself may move
        return;
    }
    if (maybeMove && (moving || std::abs (e.getDistanceFromDragStartY()) > 6))
        if (auto* list = dynamic_cast<TrackHeaders*> (getParentComponent()))
        {
            moving = true;
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            list->trackDrag (*this, e.getScreenPosition());
        }
}

void TrackHeader::mouseUp (const juce::MouseEvent&)
{
    resizing = {};
    if (moving)
        if (auto* list = dynamic_cast<TrackHeaders*> (getParentComponent()))
            list->trackDrop (*this);        // (this row may be rebuilt by it: nothing of it is used after)
    maybeMove = moving = false;
}

void TrackHeader::mouseDown (const juce::MouseEvent& e)
{
    resizing = {};
    maybeMove = moving = false;
    if (! e.mods.isPopupMenu() && foldBox.contains (e.getPosition()) && edgeAt (e.y) == nullptr)
    {
        view.session.setFolded (*track, ! view.session.isFolded (*track));
        view.refreshFolders();
        view.changed();
        return;
    }
    if (! e.mods.isPopupMenu() && colourBox.contains (e.getPosition()) && edgeAt (e.y) == nullptr)
    {
        view.selectTrack (track.get());
        pickColour();
        return;
    }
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
    maybeMove = true;                       // held and dragged up or down, the track moves
}

//==============================================================================
void TrackHeaders::trackDrag (TrackHeader& h, juce::Point<int> screenPos)
{
    // the visible rows (folded-away tracks have none); the line goes between two of them
    const auto local = getLocalPoint (nullptr, screenPos);
    dragScreen = screenPos;
    // near the top or bottom edge: the list scrolls (so a track can go somewhere out of sight)
    constexpr int edge = 28;
    dragEdge = local.y < capH + edge ? -1 : local.y > getHeight() - edge ? 1 : 0;
    if (dragEdge != 0 && getTimerInterval() != 1000 / 30)
        startTimerHz (30);
    // a picture of the row, held under the mouse while it's dragged
    if (dragging != h.track->itemID || ! dragImage.isValid())
    {
        dragging = h.track->itemID;
        const int rowH = juce::jmin (h.getHeight(), view.heightOf (*h.track));
        dragImage = h.createComponentSnapshot (h.getLocalBounds().withHeight (juce::jmax (1, rowH)), false);
        dragFrom = h.getBounds().withHeight (rowH);
        grabOffset = local.y - h.getY();
    }
    dragFrom.setY (h.getY());                   // (the list may have scrolled since)
    dragY = juce::jlimit (capH - dragFrom.getHeight() / 2, getHeight() - dragFrom.getHeight() / 2, local.y - grabOffset);
    juce::Array<TrackHeader*> rows;
    for (auto* x : headers) if (x->isVisible() || view.rowHeight (*x->track) > 0) rows.add (x);
    juce::Array<te::AudioTrack*> moving { h.track.get() };
    if (Session::isFolder (*h.track)) moving.addArray (view.session.tracksIn (*h.track));

    int gap = rows.size();                  // the gap before rows[gap] (rows.size(): after the last)
    for (int i = 0; i < rows.size(); ++i)
        if (local.y < rows[i]->getBounds().getCentreY()) { gap = i; break; }
    auto* above = gap > 0 ? rows[gap - 1]->track.get() : nullptr;
    auto* below = gap < rows.size() ? rows[gap]->track.get() : nullptr;
    // dropped next to itself: nothing would change
    if ((above != nullptr && moving.contains (above) && above != h.track.get()) || above == h.track.get() || below == h.track.get())
    {
        dropLine = -1;
        repaint();
        return;
    }
    // into a folder: between its row and its tracks always; just below its last track when the mouse is right of
    // the folder bar (left of it: below the folder)
    auto* folderAbove = above == nullptr ? nullptr : Session::isFolder (*above) ? above : view.session.folderOf (*above);
    const bool openAbove = folderAbove != nullptr && ! view.session.isFolded (*folderAbove);
    const bool belowInside = below != nullptr && folderAbove != nullptr && view.session.folderOf (*below) == folderAbove;
    dropInto = openAbove && ! Session::isFolder (*h.track) && (belowInside || local.x >= 28);
    dropAfter = above != nullptr ? above->itemID : te::EditItemID();
    dropLine = gap < rows.size() ? rows[gap]->getY() : (rows.isEmpty() ? capH : rows.getLast()->getBottom());
    dropIndent = dropInto ? 12 : 0;
    repaint();
}

void TrackHeaders::trackDrop (TrackHeader& h)
{
    const bool go = dropLine >= 0;
    dropLine = -1;
    dragImage = {};
    dragging = {};
    dragEdge = 0;
    repaint();
    if (! go) return;
    auto* t = h.track.get();
    auto* after = dropAfter.isValid() ? dynamic_cast<te::AudioTrack*> (te::findTrackForID (view.session.edit(), dropAfter)) : nullptr;
    if (dropAfter.isValid() && after == nullptr) return;
    te::AudioTrack::Ptr keep (t);           // the row is rebuilt as the track moves
    juce::MessageManager::callAsync ([&s = view.session, keep, id = dropAfter, into = dropInto]
    {
        if (! s.hasEdit() || &keep->edit != &s.edit()) return;      // (another project opened in between)
        auto* a = id.isValid() ? dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.edit(), id)) : nullptr;
        if (keep->state.getParent().isValid() && (! id.isValid() || a != nullptr))
            s.moveTrack (*keep, a, into);
    });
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
    view.refreshFolders();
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
            h->onFolderMenu = [this] (te::AudioTrack& tr) { if (onFolderMenu) onFolderMenu (tr); };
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
        h->setVisible (th > 0 && y + th > capH && y < getHeight());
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
    // a track being dragged: its row dimmed where it was, its picture under the mouse, and a bright line where
    // it would go (indented: into the folder above it)
    if (dragImage.isValid())
    {
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRect (dragFrom);
        auto r = juce::Rectangle<int> (0, dragY, dragFrom.getWidth(), dragFrom.getHeight());
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRect (r.translated (0, 4));                                   // a shadow under it
        g.setOpacity (0.92f);
        g.drawImageAt (dragImage, r.getX(), r.getY());
        g.setOpacity (1.0f);
        g.setColour (Theme::white.withAlpha (0.8f));
        g.drawRect (r, 1);
    }
    if (dropLine >= 0)
    {
        g.setColour (Theme::white);
        g.fillRect (dropIndent + 4, juce::jmax (capH, dropLine - 1), getWidth() - dropIndent - 8, 3);
    }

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
    // right-click below the tracks: Add track (with no tracks yet, any click does it); a click there: nothing selected
    if (onMenu && e.y > capH && (e.mods.isPopupMenu() || headers.isEmpty()))
        onMenu (e, nullptr);
    else if (! e.mods.isPopupMenu() && view.selectedTrack.isValid())
        view.selectTrack (nullptr);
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

void TrackHeaders::autoScrollDrag()
{
    if (dragEdge == 0 || ! dragging.isValid()) return;
    if (! juce::ModifierKeys::getCurrentModifiersRealtime().isLeftButtonDown()) { dragEdge = 0; return; }   // (let go: no more scrolling)
    TrackHeader* h = nullptr;
    for (auto* x : headers) if (x->track != nullptr && x->track->itemID == dragging) h = x;
    if (h == nullptr) { dragEdge = 0; return; }
    const int maxY = juce::jmax (0, view.totalHeight() + 120 - (getHeight() - capH));
    const int next = juce::jlimit (0, maxY, view.scrollY + dragEdge * 14);
    if (next == view.scrollY) return;
    view.scrollY = next;
    view.changed();
    layout();                                   // the rows move now, so the line lands between the right two
    trackDrag (*h, dragScreen);
}

void TrackHeaders::timerCallback()
{
    autoScrollDrag();
    if (! isShowing()) return;
    for (auto* h : headers)
        if (h->isVisible())
            h->tick();
    // the faders follow automation while it plays; stopped, they only move when you edit (a few looks a second)
    auto& tc = view.session.transport();
    const int want = tc.isPlaying() || tc.isRecording() || dragEdge != 0 ? 30 : 5;
    if (getTimerInterval() != 1000 / want)
        startTimerHz (want);
}
