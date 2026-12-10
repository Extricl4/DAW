#include "MainComponent.h"
#include "Dialogs.h"
#include "Core/AudioSetup.h"
#include "Core/HitFinder.h"
#include "Core/WavePeaks.h"

static constexpr int barH = 44, headerW = 300, browserW = 250, rulerH = Ruler::height;

MainComponent::MainComponent (Session& s, juce::PropertiesFile& p) : session (s), settings (p)
{
    setLookAndFeel (&laf);
    juce::LookAndFeel::setDefaultLookAndFeel (&laf);
    setOpaque (true);
    setWantsKeyboardFocus (true);

    for (auto* c : std::initializer_list<juce::Component*> { &top, &bottom, &arrange, &headers, &browser, &mixer, &chain, &roll, &editor })
        addAndMakeVisible (c);
    headers.lanes = &arrange.lanes;

    showBrowser = settings.getBoolValue ("showBrowser", true);
    showBottom = settings.getBoolValue ("showBottom", true);
    bottomH = settings.getIntValue ("bottomHeight", 300);
    view.follow = settings.getBoolValue ("follow", true);

    // ---- top bar
    top.onFileMenu = [this] { fileMenu(); };
    top.onSettings = [this] { openSettings(); };
    top.onUndo = [this] { session.undo(); };
    top.onRedo = [this] { session.redo(); };
    top.onZoomIn = [this] { view.zoomAround (1.25, arrange.lanes.getWidth() * 0.5); };
    top.onZoomOut = [this] { view.zoomAround (0.8, arrange.lanes.getWidth() * 0.5); };
    top.onZoomFit = [this] { arrange.zoomToFit(); };
    top.onToggleBrowser = [this] { showBrowser = ! showBrowser; settings.setValue ("showBrowser", showBrowser); resized(); };
    top.onToggleBottom = [this] { showBottom = ! showBottom; settings.setValue ("showBottom", showBottom); resized(); };

    // ---- bottom bar
    bottom.onTab = [this] (int t) { if (showBottom && bottomTab == t) showBottom = false; else { showBottom = true; setBottomTab (t); } resized(); };
    bottom.onPlay = [this] { togglePlay(); };
    bottom.onRecord = [this] { toggleRecord(); };
    bottom.device.onClick = [this] { deviceMenu(); };

    // ---- arrangement
    arrange.lanes.onOpenClip = [this] (te::Clip& c) { openClip (c); };
    arrange.lanes.onPluginDropped = [this] (const juce::String& key, te::AudioTrack* t) { addPluginByKey (key, t); };
    arrange.lanes.onContextMenu = [this] (const juce::MouseEvent&, te::AudioTrack* t, te::Clip* c)
    {
        if (c != nullptr) clipMenu (*c);
        else              trackMenu (t);
    };

    headers.onMenu = [this] (const juce::MouseEvent&, te::AudioTrack* t) { trackMenu (t); };
    headers.onAddTrack = [this]
    {
        juce::PopupMenu m;
        m.addItem ("Audio track", [this] { newTrack (TrackKind::audio); });
        m.addItem ("Instrument track", [this] { newTrack (TrackKind::instrument); });
        m.addItem ("FX track (for sends)", [this] { newTrack (TrackKind::fx); });
        m.showMenuAsync ({});
    };
    headers.onInstrumentClick = [this] (te::AudioTrack& t)
    {
        view.selectTrack (&t);
        if (auto* pl = session.instrumentOf (t)) pl->showWindowExplicitly();
        else { showBrowser = true; browser.showInstruments (true); resized(); }
    };
    headers.onPluginDropped = [this] (const juce::String& key, te::AudioTrack* t) { addPluginByKey (key, t); };

    mixer.onMenu = [this] (const juce::MouseEvent&, te::AudioTrack& t) { trackMenu (&t); };
    chain.onPluginDropped = [this] (const juce::String& key, te::AudioTrack* t) { addPluginByKey (key, t); };
    chain.onAddPlugin = [this] { showBrowser = true; browser.showInstruments (false); resized(); };
    roll.onPopOut = [this] { toggleRollWindow(); };

    browser.onAdd = [this] (const juce::String& key) { addPluginByKey (key, view.selected()); };
    browser.onScan = [this] { openSettings (2); };

    roll.onOtherKey = [this] (const juce::KeyPress& k) { return keyPressed (k); };
    juce::Desktop::getInstance().addFocusChangeListener (this);
    view.addChangeListener (this);
    session.onEditChanged = [this] { editChanged(); };
    session.onEditAboutToChange = [this] { releaseEdit(); };
    if (session.hits != nullptr)
        session.hits->onFound = [this] { arrange.lanes.restyleClips(); editor.repaint(); };
    if (session.peaks != nullptr)
        session.peaks->onReady = [this] { arrange.lanes.restyleClips(); editor.repaint(); };
    arrange.onRebuilt = [this] { checkEditors(); };
    editChanged();
    setBottomTab (settings.getIntValue ("bottomTab", 0));
    startTimerHz (2);

    // anything start-up wants to tell you (a project that couldn't be opened, a crash last time, safe start)
    if (session.startupNote.isNotEmpty())
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this)]
        {
            if (safe == nullptr) return;
            auto note = safe->session.startupNote.trim();
            safe->session.startupNote = {};
            Theme::notify (APP_NAME, note, safe.getComponent(), false);
        });

    // your audio interface couldn't be opened at start-up (Cubase has it?): say so once the window is up
    if (session.audio != nullptr && session.audio->problem.isNotEmpty())
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->showAudioProblem(); });
}

