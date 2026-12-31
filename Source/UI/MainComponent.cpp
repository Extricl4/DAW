#include "MainComponent.h"
#include "../Core/CrashReport.h"
#include "../Core/PluginGuard.h"
#include "Dialogs.h"
#include "Waveform.h"
#include "Core/AudioSetup.h"
#include "Core/Updater.h"
#include "PluginWindows.h"
#include "Core/HitFinder.h"
#include "Core/WavePeaks.h"
#include "Core/Headroom.h"

static constexpr int barH = 44, headerW = 340, browserW = 260, ctrlH = 360;

MainComponent::MainComponent (Session& s, juce::PropertiesFile& p) : session (s), settings (p)
{
    setLookAndFeel (&laf);
    juce::LookAndFeel::setDefaultLookAndFeel (&laf);
    setOpaque (true);
    tooltips.setOpaque (false);
    Theme::keepCornersClear (tooltips);         // its corners are round: what's behind them shows, not a white or black square
    setWantsKeyboardFocus (true);

    for (auto* c : std::initializer_list<juce::Component*> { &top, &bottom, &arrange, &headers, &browser, &mixer, &chain, &roll, &editor })
        addAndMakeVisible (c);
    headers.lanes = &arrange.lanes;

    showBrowser = settings.getBoolValue ("showBrowser", true);
    showBottom = true;                         // every start: the bottom panel is up, on the Mixer
    showTracks = settings.getBoolValue ("showTracks", true);
    bottomH = ctrlH;
    view.follow = settings.getBoolValue ("follow", true);

    // ---- top bar
    top.onFileMenu = [this] { fileMenu(); };
    top.onSettings = [this] { openSettings(); };
    top.onUndo = [this] { session.undo(); };
    top.onRedo = [this] { session.redo(); };
    top.onZoomIn = [this] { view.zoomAround (1.25, arrange.lanes.getWidth() * 0.5); };
    top.onZoomOut = [this] { view.zoomAround (0.8, arrange.lanes.getWidth() * 0.5); };
    top.onToggleTracks = [this] { showTracks = ! showTracks; settings.setValue ("showTracks", showTracks); resized(); };
    top.onToggleBrowser = [this] { showBrowser = ! showBrowser; settings.setValue ("showBrowser", showBrowser); resized(); };
    top.onToggleBottom = [this] { showBottom = ! showBottom; settings.setValue ("showBottom", showBottom); setBottomTab (bottomTab); };

    // ---- bottom bar
    bottom.onTab = [this] (int t) { showBottom = true; setBottomTab (t); };
    bottom.onPlay = [this] { togglePlay(); };
    bottom.onRecord = [this] { toggleRecord(); };
    bottom.onNoAudio = [this] { if (! startAudioIfNeeded()) openSettings (0); };

    // ---- arrangement
    arrange.lanes.onOpenClip = [this] (te::Clip& c) { openClip (c); };
    arrange.lanes.onPluginDropped = [this] (const juce::String& key, te::AudioTrack* t) { addPluginByKey (key, t); };
    arrange.lanes.onContextMenu = [this] (const juce::MouseEvent&, te::AudioTrack* t, te::Clip* c)
    {
        if (c != nullptr) clipMenu (*c);
        else              trackMenu (t);
    };

    headers.onMenu = [this] (const juce::MouseEvent&, te::AudioTrack* t) { trackMenu (t); };
    headers.onFolderMenu = [this] (te::AudioTrack& t) { view.selectTrack (&t); trackMenu (&t); };
    headers.onOpenChain = [this] (te::AudioTrack& t)
    {
        // the track's chain button: select it, open the Chain tab
        view.selectTrack (&t);
        chain.showSelectedTrack();
        showBottom = true;
        setBottomTab (1);
    };
    headers.onPluginDropped = [this] (const juce::String& key, te::AudioTrack* t) { addPluginByKey (key, t); };

    mixer.onMenu = [this] (te::AudioTrack& t) { trackMenu (&t); };
    mixer.onMixMap = [this] { toggleMixMap(); };
    mixer.isMixMapOpen = [this] { return mixMap != nullptr; };
    chain.onPluginDropped = [this] (const juce::String& key, te::AudioTrack* t, int index)
    {
        if (t == nullptr && chain.showsMaster()) addPluginByKey (key, nullptr, index, true);
        else                                     addPluginByKey (key, t, index);
    };
    chain.onAddPlugin = [this] { showBrowser = true; browser.showInstruments (false); resized(); };
    chain.onChooseInstrument = [this] (te::AudioTrack& t)
    {
        Pops::instruments (session.engine, t, session.instrumentOf (t), [this, id = t.itemID] (const juce::String& key)
        {
            if (auto* tr = trackById (id)) addPluginByKey (key, tr);
        });
    };
    Pop::host = this;
    Waveform::fullerWaves = settings.getBoolValue ("fullerWaves", true);
    Dialogs::applyInterfaceSize (settings);
    tooltips.setMillisecondsBeforeTipAppears (settings.getBoolValue ("tips", true) ? 600 : 3600000);
    session.onLookChanged = [this]
    {
        tooltips.setMillisecondsBeforeTipAppears (settings.getBoolValue ("tips", true) ? 600 : 3600000);
        arrange.lanes.restyleClips();
        editor.repaint();
        repaint();
    };
    // updates install by themselves; when one is in place, offer to restart into it
    Updater::events().addChangeListener (this);
    Updater::onRestartRequested = [safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->restartIntoUpdate(); };
    roll.onPopOut = [this] { openRollWindow (roll.getClip()); };

    browser.onAdd = [this] (const juce::String& key) { addPluginByKey (key, view.selected()); };
    browser.onScan = [this] { Dialogs::scanPlugins (session.engine, settings); };
    browser.setSettings (settings);

    roll.onOtherKey = [this] (const juce::KeyPress& k) { return keyPressed (k); };
    PluginWindow::songKeys = [this] (const juce::KeyPress& k) { return keyPressed (k); };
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
    setBottomTab (0);                          // (the Mixer)
    startTimerHz (2);
    songEnd.startTimerHz (30);
    juce::Desktop::getInstance().addGlobalMouseListener (&focusFollower);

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
    Updater::events().removeChangeListener (this);
    juce::Desktop::getInstance().removeGlobalMouseListener (&focusFollower);
    songEnd.stopTimer();
    Updater::onRestartRequested = nullptr;
    PluginWindow::songKeys = nullptr;
    juce::Desktop::getInstance().removeFocusChangeListener (this);
    view.removeChangeListener (this);
    session.onEditChanged = nullptr;
    session.onEditAboutToChange = nullptr;
    if (session.hits != nullptr) session.hits->onFound = nullptr;
    if (session.peaks != nullptr) session.peaks->onReady = nullptr;
    mixMap.reset();
    releaseEdit();
    closeAllRollWindows();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void MainComponent::releaseEdit()
{
    // Clips, tracks and plugins clean up after themselves through their project, so nothing may
    // still hold one when the project is deleted.
    setRollClip (nullptr);
    closeAllRollWindows();                          // their parts go with the project
    if (mixMap != nullptr) mixMap->content().releaseEdit();
    editor.setClip (nullptr);
    arrange.releaseEdit();
    headers.releaseEdit();
    mixer.releaseEdit();
    chain.releaseEdit();
    view.selectedClips.clear();
}

void MainComponent::checkEditors()
{
    if (checkingEditors) return;                    // (opening a window looks again: not from inside this)
    const juce::ScopedValueSetter<bool> busy (checkingEditors, true);
    auto& e = session.edit();
    // undo brings a part back as a new object: the roll takes the new one
    if (auto* c = roll.getClip(); c != nullptr && c->getTrack() == nullptr)
    {
        auto* back = dynamic_cast<te::MidiClip*> (te::findClipForID (e, c->itemID));
        if (back == nullptr)
        {
            rollLost = c->itemID;                   // deleted: remembered in case it comes back
            rollFollows = {};                       // and the roll picks a part of the selected track again
        }
        setRollClip (back);
    }
    else if (roll.getClip() == nullptr && rollLost.isValid())
    {
        if (auto* back = dynamic_cast<te::MidiClip*> (te::findClipForID (e, rollLost)))
            setRollClip (back);                     // it came back (undo)
        if (roll.getClip() != nullptr) rollLost = {};
    }
    for (size_t i = rollWins.size(); i-- > 0;)
        if (auto* c = rollWins[i].roll->getClip(); c != nullptr && c->getTrack() == nullptr)
        {
            if (auto* back = dynamic_cast<te::MidiClip*> (te::findClipForID (e, c->itemID)))
                rollWins[i].roll->setClip (back);
            else
            {
                // its part is gone: the window closes, and opens again where it was if undo brings the part back
                lostWins.push_back ({ c->itemID, rollWins[i].window->getWindowStateAsString() });
                if (lostWins.size() > 8) lostWins.erase (lostWins.begin());
                closeRollWindow (rollWins[i].roll.get());
            }
        }
    for (size_t i = lostWins.size(); i-- > 0;)
        if (auto* back = dynamic_cast<te::MidiClip*> (te::findClipForID (e, lostWins[i].part)))
        {
            const auto place = lostWins[i].place;
            lostWins.erase (lostWins.begin() + (std::ptrdiff_t) i);
            const auto n = rollWins.size();
            openRollWindow (back);
            if (rollWins.size() == n + 1 && place.isNotEmpty())
                rollWins.back().window->restoreWindowStateFromString (place);
            return;                                 // (one per look: the next on the next tick)
        }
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
    playFrom = {};                                  // numpad 0: the start of this project
    arrange.editChanged();
    headers.editChanged();
    mixer.editChanged();
    chain.editChanged();
    roll.editChanged();
    rollFollows = {};
    rollLost = {};
    lostWins.clear();
    editor.editChanged();
    mixMapState = {};                               // (another project: its own folders and tracks)
    if (mixMap != nullptr) mixMap->content().editChanged();
    view.selectTrack (session.tracks().getFirst());
    CrashReport::reinstall();               // (the project's plugins just loaded: one may have swapped the crash handler)
    session.edit().setCountInMode ((te::Edit::CountIn) juce::jlimit (0, 2, settings.getIntValue ("countIn", 1)));   // Settings > Recording
    top.refresh();
    bottom.refresh();
    timerCallback();
}

void MainComponent::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (source == &Updater::events())
    {
        offerUpdateRestart();
        return;
    }
    // the audio editor follows the selection when exactly one audio clip is selected
    auto sel = view.selectedClipList();
    if (sel.size() == 1)
        if (auto* w = dynamic_cast<te::WaveAudioClip*> (sel[0]))
            editor.setClip (w);
    // the bottom piano roll follows the selected instrument track: the part a selected clip is, else the one under
    // the playhead, else its first part (the windows keep theirs)
    checkEditors();                                 // (first: a part that undo brought back goes back into the roll)
    if (view.selectedTrack.isValid() && (view.selectedTrack != rollFollows || (roll.getClip() == nullptr && ! rollLost.isValid())))
    {
        rollFollows = view.selectedTrack;
        if (auto* t = view.selected(); t != nullptr && Session::kindOf (*t) == TrackKind::instrument)
        {
            te::MidiClip* pick = nullptr;
            for (auto* c : sel)
                if (auto* m = dynamic_cast<te::MidiClip*> (c); m != nullptr && m->getTrack() == t) { pick = m; break; }
            const auto at = session.transport().getPosition();
            if (pick == nullptr)
                for (auto* c : t->getClips())
                    if (auto* m = dynamic_cast<te::MidiClip*> (c); m != nullptr && m->getEditTimeRange().containsInclusive (at)) { pick = m; break; }
            if (pick == nullptr)
                for (auto* c : t->getClips())
                    if (auto* m = dynamic_cast<te::MidiClip*> (c)) { pick = m; break; }
            if (pick != nullptr && pick != roll.getClip())
                setRollClip (pick);
        }
    }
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
    // Only when the keyboard is in this window with nobody in it holding it. A plugin's own screen, its menus and
    // its file dialogs aren't the app's: when one of those has the keyboard the app sees "nobody has it" as well,
    // and taking it then took it away from the plugin. Its menus closed as they opened (preset lists), and the main
    // window became the active one behind the plugin's, so the plugin's file dialogs opened under its own window.
    if (auto* peer = getPeer(); peer == nullptr || ! peer->isFocused())
        return;
    auto* focused = juce::Component::getCurrentlyFocusedComponent();
    if ((focused == nullptr || focused == getTopLevelComponent()) && isShowing())
        grabKeyboardFocus();
}

