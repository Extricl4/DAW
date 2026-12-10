#include "Dialogs.h"
#include "Core/AudioSetup.h"

namespace
{
    // A simple "label: control" form row layout.
    struct Form : public juce::Component
    {
        struct Row { std::unique_ptr<juce::Label> label; juce::Component* control; int height; };
        std::vector<Row> rows;
        int labelW = 120;
        void add (const juce::String& text, juce::Component& c, int h = 26)
        {
            auto l = std::make_unique<juce::Label> (juce::String(), text);
            l->setColour (juce::Label::textColourId, Theme::soft);
            l->setFont (Theme::ui (13.0f));
            addAndMakeVisible (*l);
            addAndMakeVisible (c);
            rows.push_back ({ std::move (l), &c, h });
        }
        int preferredHeight() const { int h = 0; for (auto& r : rows) h += r.height + 8; return h; }
        void resized() override
        {
            auto r = getLocalBounds();
            for (auto& row : rows)
            {
                auto line = r.removeFromTop (row.height);
                row.label->setBounds (line.removeFromLeft (labelW));
                row.control->setBounds (line);
                r.removeFromTop (8);
            }
        }
    };

    juce::String timeText (double s) { return juce::String ((int) s / 60) + ":" + juce::String ((int) s % 60).paddedLeft ('0', 2); }

    //==========================================================================
    class ExportPanel : public juce::Component
    {
    public:
        explicit ExportPanel (Session& s) : session (s)
        {
            range.addItemList ({ "Whole song", "Loop area" }, 1);
            files.addItemList ({ "One mixed file", "One file per track" }, 1);
            format.addItemList ({ "WAV", "FLAC", "OGG" }, 1);
            depth.addItemList ({ "16-bit", "24-bit", "32-bit float" }, 1);
            rate.addItemList ({ "44100 Hz", "48000 Hz", "88200 Hz", "96000 Hz" }, 1);
            tail.addItemList ({ "No tail", "1 s tail", "2 s tail", "4 s tail" }, 1);
            auto& props = session.settings;
            range.setSelectedItemIndex (0);
            files.setSelectedItemIndex (0);
            format.setSelectedItemIndex (props.getIntValue ("exportFormat", 0));
            depth.setSelectedItemIndex (props.getIntValue ("exportDepth", 1));
            rate.setSelectedItemIndex (props.getIntValue ("exportRate", 1));
            tail.setSelectedItemIndex (props.getIntValue ("exportTail", 2));
            normalise.setToggleState (props.getBoolValue ("exportNormalise", false), juce::dontSendNotification);
            name.setText (session.getTitle());
            folder = juce::File (props.getValue ("exportFolder", session.getFile().getParentDirectory().getChildFile ("Exports").getFullPathName()));
            folderBtn.setButtonText (folder.getFullPathName());
            folderBtn.onClick = [this]
            {
                chooser = std::make_shared<juce::FileChooser> ("Export to", folder);
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                      [safe = juce::Component::SafePointer<ExportPanel> (this)] (const juce::FileChooser& fc)
                {
                    if (safe != nullptr && fc.getResult().isDirectory())
                    {
                        safe->folder = fc.getResult();
                        safe->folderBtn.setButtonText (safe->folder.getFullPathName());
                    }
                });
            };
            for (auto* c : std::initializer_list<juce::ComboBox*> { &range, &files, &format, &depth, &rate, &tail })
                c->onChange = [this] { update(); };
            normalise.onClick = [this] { update(); };

            form.add ("Range", range);
            form.add ("Files", files);
            form.add ("Name", name);
            form.add ("Folder", folderBtn);
            form.add ("Format", format);
            form.add ("Quality", depth);
            form.add ("Sample rate", rate);
            form.add ("Tail", tail);
            form.add ("", normalise);
            normalise.setButtonText ("Normalize (loudest point at -0.1 dB)");
            addAndMakeVisible (form);
            addAndMakeVisible (summary);
            addAndMakeVisible (go);
            addChildComponent (reveal);
            summary.setColour (juce::Label::textColourId, Theme::soft);
            summary.setFont (Theme::ui (12.5f));
            go.onClick = [this] { run(); };
            reveal.onClick = [this] { if (! written.isEmpty()) juce::File (written[0]).revealToUser(); };
            update();
            setSize (560, form.preferredHeight() + 110);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (20);
            form.setBounds (r.removeFromTop (form.preferredHeight()));
            r.removeFromTop (6);
            auto bottom = r.removeFromBottom (32);
            go.setBounds (bottom.removeFromRight (120));
            bottom.removeFromRight (8);
            reveal.setBounds (bottom.removeFromRight (130));
            summary.setBounds (r);
        }