MainComponent::~MainComponent()
{
    juce::Desktop::getInstance().removeFocusChangeListener (this);
    view.removeChangeListener (this);
    session.onEditChanged = nullptr;
    session.onEditAboutToChange = nullptr;
    if (session.hits != nullptr) session.hits->onFound = nullptr;
    if (session.peaks != nullptr) session.peaks->onReady = nullptr;
    releaseEdit();
    if (rollWindow != nullptr) { rollWindow->setContentNonOwned (nullptr, false); rollWindow.reset(); }
    if (settingsWindow != nullptr) delete settingsWindow.getComponent();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void MainComponent::releaseEdit()
{
    // Clips, tracks and plugins clean up after themselves through their project, so nothing may
    // still hold one when the project is deleted.
    roll.setClip (nullptr);
    editor.setClip (nullptr);
    arrange.releaseEdit();
    headers.releaseEdit();
    mixer.releaseEdit();
    chain.releaseEdit();
    view.selectedClips.clear();
}

void MainComponent::checkEditors()
{
    auto& e = session.edit();
    if (auto* c = roll.getClip(); c != nullptr && c->getTrack() == nullptr)
        roll.setClip (dynamic_cast<te::MidiClip*> (te::findClipForID (e, c->itemID)));      // undo brings a clip back as a new object
    if (auto* c = editor.getClip(); c != nullptr && c->getTrack() == nullptr)
        editor.setClip (dynamic_cast<te::WaveAudioClip*> (te::findClipForID (e, c->itemID)));
}

void MainComponent::editChanged()
{
    view.selectedClips.clear();
    view.heights.clear();
    view.autoShown.clear();
    view.autoParam.clear();
    view.scrollBeats = 0;
    view.scrollY = 0;
    arrange.editChanged();
    headers.editChanged();
    mixer.editChanged();
    chain.editChanged();
    roll.editChanged();
    editor.editChanged();
    view.selectTrack (session.tracks().getFirst());
    top.refresh();
    bottom.refresh();
    timerCallback();
}

void MainComponent::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // the audio editor follows the selection when exactly one audio clip is selected
    auto sel = view.selectedClipList();
    if (sel.size() == 1)
        if (auto* w = dynamic_cast<te::WaveAudioClip*> (sel[0]))
            editor.setClip (w);
    checkEditors();
}

void MainComponent::globalFocusChanged (juce::Component* c)
{
    // Buttons and faders must not keep the keyboard: Space has to play/stop, not click the last button pressed.
    if (c != nullptr && c != this && isParentOf (c) && (dynamic_cast<juce::Button*> (c) != nullptr || dynamic_cast<juce::Slider*> (c) != nullptr))
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->grabKeyboardFocus(); });

    // a message box or menu closed and nothing has the keyboard: take it back, so shortcuts keep working
    if (c == nullptr)
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->reclaimKeyboard(); });
}

void MainComponent::reclaimKeyboard()
{
    if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
    {
        // a box is still closing: look again in a moment
        juce::Timer::callAfterDelay (150, [safe = juce::Component::SafePointer<MainComponent> (this)]
        {
            if (safe != nullptr && juce::ModalComponentManager::getInstance()->getNumModalComponents() == 0) safe->reclaimKeyboard();
        });
        return;
    }
    auto* focused = juce::Component::getCurrentlyFocusedComponent();
    if ((focused == nullptr || focused == getTopLevelComponent()) && isShowing())
        grabKeyboardFocus();
}

void MainComponent::timerCallback()
{
    checkEditors();

    // dropouts during a take: say so when it ends (the take may have clicks in it)
    const bool rec = session.transport().isRecording();
    if (session.audio != nullptr)
    {
        if (rec && ! wasRecording)
            dropoutsAtRecordStart = session.audio->dropouts();
        if (! rec && wasRecording && dropoutsAtRecordStart >= 0)
            if (auto n = session.audio->dropouts() - dropoutsAtRecordStart; n > 0)
                Theme::notify ("Dropouts while recording", juce::String (n) + (n == 1 ? " dropout" : " dropouts")
                               + " happened during that take, so it may have clicks or gaps.\n"
                                 "A larger buffer size in the driver's control panel (click the device readout at the bottom) prevents them.", this);
    }
    wasRecording = rec;
    view.follow = settings.getBoolValue ("follow", true);
    if (setTitle)
        setTitle (session.getTitle() + (session.hasUnsavedChanges() ? " *" : "") + "  -  " + APP_NAME
                  + (session.pluginsOff ? "  (plugins off: safe start)" : ""));
}