void MainComponent::FocusFollower::mouseDown (const juce::MouseEvent& e)
{
    auto* c = e.eventComponent;
    if (c == nullptr) return;
    PianoRoll* r = nullptr;
    for (auto* p = c; p != nullptr && r == nullptr; p = p->getParentComponent())
        r = dynamic_cast<PianoRoll*> (p);
    juce::Component::SafePointer<juce::Component> target;
    if (r != nullptr)
        target = r;                                       // the bottom roll or the one in its own window
    else if (c == &mc || mc.isParentOf (c))
    {
        for (auto* p = c; p != nullptr && p != &mc; p = p->getParentComponent())
            if (p->getWantsKeyboardFocus() && dynamic_cast<juce::Button*> (p) == nullptr && dynamic_cast<juce::Slider*> (p) == nullptr)
                return;                                   // it takes the keyboard itself (a text box, a list)
        target = &mc;
    }
    else
        return;                                           // another window (a plugin's): it looks after itself
    juce::MessageManager::callAsync ([target]
    {
        if (target == nullptr || ! target->isShowing()) return;
        if (auto* f = juce::Component::getCurrentlyFocusedComponent(); f != nullptr && dynamic_cast<juce::TextEditor*> (f) != nullptr)
            return;                                       // typing a name, say: leave it be
        target->grabKeyboardFocus();
    });
}

// A plugin put out broken numbers and its track's sound was cut for it (Headroom.h): say which track, once a minute at most.
void MainComponent::checkBrokenSound()
{
    if (! session.hasEdit()) return;
    auto look = [this] (te::PluginList& list, const juce::String& key, const juce::String& name)
    {
        for (auto* p : list.getPlugins())
            if (auto* h = dynamic_cast<HeadroomPlugin*> (p))
                if (h->brokenBlocks.exchange (0, std::memory_order_relaxed) > 0)
                {
                    const auto now = juce::Time::getMillisecondCounter();
                    auto& told = brokenTold[key];
                    if (told != 0 && now - told < 60000) return;
                    told = juce::jmax (1u, now);
                    Theme::notify ("Broken sound cut off", "A plugin on " + name + " sent out broken audio, so it was silenced.", this);
                    return;
                }
    };
    for (auto* t : session.tracks())
        look (t->pluginList, t->itemID.toString(), t->getName());
    look (session.edit().getMasterPluginList(), "master", "the master");
}

