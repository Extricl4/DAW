#pragma once
#include "ViewState.h"

namespace Dialogs
{
    // File > Export (the design's export dialog, over the window): whole song or the loop, one file or one per track.
    void showExport (Session&, juce::Component* centreAround = nullptr);

    // Settings (over the window): Audio, MIDI, Plugins, Recording, General, Shortcuts, Updates.
    void showSettings (Session&, juce::PropertiesFile&, int startTab);
    bool isDialogOpen();

    // The tempo pop-up for the change at `beat` (isNew: put one there first).
    void showTempoEditor (Session&, double beat, bool isNew, juce::Rectangle<int> screenArea, std::function<void()> onDone);

    // Settings that live outside a project.
    void applyEngineSettings (te::Engine&, juce::PropertiesFile&);   // recording file type and bit depth
    void applyInterfaceSize (juce::PropertiesFile&);                  // General > Interface size

    // Looking for VST3 plugins (Settings > Plugins > Scan now, and the browser's own button): one scan at a time,
    // in the background; each plugin is opened by a helper copy of the app, so one that crashes can't take it down.
    struct PluginScanStatus { bool running = false; int percent = 0; juce::String now; int lastFound = -1; };
    void scanPlugins (te::Engine&, juce::PropertiesFile&);
    PluginScanStatus pluginScanStatus();
    juce::ChangeBroadcaster& pluginScanEvents();     // while a scan runs, and when it ends
    void stopPluginScan (te::Engine&);               // at quit

    // Asks GitHub for the newest "build-N" release (-1 if it couldn't be reached).
    void checkForUpdate (std::function<void (int newestBuild, juce::String url)>);
}