juce::Component* MainComponent::bottomPanel (int tab)
{
    switch (tab)
    {
        case 0:  return &mixer;
        case 1:  return &chain;
        case 2:  return &roll;
        default: return &editor;
    }
}

void MainComponent::setBottomTab (int t)
{
    bottomTab = juce::jlimit (0, 3, t);
    settings.setValue ("bottomTab", bottomTab);
    bottom.setTab (showBottom ? bottomTab : -1);
    resized();
}

//==============================================================================
void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg);
    auto corner = juce::Rectangle<int> (0, barH, headerW, rulerH);
    g.setColour (Theme::ruler);
    g.fillRect (corner);
    g.setColour (juce::Colour (0xff4a4d52));
    g.fillRect (corner.removeFromBottom (1));
    if (showBottom)
    {
        g.setColour (Theme::line2);
        g.fillRect (splitter.withSizeKeepingCentre (splitter.getWidth(), 1));
    }
    if (showBottom && bottomTab == 2 && rollWindow != nullptr)
    {
        auto area = splitter.withY (splitter.getBottom()).withHeight (getHeight() - barH - splitter.getBottom());
        g.setColour (Theme::panel);
        g.fillRect (area);
    }
}

void MainComponent::resized()
{
    auto r = getLocalBounds();
    top.setBounds (r.removeFromTop (barH));
    bottom.setBounds (r.removeFromBottom (barH));
    bottom.setTab (showBottom ? bottomTab : -1);

    browser.setVisible (showBrowser);
    if (showBrowser)
        browser.setBounds (r.removeFromRight (browserW));

    for (int i = 0; i < 4; ++i)
        if (! (i == 2 && rollWindow != nullptr))
            bottomPanel (i)->setVisible (false);
    splitter = {};
    if (showBottom)
    {
        auto h = juce::jlimit (120, juce::jmax (120, r.getHeight() - 160), bottomH);   // bottomH itself is kept as the user set it
        auto panel = r.removeFromBottom (h);
        splitter = r.removeFromBottom (6);
        if (! (bottomTab == 2 && rollWindow != nullptr))
        {
            auto* shown = bottomPanel (bottomTab);
            shown->setBounds (panel);
            shown->setVisible (true);
        }
    }

    auto left = r.removeFromLeft (headerW);
    headers.setBounds (left.withTrimmedTop (rulerH));
    arrange.setBounds (r);
    repaint();
}

void MainComponent::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (splitter.contains (e.getPosition()) ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
}

void MainComponent::mouseDown (const juce::MouseEvent& e)
{
    splitStart = splitter.contains (e.getPosition()) ? juce::jmax (120, getHeight() - barH - splitter.getBottom()) : 0;
    grabKeyboardFocus();
}

void MainComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (splitStart > 0)
    {
        bottomH = juce::jlimit (120, juce::jmax (120, getHeight() - 2 * barH - 160), splitStart - e.getDistanceFromDragStartY());
        settings.setValue ("bottomHeight", bottomH);
        resized();
    }
}

//==============================================================================
void MainComponent::togglePlay()
{
    auto& tc = session.transport();
    if (tc.isPlaying()) tc.stop (false, false);
    else                tc.play (false);
    bottom.refresh();
}

void MainComponent::toggleRecord()
{
    auto& tc = session.transport();
    if (tc.isRecording())
    {
        tc.stop (false, false);
        bottom.refresh();
        return;
    }

    // check before starting, so a take is never lost to something that could have been seen coming
    juce::String problem;
    auto folder = session.getFile().getParentDirectory();
    const bool anyArmed = [this] { for (auto* t : session.tracks()) if (session.isArmed (*t)) return true; return false; }();
    if (session.engine.getDeviceManager().deviceManager.getCurrentAudioDevice() == nullptr)
        problem = "No audio device is open. Click the device readout at the bottom right (or Settings > Audio) to choose one.";
    else if (! anyArmed)
        problem = "No track is armed. Click the round record button on the track you want to record onto, then press R again.";
    else if (! folder.hasWriteAccess())
        problem = "The project folder can't be written to:\n" + folder.getFullPathName();
    else if (folder.getBytesFreeOnVolume() < (juce::int64) 500 * 1024 * 1024)
        problem = "The drive with the project has less than 500 MB free. Make some room first, so the recording can't be cut off.";

    if (problem.isNotEmpty())
    {
        Theme::notify ("Can't record yet", problem, this);
        return;
    }
    tc.record (false);
    bottom.refresh();
}

