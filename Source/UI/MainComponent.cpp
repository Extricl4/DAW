#include "MainComponent.h"
#include "Dialogs.h"
#include "Waveform.h"
#include "Core/AudioSetup.h"
#include "Core/HitFinder.h"
#include "Core/WavePeaks.h"

static constexpr int barH = 44, headerW = 340, browserW = 260, ctrlH = 360;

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
    headers.onPluginDropped = [this] (const juce::String& key, te::AudioTrack* t) { addPluginByKey (key, t); };

    mixer.onMenu = [this] (te::AudioTrack& t) { trackMenu (&t); };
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
    if (settings.getBoolValue ("autoUpdate", true) && juce::String (APP_BUILD).isNotEmpty())
        Dialogs::checkForUpdate ([safe = juce::Component::SafePointer<MainComponent> (this)] (int newest, juce::String)
        {
            if (safe != nullptr && newest > juce::String (APP_BUILD).getIntValue())
                Theme::notify ("A new version is ready", "Build " + juce::String (newest) + " of " + APP_NAME
                               + " is out. Settings > Updates has the download.", safe.getComponent(), false);
        });
    roll.onPopOut = [this] { toggleRollWindow(); };

    browser.onAdd = [this] (const juce::String& key) { addPluginByKey (key, view.selected()); };
    browser.onScan = [this] { Dialogs::scanPlugins (session.engine, settings); };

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
    rollWindow.reset();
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
    session.edit().setCountInMode ((te::Edit::CountIn) juce::jlimit (0, 2, settings.getIntValue ("countIn", 1)));   // Settings > Recording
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
    if (rec && ! wasRecording)
    {
        clipsBeforeTake.clear();
        for (auto* t : session.tracks()) for (auto* c : t->getClips()) clipsBeforeTake.insert (c->itemID);
    }
    if (! rec && wasRecording && ! settings.getBoolValue ("keepTakes", true))
    {
        // Settings > Recording: only the last loop take is kept
        for (auto* t : session.tracks())
            for (auto* c : t->getClips())
                if (auto* w = dynamic_cast<te::WaveAudioClip*> (c); w != nullptr && clipsBeforeTake.count (c->itemID) == 0 && w->hasAnyTakes())
                {
                    w->setCurrentTake (w->getNumTakes (false) - 1);
                    w->deleteAllUnusedTakes (false);
                }
    }
    if (session.audio != nullptr)
    {
        if (rec && ! wasRecording)
            dropoutsAtRecordStart = session.audio->dropouts();
        if (! rec && wasRecording && dropoutsAtRecordStart >= 0)
            if (auto n = session.audio->dropouts() - dropoutsAtRecordStart; n > 0)
                Theme::notify ("Dropouts while recording", juce::String (n) + (n == 1 ? " dropout" : " dropouts")
                               + " happened during that take, so it may have clicks or gaps.\n"
                                 "A larger buffer size (Settings > Audio) prevents them.", this);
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
        if (! (i == 2 && rollWindow != nullptr))
            bottomPanel (i)->setVisible (false);
    if (rollAway != nullptr) rollAway->setVisible (false);
    splitter = {};
    if (showBottom)
    {
        auto h = juce::jlimit (160, juce::jmax (160, r.getHeight() - 120), bottomH);
        auto panel = r.removeFromBottom (h);
        splitter = panel.removeFromTop (1).withTrimmedTop (-3).withHeight (4);
        auto* shown = (bottomTab == 2 && rollWindow != nullptr) ? rollAway.get() : bottomPanel (bottomTab);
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

namespace
{
    // The piano roll's own window (.win): a 34 px title bar with "Piano roll · <track>", put back and close.
    struct RollWindow : public juce::DocumentWindow
    {
        struct Content : public juce::Component
        {
            Content (PianoRoll& r, std::function<void()> back) : roll (r), putBack (std::move (back))
            {
                addAndMakeVisible (roll);
                for (auto* b : { &dock, &close }) addAndMakeVisible (b);
                dock.iconStroke = 2.2f;
                close.iconSize = 14.0f;
                dock.setTooltip ("Put the piano roll back in the main window");
                close.setTooltip ("Close (puts it back)");
                dock.onClick = [this] { putBack(); };
                close.onClick = [this] { putBack(); };
            }
            void paint (juce::Graphics& g) override
            {
                auto t = getLocalBounds().removeFromTop (34);
                g.setColour (Theme::ruler);
                g.fillRect (t);
                g.setColour (Theme::edge);
                g.fillRect (t.removeFromBottom (1));
                t.removeFromLeft (12);
                Theme::icon (g, Theme::Icons::kb, t.removeFromLeft (14).withSizeKeepingCentre (14, 14).toFloat(), Theme::text);
                t.removeFromLeft (8);
                g.setColour (Theme::text);
                g.setFont (Theme::font (12.5f, 600));
                g.drawText (juce::String::fromUTF8 ("Piano roll \xc2\xb7 ") + title, t.withTrimmedRight (70), juce::Justification::centredLeft, true);
                g.setColour (juce::Colour (0xff55585e));
                g.drawRect (getLocalBounds(), 1);
            }
            void resized() override
            {
                auto t = getLocalBounds().removeFromTop (33).withTrimmedRight (4);
                close.setBounds (t.removeFromRight (28).withSizeKeepingCentre (28, 26));
                t.removeFromRight (2);
                dock.setBounds (t.removeFromRight (28).withSizeKeepingCentre (28, 26));
                roll.setBounds (getLocalBounds().reduced (1).withTrimmedTop (33));
            }
            void mouseDown (const juce::MouseEvent& e) override  { if (e.y < 34) dragger.startDraggingComponent (getTopLevelComponent(), e.getEventRelativeTo (getTopLevelComponent())); }
            void mouseDrag (const juce::MouseEvent& e) override  { if (e.mouseDownPosition.y < 34) dragger.dragComponent (getTopLevelComponent(), e.getEventRelativeTo (getTopLevelComponent()), nullptr); }
            PianoRoll& roll;
            std::function<void()> putBack;
            juce::String title;
            DButton dock { DButton::Kind::ib, {}, Theme::Icons::popin }, close { DButton::Kind::ib, {}, Theme::Icons::x };
            juce::ComponentDragger dragger;
        };

        RollWindow (PianoRoll& r, std::function<void()> back)
            : juce::DocumentWindow ("Piano roll", Theme::panel, 0), onClose (back), content (r, back)
        {
            setUsingNativeTitleBar (false);
            setTitleBarHeight (0);
            setContentNonOwned (&content, false);
            setResizable (true, true);
            setResizeLimits (640, 360, 4000, 3000);
        }
        ~RollWindow() override { setContentNonOwned (nullptr, false); }
        void closeButtonPressed() override { juce::MessageManager::callAsync ([f = onClose] { f(); }); }
        std::function<void()> onClose;
        Content content;
    };

    // .poph: what the controls panel shows while the piano roll has its own window
    struct RollAway : public juce::Component
    {
        DButton back { DButton::Kind::btn, "Bring it back" };
        RollAway()  { addAndMakeVisible (back); setOpaque (true); }
        void paint (juce::Graphics& g) override
        {
            g.fillAll (Theme::panel);
            g.setColour (juce::Colour (0xff2a2b2e));
            g.fillRect (0, 0, getWidth(), 36);
            g.setColour (Theme::edge);
            g.fillRect (0, 35, getWidth(), 1);
            g.setColour (Theme::mute);
            g.setFont (Theme::font (12.0f));
            g.drawText ("The piano roll is open in its own window", 8, 0, getWidth() - 16, 35, juce::Justification::centredLeft, true);
            auto body = getLocalBounds().withTrimmedTop (36);
            const int h = 22 + 10 + 16 + 10 + 26;
            auto r = body.withSizeKeepingCentre (body.getWidth(), h);
            Theme::icon (g, Theme::Icons::popout, r.removeFromTop (22).withSizeKeepingCentre (22, 22).toFloat(), Theme::dim, 1.8f);
            r.removeFromTop (10);
            g.setColour (Theme::dim);
            g.drawText ("The piano roll is open in its own window.", r.removeFromTop (16), juce::Justification::centred, false);
        }
        void resized() override
        {
            auto body = getLocalBounds().withTrimmedTop (36);
            const int h = 22 + 10 + 16 + 10 + 26;
            auto r = body.withSizeKeepingCentre (body.getWidth(), h);
            const int w = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), back.text) + 22;
            back.setBounds (r.removeFromBottom (26).withSizeKeepingCentre (w, 26));
        }
    };
}

