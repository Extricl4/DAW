// For the UI test, on Windows: a window inside the app that isn't one of the app's own - the way a plugin's screen
// is - to give the keyboard to. On its own here so that <windows.h> stays out of everything else.
#include <juce_core/juce_core.h>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace ForeignWindow
{
   #if JUCE_WINDOWS
    void* make (void* parent)
    {
        return CreateWindowExW (0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 0, 24, 24,
                                static_cast<HWND> (parent), nullptr, GetModuleHandleW (nullptr), nullptr);
    }
    void giveKeyboard (void* w)     { if (w != nullptr) SetFocus (static_cast<HWND> (w)); }
    bool hasKeyboard (void* w)      { return w != nullptr && GetFocus() == static_cast<HWND> (w); }
    void destroy (void* w)          { if (w != nullptr) DestroyWindow (static_cast<HWND> (w)); }
   #else
    void* make (void*)              { return nullptr; }
    void giveKeyboard (void*)       {}
    bool hasKeyboard (void*)        { return false; }
    void destroy (void*)            {}
   #endif
}