te::AudioTrack* MainComponent::newTrack (TrackKind kind)
{
    auto* sel = view.selected();
    session.mark ("Add track");
    auto idx = sel != nullptr ? session.tracks().indexOf (sel) + 1 : -1;
    auto* t = session.addTrack (kind, idx);
    view.selectTrack (t);
    return t;
}

void MainComponent::openClip (te::Clip& c)
{
    if (auto* m = dynamic_cast<te::MidiClip*> (&c))
    {
        roll.setClip (m);
        if (rollWindow != nullptr) { rollWindow->toFront (true); return; }
        showBottom = true;
        setBottomTab (2);
    }
    else if (auto* w = dynamic_cast<te::WaveAudioClip*> (&c))
    {
        editor.setClip (w);
        showBottom = true;
        setBottomTab (3);
    }
    resized();
}

void MainComponent::toggleRollWindow()
{
    if (rollWindow != nullptr)
    {
        rollWindow->setContentNonOwned (nullptr, false);
        rollWindow.reset();
        addAndMakeVisible (roll);
        resized();
        return;
    }
    struct RollWindow : public juce::DocumentWindow
    {
        RollWindow (std::function<void()> close) : juce::DocumentWindow ("Piano roll", Theme::panel, juce::DocumentWindow::allButtons), onClose (std::move (close)) {}
        void closeButtonPressed() override { juce::MessageManager::callAsync ([f = onClose] { f(); }); }
        std::function<void()> onClose;
    };
    removeChildComponent (&roll);
    rollWindow = std::make_unique<RollWindow> ([safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->toggleRollWindow(); });
    rollWindow->setUsingNativeTitleBar (true);
    rollWindow->setResizable (true, false);
    roll.setSize (1100, 560);
    rollWindow->setContentNonOwned (&roll, true);
    rollWindow->centreWithSize (1100, 560);
    rollWindow->setVisible (true);
    resized();
}

void MainComponent::addPluginByKey (const juce::String& key, te::AudioTrack* target)
{
    const bool builtIn = Browser::isBuiltIn (key);
    auto id = key.fromFirstOccurrenceOf (":", false, false);
    juce::PluginDescription desc;
    bool instrument = false;

    if (builtIn)
        instrument = id == "4osc" || id == "sampler";
    else if (auto d = session.engine.getPluginManager().knownPluginList.getTypeForIdentifierString (id))
    {
        desc = *d;
        instrument = d->isInstrument;
    }
    else
        return;

    session.mark ("Add plugin");
    // instruments go on instrument tracks: dropping one elsewhere makes a new instrument track for it
    if (target == nullptr || (instrument && Session::kindOf (*target) != TrackKind::instrument))
        target = session.addTrack (instrument ? TrackKind::instrument : TrackKind::audio, -1, instrument ? (builtIn ? juce::String ("Synth") : desc.name) : juce::String());
    if (target == nullptr) return;

    auto pl = builtIn ? session.addBuiltIn (*target, id) : session.addPlugin (*target, desc);
    view.selectTrack (target);

    // a VST3 that won't load (missing, broken, or plugins are off): say so instead of showing nothing
    if (auto* ext = dynamic_cast<te::ExternalPlugin*> (pl.get()); ext != nullptr && ext->getAudioPluginInstance() == nullptr)
    {
        auto name = desc.name;
        ext->deleteFromParent();
        Theme::notify ("Couldn't load " + name,
            session.pluginsOff ? juce::String ("Plugins are switched off for this session (safe start). Restart ") + APP_NAME + " to load them."
                               : juce::String ("The plugin didn't start. It may have been moved, uninstalled or be damaged.\n"
                                               "Settings > Plugins > Scan for VST3 plugins updates the list."), this);
        return;
    }
    if (pl != nullptr)
        pl->showWindowExplicitly();
}

void MainComponent::deleteSelectedClips()
{
    auto list = view.selectedClipList();
    if (list.isEmpty()) return;
    session.mark ("Delete clips");
    for (auto* c : list)
    {
        if (roll.getClip() == c) roll.setClip (nullptr);
        if (editor.getClip() == c) editor.setClip (nullptr);
        c->removeFromParent();
    }
    view.selectedClips.clear();
    view.changed();
}

void MainComponent::duplicateSelectedClips()
{
    auto list = view.selectedClipList();
    if (list.isEmpty()) return;
    session.mark ("Duplicate clips");
    te::TimePosition a = list[0]->getEditTimeRange().getStart(), b = a;
    for (auto* c : list) { a = juce::jmin (a, c->getEditTimeRange().getStart()); b = juce::jmax (b, c->getEditTimeRange().getEnd()); }
    std::set<te::EditItemID> sel;
    for (auto* c : list)
        if (auto copy = te::duplicateClip (*c))
        {
            copy->setStart (c->getEditTimeRange().getStart() + (b - a), false, true);   // right after the selection
            sel.insert (copy->itemID);
        }
    view.selectedClips = sel;
    view.changed();
}

