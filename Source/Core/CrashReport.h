#pragma once
#include <juce_core/juce_core.h>          // (not the whole of JUCE: this file also sees Windows' own headers)

// What goes into the crash report: which program file the crash happened in (the app, a plugin, an audio
// driver), what kind of crash, every step of the way there, and what the app was doing at the time.
namespace CrashReport
{
    // the exception the system passed to the crash handler (Windows: EXCEPTION_POINTERS); empty elsewhere
    juce::String describe (void* exceptionPointers);

    // "Loading Archetype Gojira": what the app is in the middle of, written into the report if it crashes then.
    // Cleared with an empty string. Cheap: a fixed buffer, nothing allocated when it crashes.
    void doing (const juce::String& what);

    // makes sure a crash can't leave the app hanging: the process ends after this many milliseconds
    void endAfter (int milliseconds);

    struct Doing
    {
        explicit Doing (const juce::String& what)   { doing (what); }
        ~Doing()                                    { doing ({}); }
    };
}