        void paint (juce::Graphics& g) override { g.fillAll (Theme::panel); }

    private:
        Session& session;
        Form form;
        juce::ComboBox range, files, format, depth, rate, tail;
        juce::TextEditor name;
        juce::TextButton folderBtn, go { "Export" }, reveal { "Show in folder" };
        juce::ToggleButton normalise;
        juce::Label summary;
        juce::File folder;
        juce::StringArray written;
        std::shared_ptr<juce::FileChooser> chooser;
        bool replaceAgreed = false;

        void update()
        {
            depth.setEnabled (format.getSelectedItemIndex() != 2);
            auto& e = session.edit();
            auto r = range.getSelectedItemIndex() == 1 ? session.transport().getLoopRange() : te::TimeRange (te::TimePosition(), e.getLength());
            const double tails[] = { 0, 1, 2, 4 };
            auto secs = r.getLength().inSeconds() + tails[juce::jmax (0, tail.getSelectedItemIndex())];
            const double rates[] = { 44100, 48000, 88200, 96000 };
            const int bits[] = { 2, 3, 4 };
            auto bytes = secs * rates[juce::jmax (0, rate.getSelectedItemIndex())] * 2 * bits[juce::jmax (0, depth.getSelectedItemIndex())];
            if (format.getSelectedItemIndex() == 1) bytes *= 0.6;
            if (format.getSelectedItemIndex() == 2) bytes = secs * 40000;
            int n = 1;
            if (files.getSelectedItemIndex() == 1)
            {
                n = 0;
                for (auto* t : session.tracks()) if (Session::kindOf (*t) != TrackKind::fx && ! t->getClips().isEmpty()) ++n;
            }
            auto& ts = e.tempoSequence;
            summary.setText ("Bars " + juce::String (ts.toBarsAndBeats (r.getStart()).bars + 1) + "-" + juce::String (ts.toBarsAndBeats (r.getEnd()).bars + 1)
                             + "  -  " + timeText (secs) + " long  -  " + juce::String (n) + (n == 1 ? " file" : " files")
                             + ", about " + juce::String (bytes * n / 1048576.0, 1) + " MB", juce::dontSendNotification);
        }