void MainComponent::SongEnd::timerCallback()
{
    if (! mc.session.hasEdit()) return;
    auto& tc = mc.session.transport();
    const auto end = mc.view.endTime();
    // a playhead drag whose mouse-up never arrived (a box popped up mid-drag, a window closed under it) would
    // leave the transport scrubbing for good: with no mouse button down there's no drag
    if (tc.isUserDragging() && ! juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown())
        tc.setUserDragging (false);
    // a loop that ends at the song's end goes round by itself; but a playhead already past the loop (a tempo change
    // pulled the end in under it, say) never comes back to it: that one is stopped like any other
    const auto loop = tc.getLoopRange();
    const bool loopsBeforeEnd = tc.looping && loop.getEnd() <= end && loop.getLength() > te::TimeDuration()
                             && tc.getPosition() <= loop.getEnd() + te::TimeDuration::fromSeconds (0.25);
    if (tc.getPosition() >= end && ! (loopsBeforeEnd && tc.isPlaying()))
    {
        if (tc.isPlaying() || tc.isRecording())
        {
            tc.stop (false, false);
            trimTicks = 15;
            mc.bottom.refresh();
        }
        if (tc.getPosition() > end && ! tc.isUserDragging())
            mc.session.setPlayhead (end);
    }
    if (trimTicks > 0)
    {
        // the take may have run a moment past the end before it stopped: cut it at the end (part of the take's undo step)
        --trimTicks;
        for (auto* t : mc.session.tracks())
            for (auto* c : t->getClips())
            {
                auto r = c->getEditTimeRange();
                if (r.getStart() < end && r.getEnd() > end)
                    c->setEnd (end, true);
            }
    }
    // light when nothing moves: a few times a second; quick while playing, recording, cutting a take or holding the playhead
    const bool busy = tc.isPlaying() || tc.isRecording() || trimTicks > 0;
    const int want = busy ? 30 : 4;
    if (getTimerInterval() != 1000 / want)
        startTimerHz (want);
}

void MainComponent::timerCallback()
{
    checkEditors();
    checkBrokenSound();

    // dropouts during a take: say so when it ends (the take may have clicks in it)
    const bool rec = session.transport().isRecording();
    if (rec && ! wasRecording)
        takeStarted();
    if (session.audio != nullptr)
    {
        if (! rec && wasRecording && dropoutsAtRecordStart >= 0)
            if (auto n = session.audio->dropouts() - dropoutsAtRecordStart; n > 0)
                Theme::notify ("Dropouts while recording", juce::String (n) + (n == 1 ? " dropout" : " dropouts")
                               + " happened during that take, so it may have clicks or gaps.\n"
                                 "A larger buffer size (Settings > Audio) prevents them.", this);
    }
    // the new recordings get their take numbers ("Left guitar: 32"): they arrive just after the stop, so look for a moment
    if (! rec && wasRecording)
        nameTakesUntil = juce::Time::getMillisecondCounter() + 2000;
    if (nameTakesUntil != 0)
    {
        session.nameTakes (clipsBeforeTake);
        // Settings > Recording: only the last loop take is kept (after the naming, which counts the passes; in this
        // same moment after the stop, because that's when the new recordings arrive)
        if (! settings.getBoolValue ("keepTakes", true))
            for (auto* t : session.tracks())
                for (auto* c : t->getClips())
                    if (auto* w = dynamic_cast<te::WaveAudioClip*> (c); w != nullptr && clipsBeforeTake.count (c->itemID) == 0 && w->hasAnyTakes())
                    {
                        w->setCurrentTake (w->getNumTakes (false) - 1);
                        w->deleteAllUnusedTakes (false);
                    }
        if (juce::Time::getMillisecondCounter() > nameTakesUntil) nameTakesUntil = 0;
    }
    wasRecording = rec;

    // Play was pressed a moment ago: if no sound is flowing, stop and say why (instead of silently doing nothing)
    if (checkSoundAt != 0 && juce::Time::getMillisecondCounter() >= checkSoundAt)
    {
        checkSoundAt = 0;
        if (session.transport().isPlaying() && session.audio != nullptr && ! session.audio->running())
        {
            session.transport().stop (false, false);
            bottom.refresh();
            showNoSound();
        }
    }

    // back in the window (closed Cubase?): if your interface couldn't be opened, quietly try it again
    if (auto* top = getTopLevelComponent())
    {
        auto* peer = top->getPeer();
        const bool active = (peer != nullptr && peer->isFocused()) || juce::Process::isForegroundProcess();
        const auto now = juce::Time::getMillisecondCounter();
        if (active && ! wasActive && session.audio != nullptr && session.audio->problem.isNotEmpty()
            && ! session.transport().isRecording() && now - lastAutoRetry > 10000)
        {
            lastAutoRetry = now;
            session.audio->retry();
            bottom.repaint();
        }
        wasActive = active;
    }

    view.follow = settings.getBoolValue ("follow", true);
    if (settings.getBoolValue ("autoUpdate", true) && Updater::thisBuild() > 0)
    {
        // left open for days: look for a new version every four hours
        const auto now = juce::Time::getMillisecondCounter();
        if (lastUpdateLook == 0) lastUpdateLook = now;
        if (now - lastUpdateLook > 4u * 3600u * 1000u)
        {
            lastUpdateLook = now;
            Updater::start (false);
        }
    }
    for (auto& w : rollWins)
    {
        // each piano roll window's title: the track (and part) it shows
        auto* c = w.roll->getClip();
        auto name = c != nullptr && c->getTrack() != nullptr ? c->getTrack()->getName() : juce::String ("no part");
        auto title = juce::String::fromUTF8 ("Piano roll \xc2\xb7 ") + name + "  -  " + APP_NAME;
        if (w.window->getName() != title) w.window->setName (title);
    }

    if (setTitle)
        setTitle (session.getTitle() + (session.hasUnsavedChanges() ? " *" : "") + "  -  " + APP_NAME
                  + (session.pluginsOff ? "  (plugins off: safe start)" : ""));
    top.setPanels (showTracks, showBottom, showBrowser);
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
    if (showBottom)
    {
        // .ctrl: a dark line on top of the controls panel
        g.setColour (Theme::edge);
        g.fillRect (splitter.getX(), splitter.getBottom() - 1, splitter.getWidth(), 1);
        g.setColour (Theme::panel);
        g.fillRect (splitter.getX(), getHeight() - barH - 4, splitter.getWidth(), 4);     // .ctrl's 4 px at the bottom
    }
}

void MainComponent::resized()
{
    // the design's layout: top bar, then [tracks | arrangement] over the controls panel, the browser down the right, the bottom bar
    auto r = getLocalBounds();
    top.setBounds (r.removeFromTop (barH));
    bottom.setBounds (r.removeFromBottom (barH));
    bottom.setTab (showBottom ? bottomTab : -1);

    browser.setVisible (showBrowser);
    if (showBrowser)
        browser.setBounds (r.removeFromRight (browserW));

    for (int i = 0; i < 4; ++i)
        bottomPanel (i)->setVisible (false);
    splitter = {};
    if (showBottom)
    {
        auto h = juce::jlimit (160, juce::jmax (160, r.getHeight() - 120), bottomH);
        auto panel = r.removeFromBottom (h);
        splitter = panel.removeFromTop (1).withTrimmedTop (-3).withHeight (4);
        auto* shown = bottomPanel (bottomTab);
        if (shown != nullptr)
        {
            shown->setBounds (panel.withTrimmedBottom (4));
            shown->setVisible (true);
        }
    }

    headers.setVisible (showTracks);
    if (showTracks)
        headers.setBounds (r.removeFromLeft (headerW));
    arrange.setBounds (r);
    top.setPanels (showTracks, showBottom, showBrowser);
    repaint();
}

void MainComponent::mouseMove (const juce::MouseEvent&) {}
void MainComponent::mouseDrag (const juce::MouseEvent&) {}

void MainComponent::mouseDown (const juce::MouseEvent&)
{
    grabKeyboardFocus();
}

void MainComponent::goToBeat (double beat)
{
    session.setPlayhead (view.clampedTime (beat));
    const auto x = view.beatToX (view.toBeat (session.transport().getPosition()));
    if (x < 0 || x > arrange.lanes.getWidth() - 20)
        arrange.scrollToPlayhead();
}

void MainComponent::togglePlay()
{
    auto& tc = session.transport();
    if (tc.isPlaying())
    {
        tc.stop (false, false);
        checkSoundAt = 0;
    }
    else
    {
        if (! startAudioIfNeeded() && session.engine.getDeviceManager().deviceManager.getCurrentAudioDevice() == nullptr)
        {
            showNoSound();                           // nothing to play through at all
            return;
        }
        playFrom = tc.getPosition();                 // numpad 0 comes back here
        tc.play (false);
        checkSoundAt = juce::Time::getMillisecondCounter() + 1600;
    }
    bottom.refresh();
}

