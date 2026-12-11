#pragma once
#include <JuceHeader.h>

// Names the plugin that was loading if the app froze or crashed while adding it (for the note at the next start).
// While a plugin loads, a small file next to the settings names it; it's deleted when the load is done.
namespace PluginGuard
{
    inline juce::File& markerFile()              { static juce::File f; return f; }

    // at start-up: the name of the plugin that was loading when the app stopped last time (empty: none)
    inline juce::String setup (const juce::File& settingsDir, juce::PropertiesFile& props)
    {
        props.removeValue ("stuckPlugins");      // (from build 24-26, which asked before loading such a plugin again)
        markerFile() = settingsDir.getChildFile ("Loading plugin.txt");
        if (! markerFile().existsAsFile())
            return {};
        juce::StringArray lines;
        lines.addLines (markerFile().loadFileAsString());
        markerFile().deleteFile();
        return lines.size() >= 2 ? lines[1] : juce::String();
    }

    // around loading one plugin
    struct Loading
    {
        explicit Loading (const juce::PluginDescription& d)
        {
            if (markerFile() != juce::File())
                written = markerFile().replaceWithText (d.createIdentifierString() + "\n" + d.name + "\n");
        }
        ~Loading()                               { if (written) markerFile().deleteFile(); }
        bool written = false;
    };
}
