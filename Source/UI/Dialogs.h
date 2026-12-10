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

    // Asks GitHub for the newest "build-N" release (-1 if it couldn't be reached).
    void checkForUpdate (std::function<void (int newestBuild, juce::String url)>);
}
