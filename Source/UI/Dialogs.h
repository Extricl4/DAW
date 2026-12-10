#pragma once
#include "ViewState.h"

namespace Dialogs
{
    // File > Export: whole song or the loop, one mixed file or one per track, WAV / FLAC / OGG.
    void showExport (Session&, juce::Component* centreAround);

    // The editor for a tempo / time signature change (opens next to the ruler).
    void showTempoEditor (Session&, double beat, bool isNew, juce::Rectangle<int> screenArea, std::function<void()> onDone);

    // Settings window content: Audio, MIDI, Plugins, Recording, General, Shortcuts.
    juce::Component* createSettings (Session&, juce::PropertiesFile&, int startTab);

    // Applies the settings that live outside a project (recording bit depth).
    void applyEngineSettings (te::Engine&, juce::PropertiesFile&);
}
