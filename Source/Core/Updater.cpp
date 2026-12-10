#include "Updater.h"

#if ! JUCE_WINDOWS
 #include <unistd.h>
 #include <signal.h>
#endif

namespace Updater
{
bool restartWhenClosed = false;
std::function<void()> onRestartRequested;

namespace
{
    const char* releasesApi = "https://api.github.com/repos/Extricl4/DAW/releases/latest";
    const char* restartFlag = "--after-update=";

   #if JUCE_WINDOWS
    const char* assetName = "ObsidianDAW-windows.zip";
   #else
    const char* assetName = nullptr;                   // only Windows builds are published
   #endif

    juce::CriticalSection lock;                        // the status is written by the worker, read on the message thread
    Status current;

    struct Broadcaster : juce::ChangeBroadcaster {};
    Broadcaster& broadcaster()                         { static Broadcaster b; return b; }

    void set (const Status& s)
    {
        { const juce::ScopedLock sl (lock); current = s; }
        broadcaster().sendChangeMessage();             // delivered on the message thread
    }

    juce::String env (const char* name)                { return juce::SystemStats::getEnvironmentVariable (name, {}); }

    juce::File appFile()                               { return juce::File::getSpecialLocation (juce::File::currentExecutableFile); }
    juce::File oldFile()                               { auto exe = appFile(); return exe.getSiblingFile (exe.getFileNameWithoutExtension() + ".old"); }
    juce::File stageFolder()                           { return appFile().getSiblingFile (".obsidian-update"); }

    struct Release { int build = -1; juce::String zipUrl, pageUrl; juce::int64 size = 0; };

    Release latest()
    {
        Release r;
        if (auto b = env ("OBSIDIAN_TEST_UPDATE_BUILD"); b.isNotEmpty())    // tests: a release on this computer
        {
            r.build = b.getIntValue();
            r.zipUrl = env ("OBSIDIAN_TEST_UPDATE_ZIP");
            return r;
        }
        int code = 0;
        auto stream = juce::URL (releasesApi).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                                     .withConnectionTimeoutMs (10000).withStatusCode (&code));
        if (stream == nullptr || code >= 400)
            return r;
        auto json = juce::JSON::parse (stream->readEntireStreamAsString());
        auto tag = json.getProperty ("tag_name", {}).toString();
        if (! tag.startsWith ("build-"))
            return r;
        r.build = tag.fromFirstOccurrenceOf ("build-", false, false).getIntValue();
        r.pageUrl = json.getProperty ("html_url", {}).toString();
        if (auto* assets = json.getProperty ("assets", {}).getArray(); assets != nullptr && assetName != nullptr)
            for (auto& a : *assets)
                if (a.getProperty ("name", {}).toString() == assetName)
                {
                    r.zipUrl = a.getProperty ("browser_download_url", {}).toString();
                    r.size = (juce::int64) a.getProperty ("size", 0);
                }
        return r;
    }

    juce::String download (const Release& r, const juce::File& to, juce::Thread& thread)
    {
        to.deleteFile();
        if (juce::File::isAbsolutePath (r.zipUrl))                            // tests
            return juce::File (r.zipUrl).copyFileTo (to) ? juce::String() : juce::String ("the test file couldn't be copied");

        int code = 0;
        auto in = juce::URL (r.zipUrl).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                              .withConnectionTimeoutMs (15000).withNumRedirectsToFollow (8).withStatusCode (&code));
        if (in == nullptr || code >= 400)
            return "the update server didn't answer";
        const auto total = r.size > 0 ? r.size : in->getTotalLength();
        juce::FileOutputStream out (to);
        if (! out.openedOk())
            return "it couldn't be saved in the temporary folder";
        juce::HeapBlock<char> buf (1 << 16);
        juce::int64 got = 0;
        int lastPct = -1;
        while (! in->isExhausted())
        {
            if (thread.threadShouldExit())
                return "stopped";
            auto n = in->read (buf.get(), 1 << 16);
            if (n < 0) return "the download broke off";
            if (n == 0) { if (in->isExhausted()) break; juce::Thread::sleep (10); continue; }
            if (! out.write (buf.get(), (size_t) n)) return "the disk is full";
            got += n;
            const int pct = total > 0 ? (int) (got * 100 / total) : 0;
            if (pct != lastPct)
            {
                lastPct = pct;
                Status s; { const juce::ScopedLock sl (lock); s = current; }
                s.percent = juce::jlimit (0, 99, pct);
                set (s);
            }
        }
        out.flush();
        if (total > 0 && got != total)
            return "the download is incomplete";
        return {};
    }

    struct Worker : juce::Thread
    {
        explicit Worker (bool asked) : juce::Thread ("Updater"), userAsked (asked) {}
        ~Worker() override { stopThread (15000); }
        bool userAsked;

        void run() override
        {
            if (! userAsked && wait (5000))           // let the app finish starting first
                return;
            if (threadShouldExit()) return;
            set ({ State::checking });
            auto rel = latest();
            if (threadShouldExit()) return;
            if (rel.build < 0)                         { set ({ State::failed, -1, 0, "Couldn't reach the update server" }); return; }
            if (rel.build <= thisBuild())              { set ({ State::upToDate, rel.build }); return; }
            if (rel.zipUrl.isEmpty())                  { set ({ State::cantInstall, rel.build, 0, "There's no download for this computer", rel.pageUrl }); return; }

            set ({ State::downloading, rel.build, 0, {}, rel.pageUrl });
            auto zip = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ObsidianDAW-update-" + juce::String (rel.build) + ".zip");
            auto err = download (rel, zip, *this);
            if (threadShouldExit()) { zip.deleteFile(); return; }
            if (err.isNotEmpty())                      { zip.deleteFile(); set ({ State::failed, rel.build, 0, "The download didn't finish: " + err, rel.pageUrl }); return; }

            auto why = install (zip);
            zip.deleteFile();
            if (why.isNotEmpty())                      { set ({ State::cantInstall, rel.build, 0, why, rel.pageUrl }); return; }
            set ({ State::installed, rel.build, 100, {}, rel.pageUrl });
        }
    };
    std::unique_ptr<Worker> worker;
}