bool MainComponent::startAudioIfNeeded()
{
    if (session.audio == nullptr || session.audio->running())
        return true;
    auto& adm = session.engine.getDeviceManager().deviceManager;
    if (session.audio->problem.isNotEmpty())
        session.audio->retry();                      // your interface wasn't free at start-up: it may be now
    else if (adm.getCurrentAudioDevice() == nullptr || ! adm.getCurrentAudioDevice()->isPlaying())
        adm.restartLastAudioDevice();
    auto* dev = adm.getCurrentAudioDevice();
    return dev != nullptr && dev->isPlaying();
}

void MainComponent::offerUpdateRestart()
{
    auto st = Updater::status();
    const bool installed = st.state == Updater::State::installed, blocked = st.state == Updater::State::cantInstall;
    if ((! installed && ! blocked) || st.build == updatePrompted)
        return;
    if (blocked && settings.getIntValue ("updateNoticeBuild", -1) == st.build)
        return;                                       // told about this one already (it stays on the Updates page)
    // not in the middle of something: playing, a take, a dialog
    if (session.transport().isPlaying() || session.transport().isRecording() || Dialogs::isDialogOpen()
        || juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
    {
        juce::Timer::callAfterDelay (3000, [safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->offerUpdateRestart(); });
        return;
    }
    updatePrompted = st.build;
    if (blocked)
    {
        settings.setValue ("updateNoticeBuild", st.build);
        // a new version is out but can't be put in place here (a folder Windows protects, say): say so once
        auto o = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::InfoIcon)
                                          .withTitle ("A new version is out")
                                          .withMessage ("Build " + juce::String (st.build) + " of " + APP_NAME + " is ready, but it couldn't be installed by itself:\n"
                                                        + st.message + "\n\nDownload it from its page and unzip it over this one.")
                                          .withButton ("Open the download page")
                                          .withButton ("Later")
                                          .withAssociatedComponent (this);
        juce::AlertWindow::showAsync (o, [url = st.pageUrl] (int r)
        {
            if (r == 1) juce::URL (url.isNotEmpty() ? url : "https://github.com/Extricl4/DAW/releases/latest").launchInDefaultBrowser();
        });
        return;
    }
    auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::InfoIcon)
                                         .withTitle ("Update installed")
                                         .withMessage ("Build " + juce::String (st.build) + " of " + APP_NAME + " is installed.\n\n"
                                                       "Restart now to use it (you'll be asked to save first), or keep working: it starts the next time you open the app.")
                                         .withButton ("Restart now")
                                         .withButton ("Later")
                                         .withAssociatedComponent (this);
    juce::AlertWindow::showAsync (opts, [safe = juce::Component::SafePointer<MainComponent> (this)] (int r)
    {
        if (safe != nullptr && r == 1)
            safe->restartIntoUpdate();
    });
}

void MainComponent::restartIntoUpdate()
{
    if (session.transport().isRecording())
        return;
    whenSafeToDiscard ([]
    {
        Updater::restartWhenClosed = true;          // the app restarts into the new version as it closes
        juce::JUCEApplication::quit();
    });
}

void MainComponent::showNoSound()
{
    if (noSoundShown)
        return;
    noSoundShown = true;
    juce::String msg;
    auto name = session.audio != nullptr ? session.audio->deviceName() : juce::String();
    if (name.isEmpty())
        msg = "No audio device is open, so nothing can play.";
    else
        msg = name + " is selected, but it isn't sending or receiving any sound.\n\n"
              "Another program (like Cubase) may be using it, or it may be set to a sample rate or buffer size it can't run at.";
    if (session.audio != nullptr && session.audio->problem.isNotEmpty())
        msg << "\n\n" << session.audio->problem;
    msg << (name.isEmpty() ? "\n\nPick your interface in Settings > Audio."
                           : "\n\nPick your interface in Settings > Audio, or close the other program and click Try again.");
    auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon)
                                         .withTitle ("No sound")
                                         .withMessage (msg)
                                         .withButton ("Audio settings")
                                         .withButton ("Try again")
                                         .withButton ("Close")
                                         .withAssociatedComponent (this);
    juce::AlertWindow::showAsync (opts, [safe = juce::Component::SafePointer<MainComponent> (this)] (int result)
    {
        if (safe == nullptr) return;
        safe->noSoundShown = false;
        if (result == 1)
            safe->openSettings (0);
        else if (result == 2)
        {
            auto& adm = safe->session.engine.getDeviceManager().deviceManager;
            if (safe->session.audio != nullptr && safe->session.audio->problem.isNotEmpty())
                safe->session.audio->retry();
            else
            {
                adm.closeAudioDevice();
                adm.restartLastAudioDevice();
            }
            safe->bottom.repaint();
        }
    });
}

// A take begins: what was there before it is noted (the new recordings are told apart by it when the take ends), and
// how many dropouts there had been. Noted the moment Record is pressed, so even a very short take is seen.
void MainComponent::takeStarted()
{
    clipsBeforeTake.clear();
    for (auto* t : session.tracks()) for (auto* c : t->getClips()) clipsBeforeTake.insert (c->itemID);
    dropoutsAtRecordStart = session.audio != nullptr ? session.audio->dropouts() : -1;
    wasRecording = true;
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
    startAudioIfNeeded();
    if (session.engine.getDeviceManager().deviceManager.getCurrentAudioDevice() == nullptr)
        problem = "No audio device is open. Choose one in Settings > Audio.";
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
    playFrom = tc.getPosition();
    tc.record (false);
    if (tc.isRecording() && ! wasRecording)
        takeStarted();
    bottom.refresh();
}

te::AudioTrack* MainComponent::newTrack (TrackKind kind)
{
    auto* sel = view.selected();
    session.mark ("Add track");
    // after the selected track (a folder: after the tracks in it, unless the new one goes in it)
    auto* folder = sel == nullptr ? nullptr : Session::kindOf (*sel) == TrackKind::folder ? sel : session.folderOf (*sel);
    te::AudioTrack* after = sel;
    if (folder != nullptr)
        for (auto* c : session.tracksIn (*folder)) after = c;
    if (kind == TrackKind::folder && folder != nullptr) after = session.tracksIn (*folder).isEmpty() ? folder : after;
    auto idx = after != nullptr ? session.tracks().indexOf (after) + 1 : -1;
    auto* t = session.addTrack (kind, idx);
    if (t != nullptr && folder != nullptr && kind != TrackKind::folder)
        session.putInFolder (*t, *folder, false);         // a track added with a folder's track selected joins that folder
    view.selectTrack (t);
    return t;
}