void MainComponent::copyClips (bool cut)
{
    auto list = view.selectedClipList();
    if (list.isEmpty()) return;
    session.copyClips (list);
    if (cut) deleteSelectedClips();
}

void MainComponent::pasteClips()
{
    if (! session.hasClipboard()) return;
    session.mark ("Paste");
    auto made = session.paste (session.transport().getPosition(), view.selected() != nullptr ? view.selected() : session.tracks().getFirst());
    view.selectedClips.clear();
    for (auto* c : made) view.selectedClips.insert (c->itemID);
    view.changed();
}

void MainComponent::splitAtPlayhead()
{
    auto at = session.transport().getPosition();
    auto list = view.selectedClipList();
    if (list.isEmpty())
        if (auto* t = view.selected())
            for (auto* c : t->getClips())
                list.add (c);
    session.mark ("Split");
    session.splitAt (list, at);
}

void MainComponent::nudge (int direction, bool byBar)
{
    auto list = view.selectedClipList();
    if (list.isEmpty())
    {
        // nothing selected: the playhead goes to the next / previous bar (or grid step)
        auto now = view.toBeat (session.transport().getPosition());
        auto stepLen = byBar ? view.barLength (now) : (view.grid > 0 ? view.grid : view.barLength (now));
        auto target = direction > 0 ? std::floor (now / stepLen + 1e-6) * stepLen + stepLen
                                    : std::ceil (now / stepLen - 1e-6) * stepLen - stepLen;
        session.transport().setPosition (view.toTime (juce::jmax (0.0, target)));
        return;
    }
    double first = 1e18;
    for (auto* c : list) first = juce::jmin (first, c->getStartBeat().inBeats());
    auto stepLen = byBar ? view.barLength (first) : (view.grid > 0 ? view.grid : view.barLength (first));
    auto delta = direction * stepLen;
    if (first + delta < 0) delta = -first;                       // never before the start of the song
    if (delta == 0.0) return;
    session.mark ("Nudge clips");
    for (auto* c : list)
        c->setStart (view.toTime (c->getStartBeat().inBeats() + delta), false, true);
    view.changed();
}

void MainComponent::selectAllClips()
{
    view.selectedClips.clear();
    for (auto* t : session.tracks())
        for (auto* c : t->getClips())
            view.selectedClips.insert (c->itemID);
    view.changed();
}

void MainComponent::quantizeSelected()
{
    auto g = view.grid > 0 ? view.grid : 0.25;
    bool any = false;
    for (auto* c : view.selectedClipList())
        if (auto* m = dynamic_cast<te::MidiClip*> (c))
        {
            if (! any) session.mark ("Quantize");
            any = true;
            for (auto* n : m->getSequence().getNotes())
                n->setStartAndLength (te::BeatPosition::fromBeats (std::round (n->getStartBeat().inBeats() / g) * g), n->getLengthBeats(), &session.edit().getUndoManager());
        }
}

