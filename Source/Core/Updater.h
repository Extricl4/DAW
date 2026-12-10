#pragma once
#include <JuceHeader.h>

// Updating the app by itself. A while after it starts (and from Settings › Updates), it asks GitHub for the newest
// "build-N" release; if that is newer, it downloads the zip and puts the new program in place of this one. Windows
// lets a running program be renamed (not replaced), so this one steps aside as "<name>.old" and the new one takes
// its name: the next start is the new version. restart() starts it straight away (after this copy has closed).
namespace Updater
{
    enum class State { idle, checking, downloading, installed, upToDate, cantInstall, failed };
    struct Status
    {
        State state = State::idle;
        int build = -1;                    // the newest build found
        int percent = 0;                   // downloading
        juce::String message;              // why it failed / couldn't install
        juce::String pageUrl;              // the release's page (to download it by hand)
    };

    int thisBuild();                                   // -1: a build made by hand (it never updates itself)
    void start (bool userAsked);                       // check, download, install (in the background)
    Status status();
    juce::ChangeBroadcaster& events();                 // when the status changes (on the message thread)
    void stop();                                       // at quit

    // the parts, also used by the tests
    juce::String install (const juce::File& zip);      // the new program in place of this one ("" = done)
    void finishPrevious();                             // at start: removes what the last update left behind
    bool restart (const juce::File& projectToOpen);    // at quit: starts the new version (after this one has closed)
    bool isRestartCommand (const juce::String& commandLine);
    void runRestart (const juce::String& commandLine); // the started copy: waits for the old one to close, starts the app

    extern bool restartWhenClosed;                     // set by "Restart now"; the app restarts as it quits
    extern std::function<void()> onRestartRequested;   // Settings › Updates › Restart now (the window asks to save first)
}
