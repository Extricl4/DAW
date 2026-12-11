#include "UI/MainComponent.h"
#include <BinaryData.h>
#include "UI/PluginWindows.h"
#include "UI/Dialogs.h"
#include "Core/AudioSetup.h"
#include "Core/Updater.h"
#include "Core/MonoPlugin.h"
#include "Core/CentrePlugin.h"
#include "Core/PluginGuard.h"
#include "Core/Headroom.h"
#include "Core/CrashReport.h"
#include "Stock/StockPlugins.h"

int runSelfTest (te::Engine&, juce::PropertiesFile&);
void startStressTest (MainComponent&, Session&, const juce::String& commandLine);
void startBench (MainComponent&, Session&);
void startUITest (MainComponent&, Session&);
void makeDemoProject (Session&);

namespace
{
    juce::File crashLogFile, runningFlag;
    struct AliveTimer : juce::Timer { void timerCallback() override { CrashReport::alive(); } };   // (the freeze watch)
    std::unique_ptr<AliveTimer> aliveTimer;       // (made once the app runs: a timer can't exist before that)

    // If the app crashes: a short report of where, then the project as it is in memory goes to its backup
    // file, which is offered the next time it starts.
    // (crashes are written down by CrashReport: see Core/CrashReport.h)
}

class MainWindow : public juce::DocumentWindow
{
public:
    // showNow false: the window waits (the start window is shown first, on its own) until reveal()
    MainWindow (Session& s, juce::PropertiesFile& p, bool showNow)
        : juce::DocumentWindow (APP_NAME, Theme::bg, juce::DocumentWindow::allButtons, showNow), props (p)   // waiting: not on the screen at all yet
    {
        setUsingNativeTitleBar (true);
        setIcon (Theme::appIcon());                // the Obsidian gem
        auto* mc = new MainComponent (s, p);
        mc->setTitle = [this] (const juce::String& t) { if (getName() != t) setName (t); };
        mc->revealWindow = [this] { reveal(); };
        setContentOwned (mc, false);
        main = mc;
        setResizable (true, false);
        setResizeLimits (900, 560, 10000, 10000);
        if (showNow)
            reveal();
    }

    void reveal()
    {
        if (revealed) return;
        revealed = true;
        if (! isOnDesktop())
            addToDesktop (getDesktopWindowStyleFlags());     // it waited behind the start window: now it gets its own window
        auto saved = props.getValue ("window");
        if (saved.isEmpty() || ! restoreWindowStateFromString (saved))
        {
            centreWithSize (1440, 900);
            setFullScreen (true);              // start maximised the first time
        }
        fitOnScreen();
        setVisible (true);
        toFront (true);
        if (main != nullptr) main->grabKeyboardFocus();
    }

    // A saved place that hangs off the screen (a bigger screen before, another screen unplugged, scaling changed)
    // is pulled in and shrunk to fit, so nothing at the edges (the Stereo Out strip, the side panel) is cut off.
    void fitOnScreen()
    {
        if (isFullScreen() || isMinimised()) return;
        auto b = getBounds();
        auto* peer = getPeer();
        if (peer != nullptr)
            if (auto f = peer->getFrameSizeIfPresent()) f->addTo (b);
        const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (b);
        if (d == nullptr) return;
        const auto area = d->userArea;
        if (area.isEmpty() || area.contains (b)) return;
        b.setSize (juce::jmin (b.getWidth(), area.getWidth()), juce::jmin (b.getHeight(), area.getHeight()));
        b.setPosition (juce::jlimit (area.getX(), area.getRight() - b.getWidth(), b.getX()),
                       juce::jlimit (area.getY(), area.getBottom() - b.getHeight(), b.getY()));
        if (peer != nullptr)
            if (auto f = peer->getFrameSizeIfPresent()) f->subtractFrom (b);
        setBounds (b);
    }

    ~MainWindow() override
    {
        if (revealed)
            props.setValue ("window", getWindowStateAsString());
    }