void MainComponent::toggleRollWindow()
{
    if (rollWindow != nullptr)
    {
        rollWindow.reset();
        roll.setBig (false);
        addAndMakeVisible (roll);
        rollAway.reset();
        resized();
        return;
    }
    removeChildComponent (&roll);
    auto back = [safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->toggleRollWindow(); };
    auto* w = new RollWindow (roll, back);
    rollWindow.reset (w);
    roll.setBig (true);
    if (auto* c = roll.getClip(); c != nullptr && c->getTrack() != nullptr) w->content.title = c->getTrack()->getName();
    else if (auto* t = view.selected()) w->content.title = t->getName();
    w->centreWithSize (juce::jmin (1280, getWidth() - 40), juce::jmin (736, getHeight() - 40));
    w->setVisible (true);
    auto away = std::make_unique<RollAway>();
    away->back.onClick = back;
    rollAway = std::move (away);
    addChildComponent (*rollAway);
    resized();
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
        return;

    session.mark (instrument ? "Instrument" : "Add effect");
    if (toMaster && ! instrument && ! builtIn)
    {
        // the master's chain
        auto pl = session.addMasterPlugin (desc, index);
        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (pl.get()); ext != nullptr && ext->getAudioPluginInstance() == nullptr)
        {
            ext->deleteFromParent();
            Theme::notify ("Couldn't load " + desc.name, "The plugin didn't start. It may have been moved, uninstalled or be damaged.", this);
        }
        showBottom = true;
        setBottomTab (1);
        return;
    }
    // an instrument goes on the selected instrument track (replacing what's there) or on a new one named after it
    if (target == nullptr || (instrument && Session::kindOf (*target) != TrackKind::instrument))
        target = session.addTrack (instrument ? TrackKind::instrument : TrackKind::audio, -1, instrument ? (builtIn ? juce::String ("Synth") : desc.name) : juce::String());
    if (target == nullptr) return;

    if (instrument && ! builtIn)
    {
        // a track still called "Instrument 2" (or after its old instrument) takes the new instrument's name
        auto* old = session.instrumentOf (*target);
        auto name = target->getName();
        if ((name.startsWith ("Instrument ") && name.length() > 11 && name.substring (11).containsOnly ("0123456789")) || (old != nullptr && old->getName() == name))
            target->setName (desc.name);
    }

    // the chain counts only effects; the track's list starts with its instrument
    if (index >= 0 && ! instrument && session.instrumentOf (*target) != nullptr)
        ++index;
    auto pl = builtIn ? session.addBuiltIn (*target, id, instrument ? -1 : index) : session.addPlugin (*target, desc, instrument ? -1 : index);
    view.selectTrack (target);

    // a VST3 that won't load (missing, broken, or plugins are off): say so instead of showing nothing
    if (auto* ext = dynamic_cast<te::ExternalPlugin*> (pl.get()); ext != nullptr && ext->getAudioPluginInstance() == nullptr)
    {
        auto name = desc.name;
        ext->deleteFromParent();
        Theme::notify ("Couldn't load " + name,
            session.pluginsOff ? juce::String ("Plugins are switched off for this session (safe start). Restart ") + APP_NAME + " to load them."
                               : juce::String ("The plugin didn't start. It may have been moved, uninstalled or be damaged.\n"
                                               "Settings > Plugins > Scan now updates the list."), this);
        return;
    }
    // the design: it shows up in the chain
    showBottom = true;
    setBottomTab (1);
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
    if (Dialogs::isDialogOpen())
        return false;                 // the settings or export dialog is open: it gets the keys, not the song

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
    if (k == juce::KeyPress::escapeKey) { Pop::close(); view.selectedClips.clear(); view.changed(); return true; }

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
    m.showMenuAsync (atMouse (200), [safe = juce::Component::SafePointer<MainComponent> (this)] (int r)
    {
        if (safe == nullptr || r == 0) return;
        safe->newTrack (r == 1 ? TrackKind::audio : r == 2 ? TrackKind::instrument : TrackKind::fx);
    });
}