bool MainComponent::keyPressed (const juce::KeyPress& k)
{
    const auto mods = k.getModifiers();
    const auto cmd = mods.isCommandDown();
    const auto c = juce::CharacterFunctions::toLowerCase (k.getTextCharacter());
    const auto code = (int) juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) k.getKeyCode());   // letter keys arrive in either case depending on the system

    if (cmd)
    {
        if (code == 'Z' && mods.isShiftDown()) { session.redo(); return true; }
        if (code == 'Z') { session.undo(); return true; }
        if (code == 'Y') { session.redo(); return true; }
        if (code == 'S' && mods.isShiftDown()) { saveProjectAs(); return true; }
        if (code == 'S') { session.save(); return true; }
        if (code == 'O') { openProject(); return true; }
        if (code == 'N') { whenSafeToDiscard ([this] { session.newProject(); }); return true; }
        if (code == 'D') { duplicateSelectedClips(); return true; }
        if (code == 'A') { selectAllClips(); return true; }
        if (code == 'C') { copyClips (false); return true; }
        if (code == 'X') { copyClips (true); return true; }
        if (code == 'V') { pasteClips(); return true; }
        if (code == 'E') { Dialogs::showExport (session, this); return true; }
        if (code == 'T') { newTrack (mods.isShiftDown() ? TrackKind::instrument : TrackKind::audio); return true; }
        if (code == ',') { openSettings(); return true; }
        return false;
    }

    if (k == juce::KeyPress::spaceKey)  { togglePlay(); return true; }
    if (k.isKeyCode (juce::KeyPress::leftKey) || k.isKeyCode (juce::KeyPress::rightKey)) { nudge (k.isKeyCode (juce::KeyPress::rightKey) ? 1 : -1, mods.isShiftDown()); return true; }
    if (k.isKeyCode (juce::KeyPress::upKey) || k.isKeyCode (juce::KeyPress::downKey))
    {
        auto list = session.tracks();
        auto i = list.indexOf (view.selected()) + (k.isKeyCode (juce::KeyPress::downKey) ? 1 : -1);
        if (! list.isEmpty())
            if (auto* t = list[juce::jlimit (0, list.size() - 1, i)]) view.selectTrack (t);
        return true;
    }
    if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) { deleteSelectedClips(); return true; }
    if (k == juce::KeyPress::homeKey)   { session.transport().setPosition ({}); return true; }
    if (k == juce::KeyPress::escapeKey) { view.selectedClips.clear(); view.changed(); return true; }

    switch (c)
    {
        case 'r': toggleRecord(); return true;
        case 'l': case '/': { auto& tc = session.transport(); tc.looping = ! tc.looping.get(); view.changed(); return true; }
        case 'c': { auto& e = session.edit(); e.clickTrackEnabled = ! e.clickTrackEnabled.get(); bottom.refresh(); return true; }
        case '1': case '2': case '3': case '4': view.tool = (ViewState::Tool) (c - '1'); view.changed(); return true;
        case 'x': splitAtPlayhead(); return true;
        case 'q': quantizeSelected(); return true;
        case '+': case '=': view.zoomAround (1.25, arrange.lanes.getWidth() * 0.5); return true;
        case '-': view.zoomAround (0.8, arrange.lanes.getWidth() * 0.5); return true;
        case 'f': arrange.zoomToFit(); return true;
        case 'm': if (auto* t = view.selected()) { session.mark ("Mute"); t->setMute (! t->isMuted (false)); } return true;
        case 's': if (auto* t = view.selected()) { session.mark ("Solo"); t->setSolo (! t->isSolo (false)); } return true;
        default: break;
    }
    return false;
}

//==============================================================================
// Menus remember tracks and clips by their ID and look them up when an item is chosen: a menu never holds
// onto anything, so whatever happens while it's open (or while it's being cleaned up) can't leave it pointing
// at something that's gone.
te::AudioTrack* MainComponent::trackById (te::EditItemID id) const
{
    return dynamic_cast<te::AudioTrack*> (te::findTrackForID (session.edit(), id));
}

te::Clip* MainComponent::clipById (te::EditItemID id) const
{
    auto* c = te::findClipForID (session.edit(), id);
    return c != nullptr && c->getTrack() != nullptr ? c : nullptr;
}

void MainComponent::trackMenu (te::AudioTrack* t)
{
    juce::PopupMenu m;
    if (t != nullptr)
    {
        const auto id = t->itemID;
        const auto kind = Session::kindOf (*t);
        m.addItem ("Rename", [this, id]
        {
            auto* track = trackById (id);
            if (track == nullptr) return;
            auto* w = new juce::AlertWindow ("Rename track", {}, juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", track->getName());
            w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([this, id, w] (int r)
            {
                auto name = w->getTextEditorContents ("name").trim();
                if (auto* tr = trackById (id); tr != nullptr && r == 1 && name.isNotEmpty())
                {
                    session.mark ("Rename track");
                    tr->setName (name);
                    if (Session::kindOf (*tr) == TrackKind::fx) session.edit().setAuxBusName (session.busOf (*tr), name);
                }
            }), true);
        });
        m.addItem ("Duplicate", [this, id]
        {
            if (auto* tr = trackById (id)) { session.mark ("Duplicate track"); view.selectTrack (session.duplicateTrack (*tr)); }
        });
        m.addItem ("Delete", [this, id]
        {
            if (auto* tr = trackById (id))
            {
                session.mark ("Delete track");
                if (roll.getClip() && roll.getClip()->getTrack() == tr) roll.setClip (nullptr);
                if (editor.getClip() && editor.getClip()->getTrack() == tr) editor.setClip (nullptr);
                session.deleteTrack (*tr);
            }
        });
        m.addSeparator();

        if (kind != TrackKind::fx)
        {
            juce::PopupMenu inputs;
            auto names = session.inputNames (kind);
            auto current = session.inputIndex (*t);
            inputs.addItem ("None", true, current < 0, [this, id] { if (auto* tr = trackById (id)) session.setInput (*tr, -1); });
            for (int i = 0; i < names.size(); ++i)
                inputs.addItem (names[i], true, i == current, [this, id, i] { if (auto* tr = trackById (id)) session.setInput (*tr, i); });
            m.addSubMenu ("Input", inputs);

            juce::PopupMenu sends;
            for (auto* fx : session.fxTracks())
            {
                auto bus = session.busOf (*fx);
                auto fxId = fx->itemID;
                const bool has = session.sendTo (*t, bus) != nullptr;
                sends.addItem (fx->getName(), true, has, [this, id, fxId, bus, has]
                {
                    auto* tr = trackById (id);
                    auto* fxTrack = trackById (fxId);
                    if (tr == nullptr || fxTrack == nullptr) return;
                    session.mark ("Send");
                    if (has) session.removeSend (*tr, bus); else session.addSend (*tr, *fxTrack);
                });
            }
            sends.addSeparator();
            sends.addItem ("New FX track with a send", [this, id]
            {
                if (trackById (id) == nullptr) return;
                session.mark ("New FX track");
                if (auto* fx = session.addTrack (TrackKind::fx))
                    if (auto* tr = trackById (id)) session.addSend (*tr, *fx);
            });
            m.addSubMenu ("Sends", sends);

            const bool frozen = t->isFrozen (te::Track::individualFreeze);
            m.addItem (frozen ? "Unfreeze" : "Freeze (render the plugins to save CPU)", ! t->getClips().isEmpty() || frozen, frozen, [this, id, frozen]
            {
                if (auto* tr = trackById (id))
                {
                    session.transport().stop (false, false);
                    tr->setFrozen (! frozen, te::Track::individualFreeze);
                }
            });
        }
        m.addItem (view.showsAuto (*t) ? "Hide automation" : "Show automation", [this, id]
        {
            if (view.autoShown.count (id) > 0) view.autoShown.erase (id); else view.autoShown.insert (id);
            view.changed();
        });
        m.addSeparator();
    }
    m.addItem ("Add audio track", [this] { newTrack (TrackKind::audio); });
    m.addItem ("Add instrument track", [this] { newTrack (TrackKind::instrument); });
    m.addItem ("Add FX track", [this] { newTrack (TrackKind::fx); });
    m.showMenuAsync ({});
}