    void closeButtonPressed() override       { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    // keys that reach the window itself (nothing inside has the keyboard) still work as shortcuts
    bool keyPressed (const juce::KeyPress& k) override
    {
        if (main != nullptr && main->keyPressed (k)) { main->reclaimKeyboard(); return true; }
        return juce::DocumentWindow::keyPressed (k);
    }
    void activeWindowStatusChanged() override
    {
        juce::DocumentWindow::activeWindowStatusChanged();
        if (isActiveWindow() && main != nullptr)
            main->reclaimKeyboard();
    }
    MainComponent* main = nullptr;

private:
    juce::PropertiesFile& props;
    bool revealed = false;
};

// Engine choices that matter for sound and stability.
class AppEngineBehaviour : public te::EngineBehaviour
{
public:
    bool canScanPluginsOutOfProcess() override             { return true; }     // a crashing plugin can't take the app down during a scan
    ClipDefaults getClipDefaults() override
    {
        ClipDefaults d;
        d.resamplingQuality = te::ResamplingQuality::sincBest;                     // best quality when a file's rate differs from the project's
        return d;
    }
    bool autoInitialiseDeviceManager() override            { return true; }

    // A few audio threads are plenty for a home studio, and each extra one costs CPU at every block, even when
    // stopped (the engine keeps running for meters and monitoring). The engine's default is one per core: 32 on an i9.
    int getNumberOfCPUsToUseForAudio() override            { return juce::jlimit (1, 5, juce::SystemStats::getNumPhysicalCpus() - 1); }

    // safe start: plugins stay in the project (their settings are kept) but aren't loaded
    bool loadPlugins = true;
    bool shouldLoadPlugin (te::ExternalPlugin& p) override  { return loadPlugins && p.edit.shouldLoadPlugins(); }
};

class App : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override       { return APP_NAME; }
    const juce::String getApplicationVersion() override    { return "0.1.0"; }
    // One window at a time, except for the plugin scanner: that is this app started again in the background
    // (one plugin per run, so a broken plugin can't crash the app). Refusing it made every scan find nothing.
    bool moreThanOneInstanceAllowed() override
    {
        const auto args = getCommandLineParameters();
        if (args.contains ("--uitest") || args.contains ("--selftest") || args.contains ("--bench") || args.contains ("--demo") || args.contains ("--stocktest")
            || args.contains ("--mixmaptest"))
            return true;                                                     // the tests can run beside the app (and each other)
        if (juce::SystemStats::getEnvironmentVariable ("OBSIDIAN_TEST_NO_SCAN_HELPER", {}).isNotEmpty())
            return false;                                                    // tests: act like builds up to 7 (the helper can't start)
        return getCommandLineParameters().contains ("--PluginScan:")       // the engine's scanner (PluginScanHelpers::commandLineUID)
            || Updater::isRestartCommand (getCommandLineParameters());     // the new version, started by the old one as it closes
    }