        void run()
        {
            auto& props = session.settings;
            props.setValue ("exportFormat", format.getSelectedItemIndex());
            props.setValue ("exportDepth", depth.getSelectedItemIndex());
            props.setValue ("exportRate", rate.getSelectedItemIndex());
            props.setValue ("exportTail", tail.getSelectedItemIndex());
            props.setValue ("exportNormalise", normalise.getToggleState());
            props.setValue ("exportFolder", folder.getFullPathName());

            Session::ExportOptions o;
            folder.createDirectory();
            auto fname = juce::File::createLegalFileName (name.getText().trim().isEmpty() ? session.getTitle() : name.getText().trim());
            o.file = folder.getChildFile (fname);
            o.format = format.getText();
            const int bits[] = { 16, 24, 32 };
            const double rates[] = { 44100, 48000, 88200, 96000 };
            const double tails[] = { 0, 1, 2, 4 };
            o.bitDepth = bits[juce::jmax (0, depth.getSelectedItemIndex())];
            o.sampleRate = rates[juce::jmax (0, rate.getSelectedItemIndex())];
            o.tailSeconds = tails[juce::jmax (0, tail.getSelectedItemIndex())];
            o.loopOnly = range.getSelectedItemIndex() == 1;
            o.perTrack = files.getSelectedItemIndex() == 1;
            o.normalise = normalise.getToggleState();

            // files of the same name: ask first (without blocking), then export
            int existing = 0;
            for (auto& f : session.exportTargets (o)) if (f.existsAsFile()) ++existing;
            if (existing > 0 && ! replaceAgreed)
            {
                auto opts = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle ("Replace?")
                                .withMessage (existing == 1 ? juce::String ("A file with that name is already there. Replace it?")
                                                            : juce::String (existing) + " files with those names are already there. Replace them?")
                                .withButton ("Replace").withButton ("Cancel").withAssociatedComponent (this);
                juce::AlertWindow::showAsync (opts, [safe = juce::Component::SafePointer<ExportPanel> (this)] (int r)
                {
                    if (safe == nullptr || r != 1) return;
                    safe->replaceAgreed = true;
                    safe->run();
                    if (safe != nullptr) safe->replaceAgreed = false;
                });
                return;
            }

            summary.setText ("Exporting...", juce::dontSendNotification);
            summary.repaint();
            go.setEnabled (false);
            juce::MouseCursor::showWaitCursor();
            written = session.exportAudio (o);
            juce::MouseCursor::hideWaitCursor();
            go.setEnabled (true);
            summary.setText (written.isEmpty() ? juce::String ("Nothing was exported - is there audio in that range?")
                                               : "Done: " + juce::String (written.size()) + (written.size() == 1 ? " file in " : " files in ") + folder.getFileName(),
                             juce::dontSendNotification);
            reveal.setVisible (! written.isEmpty());
        }
    };

    //==========================================================================
    class TempoPanel : public juce::Component
    {
    public:
        TempoPanel (Session& s, double b, bool isNew, std::function<void()> done) : session (s), beat (b), onDone (std::move (done))
        {
            auto marks = session.tempoMarks();
            double bpmNow = session.edit().tempoSequence.getTempoAt (te::BeatPosition::fromBeats (beat)).getBpm();
            auto& sig = session.edit().tempoSequence.getTimeSigAt (te::BeatPosition::fromBeats (beat));
            bool first = false;
            for (auto& m : marks) if (std::abs (m.beat - beat) < 1e-6) first = m.first;
            bpm.setText (juce::String (bpmNow, bpmNow == std::floor (bpmNow) ? 0 : 2));
            this->sig.setText (juce::String (sig.numerator.get()) + "/" + juce::String (sig.denominator.get()));
            title.setText (isNew ? "New tempo change" : "Tempo change", juce::dontSendNotification);
            title.setFont (Theme::ui (13.0f, true));
            form.labelW = 80;
            form.add ("Tempo", bpm);
            form.add ("Signature", this->sig);
            addAndMakeVisible (title);
            addAndMakeVisible (form);
            addAndMakeVisible (ok);
            if (! first && ! isNew) addAndMakeVisible (remove);
            ok.onClick = [this] { apply(); };
            remove.onClick = [this] { session.mark ("Remove tempo change"); session.removeTempoMark (beat); close(); };
            bpm.onReturnKey = [this] { apply(); };
            this->sig.onReturnKey = [this] { apply(); };
            setSize (250, 150);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (12);
            title.setBounds (r.removeFromTop (20));
            r.removeFromTop (6);
            form.setBounds (r.removeFromTop (form.preferredHeight()));
            auto b = r.removeFromBottom (28);
            ok.setBounds (b.removeFromRight (70));
            b.removeFromRight (6);
            remove.setBounds (b.removeFromRight (80));
        }
    private:
        Session& session;
        double beat;
        std::function<void()> onDone;
        Form form;
        juce::Label title;
        juce::TextEditor bpm, sig;
        juce::TextButton ok { "OK" }, remove { "Remove" };

        void apply()
        {
            auto t = sig.getText().removeCharacters (" ");
            auto n = t.upToFirstOccurrenceOf ("/", false, false).getIntValue(), d = t.fromFirstOccurrenceOf ("/", false, false).getIntValue();
            auto b = bpm.getText().getDoubleValue();
            if (b < 20 || b > 300 || n < 1 || n > 32 || ! (d == 1 || d == 2 || d == 4 || d == 8 || d == 16 || d == 32))
            {
                Theme::notify ("Tempo change", "Tempo 20-300 and a signature like 4/4, 7/8 or 6/8.", this);
                return;
            }
            session.mark ("Tempo change");
            session.setTempoMark (beat, b, n, d);
            close();
        }
        void close()
        {
            if (onDone) onDone();
            if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss();
        }
    };

    //==========================================================================
    struct PageWithButton : public juce::Component
    {
        juce::OwnedArray<juce::Component> owned;
        juce::Component* top = nullptr;
        juce::Component* main = nullptr;
        void resized() override
        {
            auto r = getLocalBounds().reduced (12);
            if (top != nullptr) { top->setBounds (r.removeFromTop (30).withWidth (220)); r.removeFromTop (10); }
            if (main != nullptr) main->setBounds (r);
        }
    };

    class MidiPage : public juce::Component
    {
    public:
        explicit MidiPage (te::Engine& e) : engine (e)
        {
            addAndMakeVisible (rescan);
            addAndMakeVisible (note);
            note.setText ("The MIDI keyboard plays the selected instrument track.", juce::dontSendNotification);
            note.setColour (juce::Label::textColourId, Theme::dim);
            rescan.onClick = [this] { engine.getDeviceManager().rescanMidiDeviceList(); build(); };
            build();
        }
        void build()
        {
            toggles.clear();
            auto& dm = engine.getDeviceManager();
            for (int i = 0; i < dm.getNumMidiInDevices(); ++i)
                if (auto dev = dm.getMidiInDevice (i))
                {
                    auto* t = toggles.add (new juce::ToggleButton (dev->getName()));
                    t->setToggleState (dev->isEnabled(), juce::dontSendNotification);
                    t->onClick = [dev, t] { dev->setEnabled (t->getToggleState()); };
                    addAndMakeVisible (t);
                }
            resized();
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (14);
            auto top = r.removeFromTop (28);
            rescan.setBounds (top.removeFromLeft (160));
            r.removeFromTop (6);
            note.setBounds (r.removeFromTop (22));
            r.removeFromTop (6);
            for (auto* t : toggles) t->setBounds (r.removeFromTop (26));
        }
    private:
        te::Engine& engine;
        juce::TextButton rescan { "Find MIDI devices" };
        juce::Label note;
        juce::OwnedArray<juce::ToggleButton> toggles;
    };

    class OptionsPage : public juce::Component
    {
    public:
        OptionsPage (Session& s, juce::PropertiesFile& p, bool recording) : session (s), props (p)
        {
            if (recording)
            {
                countIn.addItemList ({ "Off", "1 bar", "2 bars", "1 beat", "2 beats" }, 1);
                const int modes[] = { 0, 1, 2, 4, 3 };
                auto current = props.getIntValue ("countIn", 0);
                for (int i = 0; i < 5; ++i) if (modes[i] == current) countIn.setSelectedItemIndex (i, juce::dontSendNotification);
                countIn.onChange = [this, modes]
                {
                    auto m = modes[juce::jmax (0, countIn.getSelectedItemIndex())];
                    props.setValue ("countIn", m);
                    session.edit().setCountInMode ((te::Edit::CountIn) m);
                };
                bits.addItemList ({ "24-bit WAV", "32-bit float WAV" }, 1);
                bits.setSelectedItemIndex (props.getIntValue ("recordBits", 24) == 32 ? 1 : 0, juce::dontSendNotification);
                bits.onChange = [this]
                {
                    props.setValue ("recordBits", bits.getSelectedItemIndex() == 1 ? 32 : 24);
                    Dialogs::applyEngineSettings (session.engine, props);
                };
                form.add ("Count-in", countIn);
                form.add ("Recordings", bits);
                info.setText ("Recordings are saved next to the project. The engine moves them back by the interface's latency, so they line up.",
                              juce::dontSendNotification);
            }
            else
            {
                autosave.setButtonText ("Save a backup copy every 2 minutes");
                autosave.setToggleState (props.getBoolValue ("autosave", true), juce::dontSendNotification);
                autosave.onClick = [this] { props.setValue ("autosave", autosave.getToggleState()); };
                openLast.setButtonText ("Open the last project at start");
                openLast.setToggleState (props.getBoolValue ("openLast", true), juce::dontSendNotification);
                openLast.onClick = [this] { props.setValue ("openLast", openLast.getToggleState()); };
                follow.setButtonText ("Follow the playhead while playing");
                follow.setToggleState (props.getBoolValue ("follow", true), juce::dontSendNotification);
                follow.onClick = [this] { props.setValue ("follow", follow.getToggleState()); };
                form.add ("Autosave", autosave);
                form.add ("Start", openLast);
                form.add ("View", follow);
                info.setText ("Plugins are scanned in a separate process, so a broken plugin can't take the app down.", juce::dontSendNotification);
            }
            form.labelW = 110;
            info.setColour (juce::Label::textColourId, Theme::dim);
            info.setFont (Theme::ui (12.0f));
            addAndMakeVisible (form);
            addAndMakeVisible (info);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (16);
            form.setBounds (r.removeFromTop (form.preferredHeight()));
            info.setBounds (r.removeFromTop (44));
        }
    private:
        Session& session;
        juce::PropertiesFile& props;
        Form form;
        juce::ComboBox countIn, bits;
        juce::ToggleButton autosave, openLast, follow;
        juce::Label info;
    };

    class ShortcutsPage : public juce::Component
    {
    public:
        ShortcutsPage()
        {
            const char* list[][2] = {
                { "Space", "Play / stop" }, { "R", "Record" }, { "L", "Loop on / off" }, { "C", "Metronome" }, { "Home", "Go to the start" },
                { "1 2 3 4", "Select, pencil, eraser, split" }, { "X", "Split at the playhead" }, { "Q", "Quantize notes (piano roll) or the selected MIDI clips" },
                { "Ctrl+C / X / V", "Copy / cut / paste clips (paste goes to the playhead)" }, { "Ctrl+D", "Duplicate" }, { "Delete", "Delete" },
                { "Ctrl+A", "Select all" }, { "Esc", "Deselect" }, { "Ctrl+Z / Ctrl+Y", "Undo / redo" }, { "M / S", "Mute / solo the selected track" },
                { "Ctrl+T / Ctrl+Shift+T", "New audio / instrument track" }, { "Ctrl+E", "Export" }, { "+ / - / F", "Zoom in / out / whole song" },
                { "Ctrl + wheel", "Zoom in time around the mouse" }, { "Shift + wheel", "Taller / shorter tracks" }, { "Alt + wheel", "Scroll in time" },
                { "Home / End", "Piano roll: selected notes a half step up / down" }, { "Double-click", "Open a clip; add or remove a note or automation point" },
                { "Ctrl+S / Ctrl+Shift+S", "Save / save as" }, { "Ctrl+O / Ctrl+N", "Open / new project" }, { "Ctrl+,", "Settings" } };
            for (auto& row : list) items.push_back ({ row[0], row[1] });
        }
        void paint (juce::Graphics& g) override
        {
            int y = 14;
            for (auto& [k, v] : items)
            {
                g.setColour (Theme::text);
                g.setFont (Theme::mono (12.0f, true));
                g.drawText (k, 16, y, 190, 20, juce::Justification::centredLeft);
                g.setColour (Theme::soft);
                g.setFont (Theme::ui (13.0f));
                g.drawText (v, 210, y, getWidth() - 220, 20, juce::Justification::centredLeft);
                y += 20;
            }
        }
    private:
        std::vector<std::pair<juce::String, juce::String>> items;
    };

    // Settings > Audio: the device chooser, plus a line on ASIO. Whatever you pick here is what opens next time.
    class AudioPage : public juce::Component, private juce::ChangeListener
    {
    public:
        explicit AudioPage (Session& s)
            : session (s), adm (s.engine.getDeviceManager().deviceManager),
              selector (adm, 0, 64, 2, 64, false, false, false, false)
        {
           #if JUCE_WINDOWS && JUCE_ASIO
            note.setText ("For recording, choose ASIO and your interface's driver: it has the lowest latency. "
                          "Only one program can use an ASIO driver at a time, so close Cubase first. "
                          "Buffer size for ASIO is set in the driver's Control Panel.", juce::dontSendNotification);
           #elif JUCE_WINDOWS
            note.setText ("ASIO isn't built into this copy: the ASIO SDK couldn't be downloaded when it was built. "
                          "Connect to the internet and run the two build commands again to get it.", juce::dontSendNotification);
           #endif
            note.setFont (Theme::ui (13.0f));
            note.setColour (juce::Label::textColourId, Theme::soft);
            note.setJustificationType (juce::Justification::topLeft);
            addAndMakeVisible (note);
            addAndMakeVisible (selector);
            adm.addChangeListener (this);
        }
        ~AudioPage() override { adm.removeChangeListener (this); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (12, 8);
            if (note.getText().isNotEmpty())
                note.setBounds (r.removeFromTop (52));
            selector.setBounds (r);
        }

    private:
        Session& session;
        juce::AudioDeviceManager& adm;
        juce::AudioDeviceSelectorComponent selector;
        juce::Label note;

        void changeListenerCallback (juce::ChangeBroadcaster*) override
        {
            if (session.audio != nullptr && adm.getCurrentAudioDevice() != nullptr)
                session.audio->rememberCurrent();
        }
    };

    class SettingsTabs : public juce::TabbedComponent
    {
    public:
        SettingsTabs (Session& s, juce::PropertiesFile& props, int startTab) : juce::TabbedComponent (juce::TabbedButtonBar::TabsAtTop)
        {
            auto& engine = s.engine;
            addTab ("Audio", Theme::panel, new AudioPage (s), true);
            addTab ("MIDI", Theme::panel, new MidiPage (engine), true);

            auto& pm = engine.getPluginManager();
            auto pedal = props.getFile().getSiblingFile ("PluginScanCrashes.txt");
            auto* page = new PageWithButton();
            auto* list = page->owned.add (new juce::PluginListComponent (pm.pluginFormatManager, pm.knownPluginList, pedal, &props, true));
            auto* scan = page->owned.add (new juce::TextButton ("Scan for VST3 plugins"));
            static_cast<juce::TextButton*> (scan)->onClick = [list, &pm]
            {
                for (int i = 0; i < pm.pluginFormatManager.getNumFormats(); ++i)
                    if (auto* f = pm.pluginFormatManager.getFormat (i); f->getName() == "VST3")
                        static_cast<juce::PluginListComponent*> (list)->scanFor (*f);
            };
            page->top = scan;
            page->main = list;
            page->addAndMakeVisible (scan);
            page->addAndMakeVisible (list);
            addTab ("Plugins", Theme::panel, page, true);
            addTab ("Recording", Theme::panel, new OptionsPage (s, props, true), true);
            addTab ("General", Theme::panel, new OptionsPage (s, props, false), true);
            addTab ("Shortcuts", Theme::panel, new ShortcutsPage(), true);
            setCurrentTabIndex (juce::jlimit (0, getNumTabs() - 1, startTab));
            setSize (760, 580);
        }
    };
}

namespace Dialogs
{
void showExport (Session& s, juce::Component* centreAround)
{
    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = "Export";
    o.dialogBackgroundColour = Theme::panel;
    o.content.setOwned (new ExportPanel (s));
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.componentToCentreAround = centreAround;
    o.launchAsync();
}

void showTempoEditor (Session& s, double beat, bool isNew, juce::Rectangle<int> screenArea, std::function<void()> onDone)
{
    juce::CallOutBox::launchAsynchronously (std::make_unique<TempoPanel> (s, beat, isNew, std::move (onDone)), screenArea, nullptr);
}

juce::Component* createSettings (Session& s, juce::PropertiesFile& props, int startTab)
{
    return new SettingsTabs (s, props, startTab);
}

void applyEngineSettings (te::Engine& engine, juce::PropertiesFile& props)
{
    AudioSetup::applyInputPrefs (engine, props);
}
}
