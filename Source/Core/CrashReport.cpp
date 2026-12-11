#include "CrashReport.h"
#include <juce_events/juce_events.h>
#include <algorithm>
#include <atomic>
#include <cstring>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <dbghelp.h>
 #include <psapi.h>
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
}

void doing (const juce::String& what)
{
    doingSet = 0;
    std::memset (doingText, 0, sizeof (doingText));
    what.copyToUTF8 (doingText, sizeof (doingText) - 1);
    doingSet = what.isNotEmpty() ? 1 : 0;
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
}

juce::String describe (void* exceptionPointers)
{
    auto* e = static_cast<EXCEPTION_POINTERS*> (exceptionPointers);
    juce::String r;
    if (doingSet.load())
        r << "While: " << juce::String::fromUTF8 (doingText) << "\n";
    if (e == nullptr || e->ExceptionRecord == nullptr || e->ContextRecord == nullptr)
        return r;

    auto* rec = e->ExceptionRecord;
    DWORD64 off = 0;
    auto where = moduleOf ((DWORD64) rec->ExceptionAddress, off);
    r << "Exception " << hex (rec->ExceptionCode) << " in " << where << " + " << hex (off) << "\n";
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2)
        r << (rec->ExceptionInformation[0] == 0 ? "reading" : rec->ExceptionInformation[0] == 1 ? "writing" : "running")
          << " address " << hex (rec->ExceptionInformation[1]) << "\n";

    r << "Thread " << (int) GetCurrentThreadId();
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr && juce::MessageManager::getInstanceWithoutCreating()->isThisTheMessageThread())
        r << " (the app's main thread)";
    using GetDescription = HRESULT (WINAPI*) (HANDLE, PWSTR*);
    if (auto fn = (GetDescription) GetProcAddress (GetModuleHandleW (L"kernel32.dll"), "GetThreadDescription"))
    {
        PWSTR name = nullptr;
        if (SUCCEEDED (fn (GetCurrentThread(), &name)) && name != nullptr)
        {
            if (name[0] != 0) r << " \"" << juce::String (name) << "\"";
            LocalFree (name);
        }
    }
    r << "\n\nWhere (newest first):\n";

   #if defined (_M_X64)
    HANDLE process = GetCurrentProcess(), thread = GetCurrentThread();
    SymInitialize (process, nullptr, TRUE);
    CONTEXT ctx = *e->ContextRecord;
    STACKFRAME64 sf {};
    sf.AddrPC.Offset = ctx.Rip;      sf.AddrPC.Mode = AddrModeFlat;
    sf.AddrFrame.Offset = ctx.Rbp;   sf.AddrFrame.Mode = AddrModeFlat;
    sf.AddrStack.Offset = ctx.Rsp;   sf.AddrStack.Mode = AddrModeFlat;
    char symbolBuffer[sizeof (SYMBOL_INFO) + 256] = {};
    for (int i = 0; i < 64; ++i)
    {
        if (! StackWalk64 (IMAGE_FILE_MACHINE_AMD64, process, thread, &sf, &ctx, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr)
            || sf.AddrPC.Offset == 0)
            break;
        DWORD64 o = 0;
        auto m = moduleOf (sf.AddrPC.Offset, o);
        r << i << ": " << juce::File (m).getFileName() << " + " << hex (o);
        auto* sym = reinterpret_cast<SYMBOL_INFO*> (symbolBuffer);
        std::memset (symbolBuffer, 0, sizeof (symbolBuffer));
        sym->SizeOfStruct = sizeof (SYMBOL_INFO);
        sym->MaxNameLen = 255;
        DWORD64 disp = 0;
        if (SymFromAddr (process, sf.AddrPC.Offset, &disp, sym))
            r << "  (" << sym->Name << " + " << hex (disp) << ")";
        r << "\n";
    }
   #endif

    // the plugins and drivers in the app at the time (Windows' own files left out)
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

void endAfter (int milliseconds)
{
    if (auto h = CreateThread (nullptr, 0, endProcess, (LPVOID) (uintptr_t) milliseconds, 0, nullptr))
        CloseHandle (h);
}

#else
juce::String describe (void*)
{
    juce::String r;
    if (doingSet.load())
        r << "While: " << juce::String::fromUTF8 (doingText) << "\n";
    return r;
}

void endAfter (int milliseconds)
{
    std::thread ([milliseconds] { std::this_thread::sleep_for (std::chrono::milliseconds (milliseconds)); std::_Exit (3); }).detach();
}
#endif
}
