#pragma once
#include <juce_core/juce_core.h>          // (not the whole of JUCE: this file also sees Windows' own headers)

// Crash and freeze reports: which program file it happened in (the app, a plugin, an audio driver), what kind of
// crash, every step of the way there, what the app was doing, and what was loaded. Each one is saved as its own
// file in a folder you can find (Documents/Obsidian DAW/Crash reports), and the newest is also in one fixed file.
namespace CrashReport
{
    // where reports go, the file that always holds the newest, their first line ("Obsidian DAW build 18"), and
    // what to do once a crash has been written down (back up the project)
    void setup (const juce::File& folder, const juce::File& newest, const juce::String& title, void (*afterCrash)());

    // The crash handler: put in place now, and put back whenever asked (a plugin can put its own in its place
    // when it loads; then the app's crashes would go to the plugin's handler and no report would be written).
    // Also caught: abort(), an unhandled C++ error, a call to a pure virtual function.
    void install();
    void reinstall();

    // "Loading Archetype Gojira": what the app is in the middle of, written into a report made then.
    // Cleared with an empty string. Cheap: a fixed buffer, nothing allocated when it crashes.
    void doing (const juce::String& what);
    struct Doing
    {
        explicit Doing (const juce::String& what)   { doing (what); }
        ~Doing()                                    { doing ({}); }
    };

    // Freezes: a thread of its own watches the main one; stuck for `seconds`, it writes a report with where every
    // thread is at that moment (and adds a line if the app comes back). The main thread calls alive() often.
    void watchForFreezes (int seconds);
    void alive();
    void stopWatching();

    // the text of a report for the exception the system passed to the crash handler (Windows: EXCEPTION_POINTERS)
    juce::String describe (void* exceptionPointers);
    juce::File write (const juce::String& kind, const juce::String& text);

    // makes sure a crash can't leave the app hanging: the process ends after this many milliseconds
    void endAfter (int milliseconds);
}
