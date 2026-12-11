#include "CrashReport.h"
#include <juce_events/juce_events.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <csignal>
#include <exception>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <dbghelp.h>
 #include <psapi.h>
 #include <tlhelp32.h>
 #include <stdlib.h>
 #pragma comment (lib, "dbghelp.lib")
#else
 #include <thread>
 #include <chrono>
 #include <cstdlib>
#endif

namespace CrashReport
{
namespace
{
    char doingText[256] = {};
    std::atomic<int> doingSet { 0 };
    juce::File folder, newest;
    juce::String title;
    void (*afterCrash)() = nullptr;
    std::atomic<bool> crashed { false };
    std::atomic<juce::uint32> lastAlive { 0 };

    juce::String doingLine()
    {
        return doingSet.load() ? "While: " + juce::String::fromUTF8 (doingText) + "\n" : juce::String();
    }

    void onCrash (void* exceptionPointers);
}

void doing (const juce::String& what)
{
    doingSet = 0;
    std::memset (doingText, 0, sizeof (doingText));
    what.copyToUTF8 (doingText, sizeof (doingText) - 1);
    doingSet = what.isNotEmpty() ? 1 : 0;
}

void setup (const juce::File& f, const juce::File& n, const juce::String& t, void (*after)())
{
    folder = f;
    newest = n;
    title = t;
    afterCrash = after;
}

juce::File write (const juce::String& kind, const juce::String& text)
{
    const auto now = juce::Time::getCurrentTime();
    juce::String report;
    report << title << ": " << kind.toLowerCase() << " " << now.toString (true, true, true, true) << "\n\n" << text;
    juce::File file;
    if (folder != juce::File())
    {
        folder.createDirectory();
        file = folder.getChildFile (kind + " " + now.formatted ("%Y-%m-%d %H.%M.%S") + ".txt");
        file.replaceWithText (report);
        // keep the last 30
        auto all = folder.findChildFiles (juce::File::findFiles, false, "*.txt");
        std::sort (all.begin(), all.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
        for (int i = 30; i < all.size(); ++i) all.getReference (i).deleteFile();
    }
    if (newest != juce::File())
        newest.replaceWithText (report + (file != juce::File() ? "\n(Also saved as " + file.getFullPathName() + ")\n" : juce::String()));
    return file;
}

#if JUCE_WINDOWS
namespace
{
    // the program file an address is in (the app, a plugin, a driver), and how far into it
    juce::String moduleOf (DWORD64 address, DWORD64& offset)
    {
        HMODULE mod = nullptr;
        if (GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                (LPCWSTR) address, &mod) && mod != nullptr)
        {
            wchar_t path[MAX_PATH] = {};
            GetModuleFileNameW (mod, path, MAX_PATH);
            offset = address - (DWORD64) mod;
            return juce::String (path);
        }
        offset = address;
        return "(unknown)";
    }

    juce::String hex (DWORD64 v)    { return "0x" + juce::String::toHexString ((juce::int64) v); }

    DWORD WINAPI endProcess (LPVOID ms)
    {
        Sleep ((DWORD) (uintptr_t) ms);
        TerminateProcess (GetCurrentProcess(), 3);
        return 0;
    }

    // The steps up a thread's stack from a register snapshot, with the system's own unwind tables (nothing is
    // allocated: this runs while the thread is paused, and it may hold a lock anything else would need).
    int unwind (CONTEXT ctx, DWORD64* pcs, int maxFrames)
    {
        int n = 0;
       #if defined (_M_X64)
        __try
        {
            while (n < maxFrames && ctx.Rip != 0)
            {
                pcs[n++] = ctx.Rip;
                DWORD64 imageBase = 0;
                auto* fn = RtlLookupFunctionEntry (ctx.Rip, &imageBase, nullptr);
                if (fn == nullptr)
                {
                    ctx.Rip = *reinterpret_cast<DWORD64*> (ctx.Rsp);    // a leaf function: it returns straight away
                    ctx.Rsp += 8;
                }
                else
                {
                    PVOID handlerData = nullptr;
                    DWORD64 establisher = 0;
                    RtlVirtualUnwind (UNW_FLAG_NHANDLER, imageBase, ctx.Rip, fn, &ctx, &handlerData, &establisher, nullptr);
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
       #else
        juce::ignoreUnused (ctx, pcs, maxFrames);
       #endif
        return n;
    }

    juce::String frames (const DWORD64* pcs, int n)
    {
        juce::String r;
        HANDLE process = GetCurrentProcess();
        // the symbol helper starts only when a report is written: nothing of it runs in the app (or near a
        // copy-protected plugin) before that
        static bool symbols = SymInitialize (process, nullptr, TRUE) != FALSE;
        juce::ignoreUnused (symbols);
        char symbolBuffer[sizeof (SYMBOL_INFO) + 256] = {};
        for (int i = 0; i < n; ++i)
        {
            DWORD64 o = 0;
            auto m = moduleOf (pcs[i], o);
            r << "  " << i << ": " << juce::File (m).getFileName() << " + " << hex (o);
            auto* sym = reinterpret_cast<SYMBOL_INFO*> (symbolBuffer);
            std::memset (symbolBuffer, 0, sizeof (symbolBuffer));
            sym->SizeOfStruct = sizeof (SYMBOL_INFO);
            sym->MaxNameLen = 255;
            DWORD64 disp = 0;
            if (SymFromAddr (process, pcs[i], &disp, sym))
                r << "  (" << sym->Name << " + " << hex (disp) << ")";
            r << "\n";
        }
        return r;
    }

    juce::String threadName (HANDLE h)
    {
        using GetDescription = HRESULT (WINAPI*) (HANDLE, PWSTR*);
        juce::String s;
        if (auto fn = (GetDescription) GetProcAddress (GetModuleHandleW (L"kernel32.dll"), "GetThreadDescription"))
        {
            PWSTR name = nullptr;
            if (SUCCEEDED (fn (h, &name)) && name != nullptr)
            {
                s = juce::String (name);
                LocalFree (name);
            }
        }
        return s;
    }

    juce::String loadedModules()
    {
        juce::String r;
        r << "\nLoaded (not from Windows):\n";
        HMODULE mods[512];
        DWORD needed = 0;
        if (K32EnumProcessModules (GetCurrentProcess(), mods, sizeof (mods), &needed))
        {
            const auto windowsDir = juce::File::getSpecialLocation (juce::File::windowsSystemDirectory).getParentDirectory();
            const size_t count = std::min<size_t> ((size_t) needed / sizeof (HMODULE), 512);
            for (size_t i = 0; i < count; ++i)
            {
                wchar_t path[MAX_PATH] = {};
                if (GetModuleFileNameW (mods[i], path, MAX_PATH) == 0) continue;
                juce::File f { juce::String (path) };
                if (! f.isAChildOf (windowsDir))
                    r << "  " << f.getFullPathName() << "  " << hex ((DWORD64) mods[i]) << "\n";
            }
        }
        return r;
    }

    DWORD mainThreadId = 0;

    // where every other thread of the app is right now (each paused for a moment while it's looked at)
    juce::String allThreads()
    {
        struct Seen { DWORD id; juce::String name; int n; DWORD64 pcs[48]; };
        std::vector<Seen> seen;
        seen.reserve (96);
        HANDLE snap = CreateToolhelp32Snapshot (TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE) return {};
        THREADENTRY32 te {};
        te.dwSize = sizeof (te);
        const DWORD me = GetCurrentThreadId(), pid = GetCurrentProcessId();
        if (Thread32First (snap, &te))
        {
            do
            {
                // only the main thread is paused and looked at: pausing every thread (a plugin's copy protection's
                // included) is more than a report is worth
                if (te.th32OwnerProcessID != pid || te.th32ThreadID == me || te.th32ThreadID != mainThreadId) continue;
                HANDLE h = OpenThread (THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
                if (h == nullptr) continue;
                Seen s;
                s.id = te.th32ThreadID;
                s.n = 0;
                if (SuspendThread (h) != (DWORD) -1)
                {
                    CONTEXT ctx {};
                    ctx.ContextFlags = CONTEXT_FULL;
                    if (GetThreadContext (h, &ctx))
                        s.n = unwind (ctx, s.pcs, 48);
                    ResumeThread (h);
                }
                s.name = threadName (h);
                CloseHandle (h);
                seen.push_back (s);
            }
            while (Thread32Next (snap, &te));
        }
        CloseHandle (snap);
        // the main thread first: that's the one that's stuck
        std::stable_sort (seen.begin(), seen.end(), [] (const Seen& a, const Seen& b) { return a.id == mainThreadId && b.id != mainThreadId; });
        juce::String r;
        for (auto& s : seen)
        {
            r << "\nThread " << (int) s.id << (s.id == mainThreadId ? " (the app's main thread)" : "")
              << (s.name.isNotEmpty() ? " \"" + s.name + "\"" : juce::String()) << ":\n"
              << frames (s.pcs, s.n);
        }
        return r;
    }

    juce::String here (const juce::String& what)
    {
        juce::String r;
        r << what << "\n" << doingLine();
        CONTEXT ctx {};
        RtlCaptureContext (&ctx);
        DWORD64 pcs[64];
        const int n = unwind (ctx, pcs, 64);
        r << "Thread " << (int) GetCurrentThreadId() << (GetCurrentThreadId() == mainThreadId ? " (the app's main thread)" : "")
          << "\n\nWhere (newest first):\n" << frames (pcs, n) << loadedModules();
        return r;
    }

    void reportAndEnd (const juce::String& what)
    {
        if (crashed.exchange (true)) return;
        endAfter (8000);
        write ("Crash", here (what));
        if (afterCrash != nullptr) afterCrash();
    }

    void onAbortSignal (int)                { reportAndEnd ("abort() was called (something gave up: usually a plugin or a driver)"); }
    void onTerminate()                      { reportAndEnd ("An error nothing caught ended the app (std::terminate)"); TerminateProcess (GetCurrentProcess(), 3); }
    void onPureCall()                       { reportAndEnd ("A pure virtual function was called (an object used after it was deleted)"); TerminateProcess (GetCurrentProcess(), 3); }
    void onInvalidParameter (const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t)
    {
        reportAndEnd ("The C runtime was given an invalid parameter");
        TerminateProcess (GetCurrentProcess(), 3);
    }
}

juce::String describe (void* exceptionPointers)
{
    auto* e = static_cast<EXCEPTION_POINTERS*> (exceptionPointers);
    juce::String r;
    r << doingLine();
    if (e == nullptr || e->ExceptionRecord == nullptr || e->ContextRecord == nullptr)
        return r;

    auto* rec = e->ExceptionRecord;
    DWORD64 off = 0;
    auto where = moduleOf ((DWORD64) rec->ExceptionAddress, off);
    r << "Exception " << hex (rec->ExceptionCode) << " in " << where << " + " << hex (off) << "\n";
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2)
        r << (rec->ExceptionInformation[0] == 0 ? "reading" : rec->ExceptionInformation[0] == 1 ? "writing" : "running")
          << " address " << hex (rec->ExceptionInformation[1]) << "\n";

    r << "Thread " << (int) GetCurrentThreadId() << (GetCurrentThreadId() == mainThreadId ? " (the app's main thread)" : "");
    auto name = threadName (GetCurrentThread());
    if (name.isNotEmpty()) r << " \"" << name << "\"";
    r << "\n\nWhere (newest first):\n";
    DWORD64 pcs[64];
    const int n = unwind (*e->ContextRecord, pcs, 64);
    r << frames (pcs, n) << loadedModules();
    return r;
}

void endAfter (int milliseconds)
{
    if (auto h = CreateThread (nullptr, 0, endProcess, (LPVOID) (uintptr_t) milliseconds, 0, nullptr))
        CloseHandle (h);
}

void install()
{
    mainThreadId = GetCurrentThreadId();
    juce::SystemStats::setApplicationCrashHandler (onCrash);
    // abort(), errors nothing caught, pure virtual calls, bad C runtime parameters: reported too (the C runtime
    // would otherwise end the app straight away, past the crash handler)
    _set_abort_behavior (0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    std::signal (SIGABRT, onAbortSignal);
    std::set_terminate (onTerminate);
    _set_purecall_handler (onPureCall);
    _set_invalid_parameter_handler (onInvalidParameter);
}

void reinstall()
{
    juce::SystemStats::setApplicationCrashHandler (onCrash);
    std::signal (SIGABRT, onAbortSignal);
}

#else

juce::String describe (void*)
{
    return doingLine();
}

void endAfter (int milliseconds)
{
    std::thread ([milliseconds] { std::this_thread::sleep_for (std::chrono::milliseconds (milliseconds)); std::_Exit (3); }).detach();
}

void install()
{
    juce::SystemStats::setApplicationCrashHandler (onCrash);
}

void reinstall()
{
    juce::SystemStats::setApplicationCrashHandler (onCrash);
}
#endif

namespace
{
    void onCrash (void* exceptionPointers)
    {
        if (crashed.exchange (true)) return;
        endAfter (8000);                    // whatever happens below (a crash can leave things locked), it never hangs
        write ("Crash", describe (exceptionPointers));
        if (afterCrash != nullptr) afterCrash();
    }

    // the freeze watch
    struct Watch : juce::Thread
    {
        explicit Watch (int s) : juce::Thread ("Obsidian freeze watch"), limitMs ((juce::uint32) s * 1000u) {}
        ~Watch() override  { stopThread (3000); }

        void run() override
        {
            juce::uint32 lastTick = juce::Time::getMillisecondCounter(), lastReinstall = lastTick;
            bool reported = false;
            juce::File report;
            while (! threadShouldExit())
            {
                wait (500);
                const auto now = juce::Time::getMillisecondCounter();
                if (now - lastTick > 5000)
                    lastAlive = now;        // this thread itself didn't run for seconds: the computer slept; nothing froze
                lastTick = now;
                if (crashed.load()) return;
                const auto stuck = now - lastAlive.load();
                if (! reported && stuck > limitMs)
                {
                    reported = true;
                    juce::String text;
                    text << "The app stopped responding: its main thread has been stuck for " << (int) (stuck / 1000) << " seconds.\n"
                         << doingLine();
                   #if JUCE_WINDOWS
                    text << "\nWhere it is (newest first):\n" << allThreads() << loadedModules();
                   #endif
                    report = write ("Freeze", text);
                }
                else if (reported && stuck < 1500)
                {
                    reported = false;           // it came back
                    const auto line = "\nIt came back by itself (" + juce::Time::getCurrentTime().toString (false, true, true, true) + ").\n";
                    if (report.existsAsFile()) report.appendText (line);
                    if (newest.existsAsFile()) newest.appendText (line);
                }
                juce::ignoreUnused (lastReinstall);   // (the app's crash handler is put back after each plugin loads instead)
            }
        }
        const juce::uint32 limitMs;
    };
    std::unique_ptr<Watch> watch;
}

void watchForFreezes (int seconds)
{
    alive();
    watch = std::make_unique<Watch> (seconds);
    watch->startThread (juce::Thread::Priority::low);
}

void alive()
{
    lastAlive = juce::Time::getMillisecondCounter();
}

void stopWatching()
{
    watch.reset();
}
}