void MainComponent::openClip (te::Clip& c)
{
    if (auto* m = dynamic_cast<te::MidiClip*> (&c))
    {
        setRollClip (m);
        for (auto& w : rollWins)
            if (w.roll->getClip() == m) { w.window->toFront (true); return; }      // it has a window: that comes forward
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

namespace
{
    // The piano roll's own window: a real window with Windows' own title bar, so it can be dragged anywhere
    // (another screen too), resized, maximised and shown on the taskbar. Closing it puts the roll back.
    struct RollWindow : public juce::DocumentWindow
    {
        RollWindow (PianoRoll& r, std::function<void()> back, juce::PropertiesFile& p)
            : juce::DocumentWindow ("Piano roll", Theme::panel, juce::DocumentWindow::allButtons), onClose (std::move (back)), props (p)
        {
            setUsingNativeTitleBar (true);
            setIcon (Theme::appIcon());
            setContentNonOwned (&r, false);
            setResizable (true, false);
            setResizeLimits (640, 360, 16000, 16000);
            tips = std::make_unique<juce::TooltipWindow> (this, 600);     // its buttons' tips (the main window's don't reach here)
            tips->setOpaque (false);
            Theme::keepCornersClear (*tips);
        }
        ~RollWindow() override
        {
            props.setValue ("rollWindow", getWindowStateAsString());     // where it was, and if it filled the screen
            tips.reset();
            setContentNonOwned (nullptr, false);
        }
        std::unique_ptr<juce::TooltipWindow> tips;
        void closeButtonPressed() override { juce::MessageManager::callAsync ([f = onClose] { f(); }); }
        // this window in front: its roll is the active area (keys 1, 2, 3 pick the roll's tools, Space plays...)
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (auto* r = dynamic_cast<PianoRoll*> (getContentComponent()); r != nullptr && ! r->hasKeyboardFocus (true))
                return r->keyPressed (k);                 // (with the keyboard, the roll has already seen the key)
            return juce::DocumentWindow::keyPressed (k);
        }
        void activeWindowStatusChanged() override
        {
            juce::DocumentWindow::activeWindowStatusChanged();
            if (isActiveWindow())
                if (auto* r = getContentComponent(); r != nullptr && r->isShowing() && ! r->hasKeyboardFocus (true))
                    r->grabKeyboardFocus();
        }
        std::function<void()> onClose;
        juce::PropertiesFile& props;
    };

}

void MainComponent::setRollClip (te::MidiClip* c)
{
    roll.setClip (c);
}

void MainComponent::openRollWindow (te::MidiClip* c)
{
    // a part that was just deleted (or undone away): its new copy if there is one, else no window
    if (c != nullptr && c->getTrack() == nullptr)
    {
        c = dynamic_cast<te::MidiClip*> (te::findClipForID (session.edit(), c->itemID));
        if (c == nullptr)
            return;
    }
    for (auto& w : rollWins)
        if (c != nullptr && w.roll->getClip() == c) { w.window->toFront (true); return; }   // already open: in front
    // a bigger piano roll in a window of its own, for this part; it stays on it (and on top of the main window)
    RollWin rw;
    rw.roll = std::make_unique<PianoRoll> (view);
    auto* r = rw.roll.get();
    r->setBig (true);
    r->setClip (c);
    juce::Component::SafePointer<MainComponent> safe (this);
    r->onPopOut = [safe, r] { juce::MessageManager::callAsync ([safe, r] { if (safe != nullptr) safe->closeRollWindow (r); }); };
    r->onOtherKey = [this] (const juce::KeyPress& k) { return keyPressed (k); };
    auto* w = new RollWindow (*r, [safe, r] { if (safe != nullptr) safe->closeRollWindow (r); }, settings);
    rw.window.reset (w);
    const int n = (int) rollWins.size();
    auto saved = settings.getValue ("rollWindow");
    if (saved.isEmpty() || ! w->restoreWindowStateFromString (saved))
        w->centreWithSize (juce::jmin (1280, juce::jmax (640, getWidth() - 40)), juce::jmin (760, juce::jmax (360, getHeight() - 40)));
    if (n > 0 && ! w->isFullScreen())
        w->setTopLeftPosition (w->getPosition() + juce::Point<int> (32 * n, 32 * n));    // the next one a little further down
    rollWins.push_back (std::move (rw));
    w->setAlwaysOnTop (true);                       // it stays in sight when you click in the main window
    w->setVisible (true);
    w->toFront (true);
    r->fitToView();                                 // the part fills the window
    timerCallback();                                // its title (this may close a window: nothing of it is used after)
}

void MainComponent::closeRollWindow (PianoRoll* r)
{
    for (size_t i = 0; i < rollWins.size(); ++i)
        if (rollWins[i].roll.get() == r)
        {
            auto gone = std::move (rollWins[i]);
            rollWins.erase (rollWins.begin() + (std::ptrdiff_t) i);
            gone.window.reset();                    // the window lets go of the roll first
            gone.roll.reset();
            return;
        }
}

void MainComponent::toggleMixMap()
{
    if (mixMap != nullptr)
    {
        mixMap.reset();
        mixer.repaint();
        return;
    }
    mixMap = std::make_unique<MixMap::Window> (view, mixMapState, settings);
    juce::Component::SafePointer<MainComponent> safe (this);
    mixMap->content().onPlay = [safe] { if (safe != nullptr) safe->togglePlay(); };
    mixMap->onClose = [safe] { if (safe != nullptr && safe->mixMap != nullptr) safe->toggleMixMap(); };
    mixMap->onKey = [this] (const juce::KeyPress& k) { return keyPressed (k); };
    mixMap->setVisible (true);
    mixMap->toFront (true);
    mixer.repaint();
}

void MainComponent::addPluginByKey (const juce::String& key, te::AudioTrack* target, int index, bool toMaster)
{
    const bool builtIn = Browser::isBuiltIn (key);           // only the tests add these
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
    {
        Theme::notify ("Couldn't load it", "It's no longer in the plugin list. Settings > Plugins > Scan now updates the list.", this);
        return;
    }
    toMaster = toMaster && ! instrument && ! builtIn;

    // a folder holds tracks, not plugins: an instrument gets a new track in the folder; an effect goes nowhere
    if (! toMaster && target != nullptr && Session::kindOf (*target) == TrackKind::folder && ! instrument)
        return;

    session.mark (instrument ? "Instrument" : "Add effect");
    te::AudioTrack* made = nullptr;                          // a track made for this plugin (taken away again if it fails)
    if (! toMaster)
    {
        const auto newName = instrument ? (builtIn ? juce::String ("Synth") : desc.name) : juce::String();
        if (target != nullptr && Session::kindOf (*target) == TrackKind::folder)
        {
            auto* folder = target;
            target = made = session.addTrack (TrackKind::instrument, session.tracks().indexOf (folder) + session.tracksIn (*folder).size() + 1, newName);
            if (target != nullptr) session.putInFolder (*target, *folder, false);
        }
        // an instrument goes on the selected instrument track (replacing what's there) or on a new one named after it
        if (target == nullptr || (instrument && Session::kindOf (*target) != TrackKind::instrument))
            target = made = session.addTrack (instrument ? TrackKind::instrument : TrackKind::audio, -1, newName);
        if (target == nullptr) return;
        if (index >= 0 && ! instrument && session.instrumentOf (*target) != nullptr)
            ++index;                                         // the chain counts only effects; the track's list starts with its instrument
    }

    juce::String oldName;                                    // the instrument it replaces
    if (instrument && target != nullptr)
        if (auto* old = session.instrumentOf (*target)) oldName = old->getName();

    // loaded with the crash report and the freeze guard watching (and the crash handler put back afterwards:
    // a plugin can swap it for its own as it loads)
    te::Plugin::Ptr pl;
    {
        CrashReport::Doing doing ("Loading " + (builtIn ? id : desc.name + " (" + desc.manufacturerName + ", " + desc.pluginFormatName + ")")
                                  + (toMaster ? " on the master" : ""));
        std::optional<PluginGuard::Loading> guard;
        if (! builtIn) guard.emplace (desc);
        pl = toMaster ? session.addMasterPlugin (desc, index)
           : builtIn  ? session.addBuiltIn (*target, id, instrument ? -1 : index)
                      : session.addPlugin (*target, desc, instrument ? -1 : index);
    }
    CrashReport::reinstall();

    // a VST3 that won't load (missing, broken, or plugins are off): it isn't added, and that's said instead of nothing
    if (pl == nullptr || Session::didNotStart (pl.get()))
    {
        if (made != nullptr) session.deleteTrack (*made);    // no empty track left behind
        if (! builtIn)
            Theme::notify ("Couldn't load " + desc.name,
                session.pluginsOff ? juce::String ("Plugins are switched off for this session (safe start). Restart ") + APP_NAME + " to load them."
                                   : juce::String ("The plugin didn't start. It may have been moved, uninstalled or be damaged.\n"
                                                   "Settings > Plugins > Scan now updates the list."), this);
        return;
    }

    if (! toMaster && target != nullptr)
    {
        // a track still called "Instrument 2" (or after its old instrument) takes the new instrument's name
        auto name = target->getName();
        if (instrument && ! builtIn && made == nullptr
            && ((name.startsWith ("Instrument ") && name.length() > 11 && name.substring (11).containsOnly ("0123456789")) || (oldName.isNotEmpty() && oldName == name)))
            target->setName (desc.name);
        view.selectTrack (target);
    }
    // the design: it shows up in the chain; a new instrument also opens (to pick its sound: a Kontakt library, a kit)
    showBottom = true;
    setBottomTab (1);
    if (instrument)
        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (pl.get()))
            ext->showWindowExplicitly();
}