void MainComponent::clipMenu (te::Clip& c)
{
    juce::PopupMenu m;
    const auto id = c.itemID;
    if (dynamic_cast<te::MidiClip*> (&c) != nullptr)
    {
        m.addItem ("Edit in the piano roll", [this, id] { if (auto* cl = clipById (id)) openClip (*cl); });
        m.addItem ("Quantize notes", [this] { quantizeSelected(); });
    }
    if (auto* w = dynamic_cast<te::WaveAudioClip*> (&c))
    {
        m.addItem ("Edit in the audio editor", [this, id] { if (auto* cl = clipById (id)) openClip (*cl); });
        if (w->hasAnyTakes())
        {
            juce::PopupMenu takes;
            auto names = w->getTakeDescriptions();
            for (int i = 0; i < names.size(); ++i)
                takes.addItem (names[i], true, w->getCurrentTake() == i, [this, id, i]
                {
                    if (auto* wc = dynamic_cast<te::WaveAudioClip*> (clipById (id))) { session.mark ("Choose take"); wc->setCurrentTake (i); }
                });
            m.addSubMenu ("Takes", takes);
        }
    }
    auto pos = session.transport().getPosition();
    m.addItem ("Split at the playhead", pos > c.getEditTimeRange().getStart() && pos < c.getEditTimeRange().getEnd(), false, [this] { splitAtPlayhead(); });
    m.addSeparator();
    m.addItem ("Copy", [this] { copyClips (false); });
    m.addItem ("Cut", [this] { copyClips (true); });
    m.addItem ("Duplicate", [this] { duplicateSelectedClips(); });
    m.addSeparator();
    m.addItem ("Delete", [this] { deleteSelectedClips(); });
    m.showMenuAsync ({});
}

void MainComponent::fileMenu()
{
    juce::PopupMenu m;
    m.addItem ("New project", [this] { whenSafeToDiscard ([this] { session.newProject(); }); });
    m.addItem ("Open...", [this] { openProject(); });
    juce::PopupMenu recent;
    for (auto& path : juce::StringArray::fromLines (settings.getValue ("recent")))
        if (juce::File (path).existsAsFile() && juce::File (path) != session.getFile())
            recent.addItem (juce::File (path).getFileNameWithoutExtension(), [this, path]
            {
                whenSafeToDiscard ([this, path]
                {
                    if (! session.open (juce::File (path)))
                        Theme::notify ("Couldn't open \"" + juce::File (path).getFileNameWithoutExtension() + "\"", session.lastError + "\n\n" + path, this);
                });
            });
    m.addSubMenu ("Open recent", recent, recent.getNumItems() > 0);
    m.addSeparator();
    m.addItem ("Save", [this] { session.save(); });
    m.addItem ("Save as...", [this] { saveProjectAs(); });
    m.addSeparator();
    m.addItem ("Export audio...", [this] { Dialogs::showExport (session, this); });
    m.addItem ("Show project folder", [this] { session.getFile().revealToUser(); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&top.file));
}