int thisBuild()
{
    if (auto b = env ("OBSIDIAN_TEST_THIS_BUILD"); b.isNotEmpty()) return b.getIntValue();
    const juce::String mine (APP_BUILD);
    return mine.isNotEmpty() ? mine.getIntValue() : -1;
}

void start (bool userAsked)
{
    if (thisBuild() < 0)
        return;
    if (worker != nullptr && worker->isThreadRunning())
        return;
    if (status().state == State::installed)            // already done: it starts with the next restart
        return;
    worker = std::make_unique<Worker> (userAsked);
    worker->startThread (juce::Thread::Priority::low);
}

Status status()
{
    const juce::ScopedLock sl (lock);
    return current;
}

juce::ChangeBroadcaster& events()                      { return broadcaster(); }

void stop()
{
    worker.reset();                                    // a download in progress stops; nothing is half-installed
}

juce::String install (const juce::File& zipFile)
{
    auto exe = appFile();
    auto dir = exe.getParentDirectory();
    if (! dir.hasWriteAccess())
        return "the app's folder can't be written to (" + dir.getFullPathName() + "). Download it from the release page instead.";

    // unpack next to the app (so the files move instead of copying)
    auto stage = stageFolder();
    stage.deleteRecursively();
    if (! stage.createDirectory())
        return "the app's folder can't be written to";
    {
        juce::ZipFile zip (zipFile);
        if (zip.getNumEntries() == 0) { stage.deleteRecursively(); return "the download is damaged"; }
        auto r = zip.uncompressTo (stage, true);
        if (r.failed()) { stage.deleteRecursively(); return "the download couldn't be unpacked (" + r.getErrorMessage() + ")"; }
    }
    auto fresh = stage.getChildFile (exe.getFileName());
    if (! fresh.existsAsFile())
        for (auto& f : stage.findChildFiles (juce::File::findFiles, true, exe.getFileName()))
            fresh = f;
    if (! fresh.existsAsFile() || fresh.getSize() < 1024 * 1024)
    {
        stage.deleteRecursively();
        return "the download has no app in it";
    }

    // this program steps aside (Windows allows renaming a running program), the new one takes its name
    auto old = oldFile();
    if (old.exists() && ! old.deleteFile())
        old = old.getNonexistentSibling (false);
    if (! exe.moveFileTo (old))
    {
        stage.deleteRecursively();
        return "the app couldn't be moved aside (is it on a read-only drive?)";
    }
    if (! fresh.moveFileTo (exe))
    {
        old.moveFileTo (exe);                          // put it back as it was
        stage.deleteRecursively();
        return "the new version couldn't be put in place";
    }
   #if ! JUCE_WINDOWS
    exe.setExecutePermission (true);
   #endif
    // the rest of the release (the README) replaces what's there
    for (auto& f : stage.findChildFiles (juce::File::findFiles, false))
        f.moveFileTo (dir.getChildFile (f.getFileName()));
    stage.deleteRecursively();
    return {};
}

void finishPrevious()
{
    auto exe = appFile();
    for (auto& f : exe.getParentDirectory().findChildFiles (juce::File::findFiles, false, exe.getFileNameWithoutExtension() + ".old*"))
        f.deleteFile();                                 // still running (just restarted)? then next time
    stageFolder().deleteRecursively();
}

bool restart (const juce::File& projectToOpen)
{
    auto exe = appFile();
    if (! exe.existsAsFile())
        return false;
   #if JUCE_WINDOWS
    const juce::String me ("0");                        // Windows: the old copy is known to have closed when its file can be deleted
   #else
    const juce::String me ((int) getpid());
   #endif
    juce::StringArray args { exe.getFullPathName(), restartFlag + me };
    if (projectToOpen.existsAsFile())
        args.add (projectToOpen.getFullPathName());
    juce::ChildProcess p;
    return p.start (args, 0);
}

bool isRestartCommand (const juce::String& commandLine)
{
    return commandLine.contains (restartFlag);
}

void runRestart (const juce::String& commandLine)
{
    // wait (up to half a minute) for the copy that asked for the restart to close, so the audio interface and the
    // settings are free, then start the app the normal way
   #if JUCE_WINDOWS
    for (int i = 0; i < 150; ++i)
    {
        auto old = oldFile();
        if (! old.exists() || old.deleteFile()) break;
        juce::Thread::sleep (200);
    }
   #else
    const int pid = commandLine.fromFirstOccurrenceOf (restartFlag, false, false).getIntValue();
    for (int i = 0; i < 150 && pid > 0 && kill (pid, 0) == 0; ++i)
        juce::Thread::sleep (200);
    oldFile().deleteFile();
   #endif
    juce::StringArray args { appFile().getFullPathName() };
    auto rest = commandLine.fromFirstOccurrenceOf (restartFlag, false, false).fromFirstOccurrenceOf (" ", false, false).trim().unquoted();
    if (juce::File::isAbsolutePath (rest) && juce::File (rest).existsAsFile())
        args.add (rest);
    juce::ChildProcess p;
    p.start (args, 0);
}
}