void MainComponent::deleteSelectedClips()
{
    auto list = view.selectedClipList();
    if (list.isEmpty()) return;
    session.mark ("Delete clips");
    for (auto* c : list)
    {
        if (roll.getClip() == c) setRollClip (nullptr);
        if (editor.getClip() == c) editor.setClip (nullptr);
        c->removeFromParent();
    }
    view.selectedClips.clear();
    view.changed();
}

// copies that would land past the song's end: cut at the end, or left out when they'd start after it
static void keepInsideSong (juce::Array<te::Clip*>& clips, te::TimePosition end)
{
    for (int i = clips.size(); --i >= 0;)
    {
        auto* c = clips.getUnchecked (i);
        auto r = c->getEditTimeRange();
        if (r.getStart() >= end)       { c->removeFromParent(); clips.remove (i); }
        else if (r.getEnd() > end)     c->setEnd (end, true);
    }
}

void MainComponent::duplicateSelectedClips()
{
    auto list = view.selectedClipList();
    if (list.isEmpty()) return;
    session.mark ("Duplicate clips");
    te::TimePosition a = list[0]->getEditTimeRange().getStart(), b = a;
    for (auto* c : list) { a = juce::jmin (a, c->getEditTimeRange().getStart()); b = juce::jmax (b, c->getEditTimeRange().getEnd()); }
    if (b >= view.endTime()) return;                         // no room after it
    juce::Array<te::Clip*> made;
    for (auto* c : list)
        if (auto copy = te::duplicateClip (*c))
        {
            copy->setStart (c->getEditTimeRange().getStart() + (b - a), false, true);   // right after the selection
            made.add (copy.get());
        }
    keepInsideSong (made, view.endTime());
    std::set<te::EditItemID> sel;
    for (auto* c : made) sel.insert (c->itemID);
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
    keepInsideSong (made, view.endTime());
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
        session.setPlayhead (view.clampedTime (target));
        return;
    }
    double first = 1e18, last = 0.0;
    for (auto* c : list)
    {
        first = juce::jmin (first, c->getStartBeat().inBeats());
        last = juce::jmax (last, c->getEndBeat().inBeats());
    }
    auto stepLen = byBar ? view.barLength (first) : (view.grid > 0 ? view.grid : view.barLength (first));
    auto delta = direction * stepLen;
    if (first + delta < 0) delta = -first;                       // never before the start of the song
    if (delta > 0.0) delta = juce::jmax (0.0, juce::jmin (delta, view.endBeat() - last));    // ... nor past its end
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
    if (Dialogs::isDialogOpen())
        return false;                 // the settings or export dialog is open: it gets the keys, not the song

    // Ctrl+Shift+M: the Mix Map (afterwards: the key may have come from the map's own window)
    if (cmd && mods.isShiftDown() && code == 'M')
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->toggleMixMap(); });
        return true;
    }

    // markers: numpad 1-9 jumps to marker 1-9, Ctrl + left / right to the one before / after the playhead
    {
        static const int pads[] = { juce::KeyPress::numberPad1, juce::KeyPress::numberPad2, juce::KeyPress::numberPad3,
                                    juce::KeyPress::numberPad4, juce::KeyPress::numberPad5, juce::KeyPress::numberPad6,
                                    juce::KeyPress::numberPad7, juce::KeyPress::numberPad8, juce::KeyPress::numberPad9 };
        for (int i = 0; i < 9; ++i)
            if (k.getKeyCode() == pads[i] && ! cmd)
            {
                auto list = session.markers();
                if (i < (int) list.size()) goToBeat (list[(size_t) i].beat);
                return true;
            }
        if (cmd && (k.isKeyCode (juce::KeyPress::leftKey) || k.isKeyCode (juce::KeyPress::rightKey)))
        {
            const double now = view.toBeat (session.transport().getPosition());
            const bool right = k.isKeyCode (juce::KeyPress::rightKey);
            double to = right ? -1.0 : 0.0;                      // before the first marker: bar 1
            bool found = false;
            for (auto& m : session.markers())
            {
                if (right && m.beat > now + 1.0e-6)  { to = m.beat; found = true; break; }
                if (! right && m.beat < now - 1.0e-6) { to = m.beat; found = true; }
            }
            if (found || ! right) goToBeat (to);
            return true;
        }
        if (cmd && code == 'M')
        {
            session.addMarker (view.toBeat (session.transport().getPosition()));   // a marker at the playhead
            return true;
        }
    }

    if (cmd)
    {
        if (code == 'Z' && mods.isShiftDown()) { session.redo(); return true; }
        if (code == 'Z') { session.undo(); return true; }
        if (code == 'Y') { session.redo(); return true; }
        if (code == 'S' && mods.isShiftDown()) { saveProjectAs(); return true; }
        if (code == 'S') { saveProject(); return true; }
        if (code == 'O') { openProject(); return true; }
        if (code == 'N') { whenSafeToDiscard ([this] { session.newProject(); }); return true; }
        // with the mouse over the piano roll, copy and paste are about its notes (pasted where the mouse is)
        if ((code == 'C' || code == 'X' || code == 'V' || code == 'D') && ! mods.isShiftDown() && roll.isShowing()
            && roll.getClip() != nullptr && roll.isMouseOver (true))
            return roll.keyPressed (k);
        if (code == 'D') { duplicateSelectedClips(); return true; }
        if (code == 'A') { selectAllClips(); return true; }
        if (code == 'C') { copyClips (false); return true; }
        if (code == 'X') { copyClips (true); return true; }
        if (code == 'V') { pasteClips(); return true; }
        if (code == 'E') { Dialogs::showExport (session, this); return true; }
        if (code == ',') { openSettings(); return true; }
        return false;
    }

    if (k == juce::KeyPress::spaceKey)  { togglePlay(); return true; }
    if ((k.getKeyCode() == juce::KeyPress::numberPad0 || k.getKeyCode() == juce::KeyPress::insertKey) && ! mods.isAnyModifierKeyDown())
    {
        // numpad 0 (Insert when Num Lock is off): back to where playback started; twice quickly: back to bar 1
        auto& tc = session.transport();
        const auto now = juce::Time::getMillisecondCounter();
        const bool twice = now - lastReturnKey < 450;
        lastReturnKey = twice ? 0 : now;
        if (tc.isPlaying() || tc.isRecording())
            tc.stop (false, false);
        session.setPlayhead (twice ? te::TimePosition() : juce::jmin (playFrom, view.endTime()));
        const auto x = view.beatToX (view.toBeat (tc.getPosition()));
        if (x < 0 || x > arrange.lanes.getWidth() - 20)
            arrange.scrollToPlayhead();
        bottom.refresh();
        return true;
    }
    if (k.isKeyCode (juce::KeyPress::leftKey) || k.isKeyCode (juce::KeyPress::rightKey)) { nudge (k.isKeyCode (juce::KeyPress::rightKey) ? 1 : -1, mods.isShiftDown()); return true; }
    if (k.isKeyCode (juce::KeyPress::upKey) || k.isKeyCode (juce::KeyPress::downKey))
    {
        auto list = session.tracks();
        list.removeIf ([this] (te::AudioTrack* t) { return view.isFoldedAway (*t); });     // (folded away: skipped)
        auto i = list.indexOf (view.selected()) + (k.isKeyCode (juce::KeyPress::downKey) ? 1 : -1);
        if (! list.isEmpty())
            if (auto* t = list[juce::jlimit (0, list.size() - 1, i)]) view.selectTrack (t);
        return true;
    }
    if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) { deleteSelectedClips(); return true; }
    if (k == juce::KeyPress::homeKey)   { session.setPlayhead ({}); return true; }
    if (k == juce::KeyPress::escapeKey) { Pop::close(); view.selectedClips.clear(); view.selectTrack (nullptr); return true; }

    switch (c)
    {
        case 'r': toggleRecord(); return true;
        case 'l': case '/': { auto& tc = session.transport(); tc.looping = ! tc.looping.get(); view.changed(); return true; }
        case 'c': { auto& e = session.edit(); e.clickTrackEnabled = ! e.clickTrackEnabled.get(); bottom.refresh(); return true; }
        case '1': case '2': case '3': case '4': view.tool = (ViewState::Tool) (c - '1'); view.changed(); return true;
        case 'q': quantizeSelected(); return true;
        case '+': case '=': view.zoomAround (1.25, arrange.lanes.getWidth() * 0.5); return true;
        case '-': view.zoomAround (0.8, arrange.lanes.getWidth() * 0.5); return true;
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

static juce::PopupMenu::Options atMouse (int width)
{
    auto p = juce::Desktop::getMousePosition();
    return juce::PopupMenu::Options().withMinimumWidth (width).withMaximumNumColumns (1).withTargetScreenArea ({ p.x, p.y, 1, 1 });
}

void MainComponent::addTrackMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader ("Add track");
    BigMenuItem::add (m, 1, Theme::Icons::audio, "Audio track");
    BigMenuItem::add (m, 2, Theme::Icons::inst, "Instrument track");
    BigMenuItem::add (m, 3, Theme::Icons::fx, "FX track");
    BigMenuItem::add (m, 4, Theme::Icons::folder, "Folder");
    m.showMenuAsync (atMouse (200), [safe = juce::Component::SafePointer<MainComponent> (this)] (int r)
    {
        if (safe == nullptr || r == 0) return;
        safe->newTrack (r == 1 ? TrackKind::audio : r == 2 ? TrackKind::instrument : r == 3 ? TrackKind::fx : TrackKind::folder);
    });
}