void MainComponent::whenSafeToDiscard (std::function<void()> then)
{
    if (! session.hasUnsavedChanges()) { then(); return; }
    if (askingToDiscard) return;                  // already asking
    askingToDiscard = true;
    auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle ("Save changes?")
                    .withMessage ("\"" + session.getTitle() + "\" has changes that are not saved.")
                    .withButton ("Save").withButton ("Don't save").withButton ("Cancel").withAssociatedComponent (this);
    juce::AlertWindow::showAsync (opts, [safe = juce::Component::SafePointer<MainComponent> (this), then] (int r)
    {
        if (safe == nullptr) return;
        safe->askingToDiscard = false;
        if (r == 0) return;                                          // cancel
        if (r == 1 && ! safe->session.save())
        {
            Theme::notify ("Couldn't save", "The project couldn't be saved, so nothing was closed.", safe.getComponent());
            return;
        }
        if (r == 2) safe->session.autosaveFile().deleteFile();      // thrown away on purpose: no recovery offer next time
        then();
    });
}

void MainComponent::openProject()
{
    whenSafeToDiscard ([this] { chooseProjectToOpen(); });
}

void MainComponent::chooseProjectToOpen()
{
    auto fc = std::make_shared<juce::FileChooser> ("Open a project", Session::projectsFolder(), "*" + juce::String (te::editFileSuffix));
    fc->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, fc] (const juce::FileChooser&)
    {
        auto f = fc->getResult();
        if (f.existsAsFile() && ! session.open (f))
            Theme::notify ("Couldn't open \"" + f.getFileNameWithoutExtension() + "\"", session.lastError + "\n\n" + f.getFullPathName(), this);
    });
}

void MainComponent::saveProjectAs()
{
    auto fc = std::make_shared<juce::FileChooser> ("Save the project as", session.getFile(), "*" + juce::String (te::editFileSuffix));
    fc->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [this, fc] (const juce::FileChooser&)
    {
        auto f = fc->getResult();
        if (f != juce::File())
            session.saveAs (f.withFileExtension (te::editFileSuffix));
    });
}

void MainComponent::showAudioProblem()
{
    if (session.audio == nullptr || session.audio->problem.isEmpty())
        return;
    auto* dev = session.engine.getDeviceManager().deviceManager.getCurrentAudioDevice();
    auto msg = session.audio->problem + "\n\nIf another program (like Cubase) is using it, close that program and click Try again.";
    msg << "\n\n" << (dev != nullptr ? "Until then, sound plays through " + dev->getName() + "." : juce::String ("Until then there is no sound."));
    auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon)
                                         .withTitle ("Audio interface not available")
                                         .withMessage (msg)
                                         .withButton ("Try again")
                                         .withButton ("Continue")
                                         .withAssociatedComponent (this);
    juce::AlertWindow::showAsync (opts, [safe = juce::Component::SafePointer<MainComponent> (this)] (int result)
    {
        if (safe != nullptr && result == 1)
            safe->retryAudioDevice();
    });
}

void MainComponent::retryAudioDevice()
{
    if (session.audio == nullptr)
        return;
    session.transport().stop (false, false);
    auto err = session.audio->retry();
    bottom.refreshDevice();
    if (err.isNotEmpty())
        showAudioProblem();
}

void MainComponent::deviceMenu()
{
    auto* a = session.audio;
    if (a == nullptr) { openSettings (0); return; }
    juce::PopupMenu m;
    if (a->problem.isNotEmpty())
        m.addItem ("Try " + (a->preferredName().isNotEmpty() ? a->preferredName() : juce::String ("your device")) + " again", [this] { retryAudioDevice(); });
    if (a->hasControlPanel())
        m.addItem ("Driver control panel (buffer size)...", [this]
        {
            session.transport().stop (false, false);
            if (session.audio != nullptr) session.audio->showControlPanel();
            bottom.refreshDevice();
        });
    if (a->dropouts() > 0)
        m.addItem ("Reset the dropout count", [this] { if (session.audio != nullptr) session.audio->resetDropouts(); bottom.refreshDevice(); });
    m.addItem ("Audio settings...", [this] { openSettings (0); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&bottom.device));
}

void MainComponent::openSettings (int tab)
{
    if (settingsWindow != nullptr)
    {
        if (auto* tc = dynamic_cast<juce::TabbedComponent*> (settingsWindow->getContentComponent()))
            tc->setCurrentTabIndex (tab);
        settingsWindow->toFront (true);
        return;
    }
    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = "Settings";
    o.dialogBackgroundColour = Theme::panel;
    o.content.setOwned (Dialogs::createSettings (session, settings, tab));
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.componentToCentreAround = this;
    settingsWindow = o.launchAsync();
}