void MainComponent::trackMenu (te::AudioTrack* t)
{
    // the design's track menu: Rename, Duplicate, Remove track. Right-click below the tracks: Add track.
    if (t == nullptr) { addTrackMenu(); return; }
    const auto id = t->itemID;
    juce::PopupMenu m;
    m.addSectionHeader (t->getName());
    DButton::addItem (m, 1, "Rename", Theme::Icons::edit);
    DButton::addItem (m, 2, "Duplicate", Theme::Icons::duplicate);
    m.addSeparator();
    DButton::addItem (m, 3, "Remove track", Theme::Icons::trash, true, Theme::sOn);
    m.showMenuAsync (atMouse (200), [safe = juce::Component::SafePointer<MainComponent> (this), id] (int r)
    {
        if (safe == nullptr) return;
        auto* tr = safe->trackById (id);
        if (tr == nullptr) return;
        auto& s = safe->session;
        if (r == 1)
            safe->headers.renameTrack (*tr);
        else if (r == 2)
        {
            s.mark ("Duplicate track");
            safe->view.selectTrack (s.duplicateTrack (*tr));
        }
        else if (r == 3)
        {
            s.mark ("Remove track");
            if (safe->roll.getClip() && safe->roll.getClip()->getTrack() == tr) safe->roll.setClip (nullptr);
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

void MainComponent::fileMenu()
{
    juce::PopupMenu m;
    DButton::addItem (m, 1, "New project", nullptr, true, {}, "Ctrl+N");
    DButton::addItem (m, 2, juce::String::fromUTF8 ("Open\xe2\x80\xa6"), nullptr, true, {}, "Ctrl+O");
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
            case 3: safe->session.save(); break;
            case 4: safe->saveProjectAs(); break;
            case 5: Dialogs::showExport (safe->session, safe.getComponent()); break;
            default: break;
        }
    });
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
    if (err.isNotEmpty())
        showAudioProblem();
}

void MainComponent::openSettings (int tab)
{
    Dialogs::showSettings (session, settings, tab);
}