void MainComponent::trackMenu (te::AudioTrack* t)
{
    // the design's track menu: Rename, Duplicate, Remove track. Right-click below the tracks: Add track.
    if (t == nullptr) { addTrackMenu(); return; }
    const auto id = t->itemID;
    juce::PopupMenu m;
    m.addSectionHeader (t->getName());
    const bool isFolder = Session::kindOf (*t) == TrackKind::folder;
    DButton::addItem (m, 1, "Rename", Theme::Icons::edit);
    if (! isFolder)
        DButton::addItem (m, 2, "Duplicate", Theme::Icons::duplicate);
    // folders: fold / unfold, mute / solo all its tracks, add a track to it; a track: into a folder or out of it
    std::vector<te::EditItemID> folderIds;
    if (isFolder)
    {
        DButton::addItem (m, 10, session.isFolded (*t) ? "Unfold" : "Fold", session.isFolded (*t) ? Theme::Icons::chev : Theme::Icons::down);
        m.addSeparator();
        static const char* blank = "M12 12h0";               // keeps the text in line with the other items
        DButton::addItem (m, 12, "Mute its tracks", t->isMuted (false) ? Theme::Icons::check : blank, true, t->isMuted (false) ? Theme::muteOn : juce::Colour());
        DButton::addItem (m, 13, "Solo its tracks", t->isSolo (false) ? Theme::Icons::check : blank, true, t->isSolo (false) ? Theme::soloOn : juce::Colour());
        m.addSeparator();
        juce::PopupMenu add;
        add.addItem (14, "Audio track");
        add.addItem (15, "Instrument track");
        add.addItem (16, "FX track");
        m.addSubMenu ("Add a track to it", add, true, Theme::iconDrawable (Theme::Icons::plus, Theme::text));
    }
    else
    {
        m.addSeparator();
        juce::PopupMenu into;
        DButton::addItem (into, 20, "New folder", Theme::Icons::plus);
        for (auto* f : session.tracks())
            if (Session::kindOf (*f) == TrackKind::folder && session.folderOf (*t) != f)
            {
                // each folder in its own colour
                DButton::addItem (into, 21 + (int) folderIds.size(), f->getName(), Theme::Icons::folder, true,
                                  Theme::hasColour (*f) ? f->getColour() : juce::Colour());
                folderIds.push_back (f->itemID);
            }
        m.addSubMenu ("Put in folder", into, true, Theme::iconDrawable (Theme::Icons::folder, Theme::text));
        if (session.folderOf (*t) != nullptr)
            DButton::addItem (m, 11, "Take out of the folder");
    }
    m.addSeparator();
    DButton::addItem (m, 3, isFolder ? "Remove folder" : "Remove track", Theme::Icons::trash, true, Theme::sOn);
    m.showMenuAsync (atMouse (200), [safe = juce::Component::SafePointer<MainComponent> (this), id, folderIds] (int r)
    {
        if (safe == nullptr) return;
        auto* tr = safe->trackById (id);
        if (tr == nullptr) return;
        auto& s = safe->session;
        if (r == 10)
        {
            s.setFolded (*tr, ! s.isFolded (*tr));
            safe->view.refreshFolders();
            safe->view.changed();
        }
        else if (r == 12) { s.mark ("Mute"); tr->setMute (! tr->isMuted (false)); }
        else if (r == 13) { s.mark ("Solo"); tr->setSolo (! tr->isSolo (false)); }
        else if (r >= 14 && r <= 16)
        {
            if (s.isFolded (*tr)) { s.setFolded (*tr, false); safe->view.refreshFolders(); }
            safe->view.selectTrack (tr);
            safe->newTrack (r == 14 ? TrackKind::audio : r == 15 ? TrackKind::instrument : TrackKind::fx);
        }
        else if (r == 11)
            s.takeOutOfFolder (*tr);
        else if (r == 20)
            safe->view.selectTrack (s.newFolderWith ({ tr }));
        else if (r > 20 && r - 21 < (int) folderIds.size())
        {
            if (auto* f = safe->trackById (folderIds[(size_t) (r - 21)]))
                s.putInFolder (*tr, *f);
        }
        else if (r == 1)
            safe->headers.renameTrack (*tr);
        else if (r == 2)
        {
            s.mark ("Duplicate track");
            safe->view.selectTrack (s.duplicateTrack (*tr));
        }
        else if (r == 3)
        {
            s.mark ("Remove track");
            if (safe->roll.getClip() && safe->roll.getClip()->getTrack() == tr) safe->setRollClip (nullptr);
            if (safe->editor.getClip() && safe->editor.getClip()->getTrack() == tr) safe->editor.setClip (nullptr);
            s.deleteTrack (*tr);
        }
    });
}