    void initialise (const juce::String& commandLine) override
    {
        if (te::PluginManager::startChildProcessPluginScan (commandLine))
            return;                                                // this copy of the app was started only to scan plugins

        if (Updater::isRestartCommand (commandLine))
        {
            Updater::runRestart (commandLine);                     // just updated: waits for the old copy to close, starts the app
            quit();
            return;
        }

        // The app used to be called "MyDAW": its settings (audio interface, scanned plugins, recent projects) come along.
        {
            auto appData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
           #if JUCE_MAC
            appData = appData.getChildFile ("Application Support");
           #endif
            auto oldDir = appData.getChildFile ("MyDAW"), newDir = appData.getChildFile (APP_NAME);
            if (oldDir.isDirectory() && ! newDir.exists() && oldDir.copyDirectoryTo (newDir))
                for (auto& f : newDir.findChildFiles (juce::File::findFiles, false, "MyDAW*"))
                    f.moveFileTo (newDir.getChildFile (juce::String (APP_NAME) + f.getFileName().fromFirstOccurrenceOf ("MyDAW", false, false)));
        }

        juce::PropertiesFile::Options o;
        o.applicationName = APP_NAME;
        o.filenameSuffix = "settings";
        o.folderName = APP_NAME;
        o.osxLibrarySubFolder = "Application Support";
        props = std::make_unique<juce::PropertiesFile> (o);

        // the build machine's update test: put the program from a zip in place of this one (as an update does), or
        // (=check) see that the next start cleans up after it
        if (commandLine.contains ("--updatetest="))
        {
            auto arg = commandLine.fromFirstOccurrenceOf ("--updatetest=", false, false).upToFirstOccurrenceOf (" --", false, false).trim().unquoted();
            auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
            auto old = exe.getSiblingFile (exe.getFileNameWithoutExtension() + ".old");
            juce::String report;
            bool ok = false;
            if (arg == "check")
            {
                Updater::finishPrevious();
                ok = ! old.exists();
                report << (ok ? "PASS  the old program was removed on the next start\n" : "FAIL  the old program is still there\n");
            }
            else
            {
                auto zip = juce::File::getCurrentWorkingDirectory().getChildFile (arg);
                auto why = Updater::install (zip);
                ok = why.isEmpty() && exe.existsAsFile() && old.existsAsFile() && exe.getSiblingFile ("UPDATE-MARKER.txt").existsAsFile();
                report << (ok ? "PASS  the new program is in place, the running one stepped aside\n"
                              : "FAIL  " + (why.isNotEmpty() ? why : juce::String ("files missing after the update")) + "\n");
            }
            std::cout << report << std::flush;
            juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ObsidianDAW-updatetest.txt").replaceWithText (report);
            setApplicationReturnValue (ok ? 0 : 1);
            quit();
            return;
        }

        // what the last update left behind (the old program), and a note if this build is new here
        Updater::finishPrevious();
        if (const int lastRun = props->getIntValue ("lastRunBuild", -1), mine = Updater::thisBuild(); mine > 0 && lastRun != mine)
        {
            if (lastRun > 0 && mine > lastRun)
                updatedNote = juce::String (APP_NAME) + " was updated to build " + juce::String (mine) + ".\n\n";
            props->setValue ("lastRunBuild", mine);
        }

        auto settingsDir = props->getFile().getParentDirectory();
        settingsDir.createDirectory();
        crashLogFile = settingsDir.getChildFile ("CrashLog.txt");
        runningFlag = settingsDir.getChildFile ("Starting.txt");
        // crash and freeze reports: one file each in Documents/Obsidian DAW/Crash reports, the newest also in CrashLog.txt
        CrashReport::setup (juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (APP_NAME).getChildFile ("Crash reports"),
                            crashLogFile,
                            juce::String (APP_NAME) + " " + (Updater::thisBuild() > 0 ? "build " + juce::String (Updater::thisBuild()) : juce::String ("development build")),
                            [] { Session::emergencySave(); });
        CrashReport::install();
        const bool quietRun = commandLine.contains ("--uitest") || commandLine.contains ("--stress") || commandLine.contains ("--bench")
                           || commandLine.contains ("--selftest") || commandLine.contains ("--demo") || commandLine.contains ("--stocktest")
                           || commandLine.contains ("--mixmaptest");
        if (! quietRun || commandLine.contains ("--freezewatch"))
        {
            CrashReport::watchForFreezes (10);
            aliveTimer = std::make_unique<AliveTimer>();
            aliveTimer->startTimer (250);
        }
        juce::LookAndFeel::setDefaultLookAndFeel (&startupLook);

        auto ui = std::make_unique<AppUIBehaviour>();
        auto* uiPtr = ui.get();
        auto eb = std::make_unique<AppEngineBehaviour>();
        auto* behaviour = eb.get();
        engine = std::make_unique<te::Engine> (APP_NAME, std::move (ui), std::move (eb));
        engine->getPluginManager().createBuiltInType<MonoPlugin>();    // the tracks' mono switch
        engine->getPluginManager().createBuiltInType<CentrePlugin>();  // one-sided sound kept in the middle
        engine->getPluginManager().createBuiltInType<HeadroomPlugin>(); // the faders' last 6 dB (up to +12)
        // Obsidian's own plugins (EQ, compressor, reverb, delay...): a plugin format of their own, listed like VST3s
        StockPlugins::install (engine->getPluginManager().pluginFormatManager, engine->getPluginManager().knownPluginList);
        // the metronome: a woodblock-like click, and a clear higher note on beat 1 (written next to the settings)
        {
            auto dir = props->getFile().getParentDirectory().getChildFile ("Metronome");
            dir.createDirectory();
            auto put = [&] (const char* name, const void* data, int size, bool accent)
            {
                auto f = dir.getChildFile (name);
                if (f.getSize() != size)
                    f.replaceWithData (data, (size_t) size);
                // the engine reads these settings each time it starts playing
                auto id = accent ? te::SettingID::clickTrackSampleBig : te::SettingID::clickTrackSampleSmall;
                if (engine->getPropertyStorage().getProperty (id).toString() != f.getFullPathName())
                    engine->getPropertyStorage().setProperty (id, f.getFullPathName());
            };
            put ("click-2.wav", BinaryData::metronomeclick_wav, BinaryData::metronomeclick_wavSize, false);
            put ("accent-2.wav", BinaryData::metronomeaccent_wav, BinaryData::metronomeaccent_wavSize, true);
        }

        if (! props->getBoolValue ("scanFixed", false))
        {
            // builds up to 7 stopped the plugin scanner's helper, so every plugin scanned then was marked as failed
            engine->getPluginManager().knownPluginList.clearBlacklistedFiles();
            props->getFile().getSiblingFile ("PluginScanCrashes.txt").deleteFile();
            props->setValue ("scanFixed", true);
        }
        te::setDefaultPanLaw (te::PanLaw3dBCenter);                // constant power: a sound keeps its loudness when panned

        // Inputs as single channels (Input 1, Input 2...) at 24-bit (or 32-bit float) - kept that way after device changes.
        audio = std::make_unique<AudioSetup> (*engine, *props);
        AudioSetup::applyInputPrefs (*engine, *props);

        if (commandLine.contains ("--selftest"))
        {
            setApplicationReturnValue (runSelfTest (*engine, *props));
            quit();
            return;
        }

        // the build machine's check of the stock plugins: each loads, sounds clean at every setting, saves and reloads
        if (commandLine.contains ("--stocktest"))
        {
            juce::String report;
            const int fails = StockPlugins::runTests (report);
            std::cout << report << std::flush;
            juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ObsidianDAW-stocktest.txt").replaceWithText (report);
            setApplicationReturnValue (fails == 0 ? 0 : 1);
            quit();
            return;
        }

        // the build machine's check of the Mix Map: its measuring, where tracks land, and pictures of it
        if (commandLine.contains ("--mixmaptest"))
        {
            setApplicationReturnValue (MixMap::runTest (*engine, *props));
            quit();
            return;
        }

        // The build machine's plugin-scan test: scan one folder (with the same scanner as Settings > Plugins), report, quit.
        if (commandLine.contains ("--scantest="))
        {
            auto folder = commandLine.fromFirstOccurrenceOf ("--scantest=", false, false).upToFirstOccurrenceOf (" --", false, false).trim().unquoted();
            props->setValue ("pluginFolders", juce::File::getCurrentWorkingDirectory().getChildFile (folder).getFullPathName());
            engine->getPluginManager().knownPluginList.clear();
            engine->getPluginManager().knownPluginList.clearBlacklistedFiles();
            Dialogs::scanPlugins (*engine, *props);
            scanTest = std::make_unique<ScanTest> (*engine, *props, [this] (int code) { setApplicationReturnValue (code); quit(); });
            return;
        }

        // Your audio interface: picks its ASIO driver on the first run, reopens it if something else had it.
        audio->openPreferred();

        session = std::make_unique<Session> (*engine, *props);
        session->audio = audio.get();
        session->startupNote << updatedNote;
        uiPtr->currentEdit = [this] { return session != nullptr ? &session->edit() : nullptr; };

        // Open whatever was given on the command line, else the last project, else a new one.
        auto arg = commandLine.unquoted().trim();
        juce::File toOpen = juce::File::isAbsolutePath (arg) ? juce::File (arg) : juce::File();
        if (! toOpen.existsAsFile()) toOpen = session->lastProject();
        if (! props->getBoolValue ("openLast", false) && ! juce::File::isAbsolutePath (arg))
        {
            // each start is a new, empty project (File > Open recent has the others), except when the app closed
            // badly in the last one: then it's opened, to offer the backup or opening it without plugins
            auto backup = toOpen.withFileExtension ("autosave" + juce::String (te::editFileSuffix));
            const bool endedBadly = toOpen.existsAsFile()
                && ((runningFlag.existsAsFile() && juce::File (runningFlag.loadFileAsString().trim()) == toOpen)
                    || (backup.existsAsFile() && backup.getLastModificationTime() > toOpen.getLastModificationTime()));
            if (! endedBadly)
                toOpen = juce::File();
        }

        // a plugin that was loading when the app stopped last time: adding it again asks first
        const auto stuckPlugin = PluginGuard::setup (crashLogFile.getParentDirectory(), *props);

        // a crash (or a freeze it never came back from) last time
        if (crashLogFile.existsAsFile() && crashLogFile.getLastModificationTime().toMilliseconds() > props->getValue ("crashSeen").getLargeIntValue())
        {
            props->setValue ("crashSeen", juce::String (crashLogFile.getLastModificationTime().toMilliseconds()));
            props->saveIfNeeded();
            const auto text = crashLogFile.loadFileAsString();
            if (! text.contains ("It came back by itself"))
                session->startupNote << APP_NAME << (text.contains (": freeze ") ? " stopped responding" : " crashed") << " last time"
                                     << (stuckPlugin.isNotEmpty() ? " while loading " + stuckPlugin : juce::String()) << ". A report was saved here:\n"
                                     << crashLogFile.getFullPathName() << "\n\n";
        }

        if (commandLine.contains ("--demo"))
        {
            session->newProject();
            makeDemoProject (*session);
            if (commandLine.contains ("--demofolder"))          // (screenshots: a folder and some colours)
            {
                auto tr = session->tracks();
                if (tr.size() >= 3)
                {
                    tr[0]->setColour (Theme::trackColours[0]);
                    tr[1]->setColour (Theme::trackColours[6]);
                    if (auto* f = session->newFolderWith ({ tr[0], tr[1] }))
                    {
                        session->renameTrack (*f, "Guitars");
                        f->setColour (Theme::trackColours[7]);
                    }
                }
                session->edit().getUndoManager().clearUndoHistory();
            }
        }
        else if (commandLine.contains ("--stress") || commandLine.contains ("--bench") || commandLine.contains ("--uitest"))
        {
            session->newProject();
            if (! commandLine.contains ("--stress"))
            {
                session->addTrack (TrackKind::audio);        // the UI test and the bench start from one audio track
                session->edit().getUndoManager().clearUndoHistory();
            }
        }
        else
        {
            // Safe start: last time the app closed while opening this project (a plugin, most likely).
            bool openIt = toOpen.existsAsFile();
            if (openIt && props->getBoolValue ("safeStart", true)          // Settings > Plugins: "Keep the project safe if a plugin crashes"
                && runningFlag.existsAsFile() && juce::File (runningFlag.loadFileAsString().trim()) == toOpen)
            {
                auto r = juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::WarningIcon, APP_NAME + juce::String (" didn't start properly last time"),
                            "It closed while opening \"" + toOpen.getFileNameWithoutExtension() + "\". A plugin in that project is the most likely cause.\n\n"
                            "Open without plugins: the project opens with its plugins switched off (their settings are kept), "
                            "so you can remove the one that causes trouble.",
                            "Open without plugins", "Open normally", "New project", nullptr, nullptr);
                if (r == 1) { behaviour->loadPlugins = false; session->pluginsOff = true; }
                if (r == 0) openIt = false;
            }
            runningFlag.replaceWithText (openIt ? toOpen.getFullPathName() : juce::String());

            // after a crash the backup is newer than the project: offer it
            auto backup = toOpen.withFileExtension ("autosave" + juce::String (te::editFileSuffix));
            bool opened = false;
            if (openIt && backup.existsAsFile() && backup.getLastModificationTime() > toOpen.getLastModificationTime())
                if (juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Recover unsaved changes?",
                        "\"" + toOpen.getFileNameWithoutExtension() + "\" was not closed properly. Open the copy with the latest changes?\n\n"
                        "(The last saved version is kept next to it as \"before-recovery\".)", "Recover", "Open last saved", nullptr, nullptr))
                    opened = session->openRecovered (toOpen);
            if (! opened && openIt)
            {
                opened = session->open (toOpen);
                if (! opened)
                    session->startupNote << "\"" << toOpen.getFileNameWithoutExtension() << "\" couldn't be opened: " << session->lastError
                                         << "\nThe file was left as it is. A new project was started instead.\n\n";
            }
            if (! opened)
                session->newProject();
            if (session->pluginsOff)
                session->startupNote << "Plugins are switched off for this session. Remove the one that causes trouble, save, then restart "
                                     << APP_NAME << " to load the rest.\n\n";
        }

        // the start window (like Cubase's Hub) comes first, on its own, when the app starts with a new, empty project;
        // the main window opens once you've picked something (or closed it)
        const bool testRun = commandLine.contains ("--uitest") || commandLine.contains ("--stress") || commandLine.contains ("--bench")
                          || commandLine.contains ("--demo") || commandLine.contains ("--selftest") || commandLine.contains ("--scantest");
        const bool startWindowFirst = (! testRun && session->isFresh() && session->startupNote.isEmpty() && props->getBoolValue ("showStartWindow", true))
                                   || commandLine.contains ("--startfirst");
        window = std::make_unique<MainWindow> (*session, *props, ! startWindowFirst);
        if (startWindowFirst)
            juce::MessageManager::callAsync ([this] { if (window != nullptr && window->main != nullptr) window->main->showStartWindow(); });

        if (commandLine.contains ("--freezetest"))         // for testing the freeze report: the main thread stuck for 14 s, then back
            juce::Timer::callAfterDelay (1500, [] { CrashReport::Doing d ("Testing a freeze"); juce::Thread::sleep (14000); });
        if (commandLine.contains ("--crashtest"))          // for testing the crash report and the backup
            juce::Timer::callAfterDelay (2500, [] { volatile int* p = nullptr; *p = 1; });

        if (commandLine.contains ("--bench") && window->main != nullptr)
            startBench (*window->main, *session);

        if (commandLine.contains ("--uitest") && window->main != nullptr)
            startUITest (*window->main, *session);

        if (commandLine.contains ("--stress") && window->main != nullptr)
            startStressTest (*window->main, *session, commandLine);

        // the first start with no plugins known: look for them by itself (once; Settings > Plugins can do it again)
        const bool testing = commandLine.contains ("--uitest") || commandLine.contains ("--stress") || commandLine.contains ("--bench") || commandLine.contains ("--demo");

        // updates: looked for a few seconds after starting, downloaded and installed by themselves (Settings > Updates)
        if (! testing && props->getBoolValue ("autoUpdate", true))
            Updater::start (false);
        if (! testing && ! props->getBoolValue ("autoScanned", false))
        {
            bool any = false;
            for (auto& d : engine->getPluginManager().knownPluginList.getTypes())
                if (d.pluginFormatName == "VST3") { any = true; break; }
            props->setValue ("autoScanned", true);
            if (! any)
                juce::Timer::callAfterDelay (1500, [this] { if (engine != nullptr && props != nullptr) Dialogs::scanPlugins (*engine, *props); });
        }

        if (commandLine.contains ("--startwindow"))          // (screenshots: over the open window)
            juce::MessageManager::callAsync ([this] { if (window != nullptr && window->main != nullptr) window->main->showStartWindow(); });

        // it started: a later crash isn't a start-up problem (that's handled by the backup instead)
        juce::Timer::callAfterDelay (15000, [] { runningFlag.deleteFile(); });
    }

    void shutdown() override
    {
        aliveTimer.reset();
        CrashReport::stopWatching();
        runningFlag.deleteFile();
        if (session != nullptr) session->autosaveFile().deleteFile();   // closed properly: the backup isn't needed
        const auto project = session != nullptr ? session->getFile() : juce::File();
        Updater::stop();
        scanTest.reset();
        if (engine != nullptr) Dialogs::stopPluginScan (*engine);
        window.reset();
        session.reset();
        audio.reset();
        engine.reset();
        if (props != nullptr) props->saveIfNeeded();
        props.reset();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        if (Updater::restartWhenClosed)
            Updater::restart (project);                     // "Restart now": the new version opens the same project
    }

    void systemRequestedQuit() override
    {
        if (AppUIBehaviour::rendering)
        {
            juce::Timer::callAfterDelay (250, [] { if (auto* app = juce::JUCEApplication::getInstance()) app->systemRequestedQuit(); });
            return;
        }
        if (window != nullptr && window->main != nullptr)
            window->main->whenSafeToDiscard ([] { quit(); });
        else
            quit();
    }

    // Started again while it's open (its icon clicked, a project double-clicked): this one comes to the front
    // instead, and opens the project if one was given (asking about unsaved changes first).
    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        if (window == nullptr || window->main == nullptr) return;
        auto arg = commandLine.unquoted().trim();
        juce::File f = juce::File::isAbsolutePath (arg) ? juce::File (arg) : juce::File();
        auto* mc = window->main;
        if (! mc->isStartWindowOpen())
        {
            window->reveal();
            if (window->isMinimised()) window->setMinimised (false);
            window->toFront (true);
        }
        else
            mc->showStartWindow();                               // (it's in front: it brings itself forward)
        if (f.existsAsFile() && f.hasFileExtension (te::editFileSuffix))
            mc->openFromOutside (f);
    }

    // An error that would otherwise close the app (usually from a plugin): note it, back up the project, carry on.
    void unhandledException (const std::exception* e, const juce::String& sourceFile, int line) override
    {
        juce::String what = e != nullptr ? juce::String (e->what()) : juce::String ("unknown error");
        crashLogFile.appendText (juce::Time::getCurrentTime().toString (true, true) + "  recovered from: " + what
                                 + " (" + juce::File (sourceFile).getFileName() + ":" + juce::String (line) + ")\n");
        Session::emergencySave();
    }

private:
    Theme::LookAndFeel startupLook;                // for the questions asked before the window opens
    std::unique_ptr<juce::PropertiesFile> props;
    std::unique_ptr<te::Engine> engine;
    juce::String updatedNote;                       // "updated to build N", shown once the window is up

    // --scantest: waits for the scan, then says what it found
    struct ScanTest : juce::Timer
    {
        ScanTest (te::Engine& e, juce::PropertiesFile& p, std::function<void (int)> f) : engine (e), props (p), done (std::move (f)) { startTimer (250); }
        void timerCallback() override
        {
            const bool timedOut = juce::Time::getMillisecondCounter() - started > 240000;
            if (Dialogs::pluginScanStatus().running && ! timedOut)
                return;
            stopTimer();
            juce::String report;
            report << "PLUGIN SCAN TEST (" << props.getValue ("pluginFolders") << ")\n";
            bool found = false;
            for (auto& d : engine.getPluginManager().knownPluginList.getTypes())
            {
                report << "  found: " << d.name << " (" << d.pluginFormatName << ", " << (d.isInstrument ? "instrument" : "effect") << ") " << d.fileOrIdentifier << "\n";
                if (d.name == "Obsidian Test Gain" && d.pluginFormatName == "VST3" && ! d.isInstrument) found = true;
            }
            for (auto& f : engine.getPluginManager().knownPluginList.getBlacklistedFiles())
                report << "  FAILED: " << f << "\n";
            report << (timedOut ? "TIMED OUT\n" : "") << (found ? "PASS  the test plugin was found\n" : "FAIL  the test plugin wasn't found\n");
            std::cout << report << std::flush;
            juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ObsidianDAW-scantest.txt").replaceWithText (report);
            done (found ? 0 : 1);
        }
        te::Engine& engine;
        juce::PropertiesFile& props;
        std::function<void (int)> done;
        const juce::uint32 started = juce::Time::getMillisecondCounter();
    };
    std::unique_ptr<ScanTest> scanTest;
    std::unique_ptr<AudioSetup> audio;
    std::unique_ptr<Session> session;
    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (App)