void MainComponent::clipMenu (te::Clip& c)
{
    // the design's part menu: edit, duplicate, split at the playhead (when it's inside), delete
    const auto id = c.itemID;
    const bool audio = dynamic_cast<te::WaveAudioClip*> (&c) != nullptr;
    const int many = (int) view.selectedClips.size();
    juce::PopupMenu m;
    m.addSectionHeader (audio ? c.getName() : (c.getTrack() != nullptr ? c.getTrack()->getName() : juce::String()) + " part");
    DButton::addItem (m, 1, audio ? "Edit in the editor" : "Edit in the piano roll", Theme::Icons::edit);
    DButton::addItem (m, 2, many > 1 ? "Duplicate " + juce::String (many) + " parts" : juce::String ("Duplicate"), Theme::Icons::duplicate);
    auto pos = session.transport().getPosition();
    if (pos > c.getEditTimeRange().getStart() && pos < c.getEditTimeRange().getEnd())
        DButton::addItem (m, 3, "Split at the playhead", Theme::Icons::split);
    if (auto* w = dynamic_cast<te::WaveAudioClip*> (&c); w != nullptr && w->hasAnyTakes())
    {
        juce::PopupMenu takes;
        auto names = w->getTakeDescriptions();
        for (int i = 0; i < names.size(); ++i)
            takes.addItem (100 + i, names[i], true, w->getCurrentTake() == i);
        m.addSubMenu ("Takes", takes);
    }
    m.addSeparator();
    DButton::addItem (m, 4, many > 1 ? "Delete " + juce::String (many) + " parts" : juce::String ("Delete"), Theme::Icons::trash, true, Theme::sOn);
    m.showMenuAsync (atMouse (210), [safe = juce::Component::SafePointer<MainComponent> (this), id] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r == 1)      { if (auto* cl = safe->clipById (id)) safe->openClip (*cl); }
        else if (r == 2) safe->duplicateSelectedClips();
        else if (r == 3) safe->splitAtPlayhead();
        else if (r == 4) safe->deleteSelectedClips();
        else if (r >= 100)
            if (auto* wc = dynamic_cast<te::WaveAudioClip*> (safe->clipById (id))) { safe->session.mark ("Choose take"); wc->setCurrentTake (r - 100); }
    });
}

// Opens a project, wherever it was picked (the question about unsaved changes has been asked by then). A backup
// newer than the file means the app closed badly in it and the backup was never taken up: it's offered first
// (closing the project properly afterwards throws the backup away).
void MainComponent::openFile (const juce::File& f)
{
    juce::Component::SafePointer<MainComponent> safe (this);
    auto open = [safe, f] (bool recover)
    {
        if (safe == nullptr) return;
        if (! (recover && safe->session.openRecovered (f)) && ! safe->session.open (f))
            Theme::notify ("Couldn't open \"" + f.getFileNameWithoutExtension() + "\"", safe->session.lastError + "\n\n" + f.getFullPathName(), safe.getComponent());
    };
    const auto backup = f.withFileExtension ("autosave" + juce::String (te::editFileSuffix));
    if (f.existsAsFile() && backup.existsAsFile() && backup.getLastModificationTime() > f.getLastModificationTime())
    {
        auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon)
                        .withTitle ("Recover unsaved changes?")
                        .withMessage ("\"" + f.getFileNameWithoutExtension() + "\" was not closed properly. Open the copy with the latest changes?\n\n"
                                      "(The last saved version is kept next to it as \"before-recovery\".)")
                        .withButton ("Recover").withButton ("Open last saved").withAssociatedComponent (this);
        juce::AlertWindow::showAsync (opts, [open] (int r) { open (r == 1); });
        return;
    }
    open (false);
}

void MainComponent::openFromOutside (const juce::File& f)
{
    juce::Component::SafePointer<MainComponent> self (this);
    if (AppUIBehaviour::rendering)
    {
        // an export or a freeze is running, in the middle of the engine's own work: the project can't be replaced
        // under it. Opened as soon as that's done.
        juce::Timer::callAfterDelay (300, [self, f] { if (self != nullptr) self->openFromOutside (f); });
        return;
    }
    if (startWindow != nullptr)
        startWindow->closeButtonPressed();                   // (it reveals the main window as it goes)
    juce::Component::SafePointer<MainComponent> safe (this);
    whenSafeToDiscard ([safe, f] { if (safe != nullptr) safe->openFile (f); });
}

void MainComponent::showStartWindow()
{
    if (startWindow != nullptr)
    {
        startWindow->toFront (true);
        return;
    }
    auto* w = new StartWindow (session, settings);
    startWindow.reset (w);
    juce::Component::SafePointer<MainComponent> safe (this);
    w->onOpen = [safe] (const juce::File& f)
    {
        if (safe == nullptr) return;
        safe->whenSafeToDiscard ([safe, f] { if (safe != nullptr) safe->openFile (f); });
    };
    w->onOpenOther = [safe] { if (safe != nullptr) safe->openProject(); };
    w->onDone = [safe]
    {
        if (safe == nullptr) return;
        safe->startWindow.reset();
        if (safe->revealWindow) safe->revealWindow();      // at start-up, the main window opens now
        safe->reclaimKeyboard();
    };
    if (auto* top = getTopLevelComponent(); top != nullptr && top->isShowing())
        w->centreAroundComponent (top, w->getWidth(), w->getHeight());
    else
        w->centreWithSize (w->getWidth(), w->getHeight());
    w->setVisible (true);
    w->enterModalState (true);                  // like Cubase's Hub: pick something first
}

void MainComponent::fileMenu()
{
    juce::PopupMenu m;
    DButton::addItem (m, 1, "New project", nullptr, true, {}, "Ctrl+N");
    DButton::addItem (m, 2, juce::String::fromUTF8 ("Open\xe2\x80\xa6"), nullptr, true, {}, "Ctrl+O");
    DButton::addItem (m, 6, juce::String::fromUTF8 ("Start window\xe2\x80\xa6"));
    m.addSeparator();
    DButton::addItem (m, 3, "Save", nullptr, true, {}, "Ctrl+S");
    DButton::addItem (m, 4, juce::String::fromUTF8 ("Save as\xe2\x80\xa6"), nullptr, true, {}, "Ctrl+Shift+S");
    m.addSeparator();
    DButton::addItem (m, 5, juce::String::fromUTF8 ("Export\xe2\x80\xa6"), nullptr, true, {}, "Ctrl+E");
    top.file.setPressed (true);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&top.file).withMinimumWidth (250).withMaximumNumColumns (1),
                     [safe = juce::Component::SafePointer<MainComponent> (this)] (int r)
    {
        if (safe == nullptr) return;
        safe->top.file.setPressed (false);
        switch (r)
        {
            case 1: safe->whenSafeToDiscard ([safe] { if (safe != nullptr) safe->session.newProject(); }); break;
            case 2: safe->openProject(); break;
            case 3: safe->saveProject(); break;
            case 4: safe->saveProjectAs(); break;
            case 5: Dialogs::showExport (safe->session, safe.getComponent()); break;
            case 6: safe->showStartWindow(); break;
            default: break;
        }
    });
}


// Save. If the file couldn't be written (the drive is full or gone, the folder is protected), that's said: never silent.
void MainComponent::saveProject()
{
    if (! session.save())
        Theme::notify ("Couldn't save", "The project couldn't be written to\n" + session.getFile().getFullPathName()
                                        + "\n\nCheck that the drive is there and has room, or save it somewhere else with File > Save as.", this);
}

void MainComponent::whenSafeToDiscard (std::function<void()> then)
{
    // in the middle of a take: it's stopped and kept first, so it's part of what's asked about (a new or another
    // project never quietly takes a recording with it)
    if (session.transport().isRecording())
    {
        session.transport().stop (false, false);
        bottom.refresh();
    }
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
    fc->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                     [safe = juce::Component::SafePointer<MainComponent> (this), fc] (const juce::FileChooser&)
    {
        if (auto f = fc->getResult(); safe != nullptr && f.existsAsFile())
            safe->openFile (f);
    });
}

void MainComponent::saveProjectAs()
{
    auto fc = std::make_shared<juce::FileChooser> ("Save the project as", session.getFile(), "*" + juce::String (te::editFileSuffix));
    fc->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                     [safe = juce::Component::SafePointer<MainComponent> (this), fc] (const juce::FileChooser&)
    {
        auto f = fc->getResult();
        if (safe != nullptr && f != juce::File() && ! safe->session.saveAs (f.withFileExtension (te::editFileSuffix)))
            Theme::notify ("Couldn't save the project there", safe->session.lastError + "\n\nThe project is still where it was.", safe.getComponent());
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
    if (err.isNotEmpty())
        showAudioProblem();
}

void MainComponent::openSettings (int tab)
{
    Dialogs::showSettings (session, settings, tab);
}
