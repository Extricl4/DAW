#pragma once
#include <JuceHeader.h>

// Remembers a plugin that froze or crashed the app while it was loading, so adding it again asks first instead of
// taking the app down a second time.
// While a plugin loads, a small file next to the settings names it; it's deleted when the load is done. Found at
// start-up, that plugin goes on the list (in the settings).
namespace PluginGuard
{
    inline juce::File& markerFile()              { static juce::File f; return f; }
    inline juce::PropertiesFile*& settings()     { static juce::PropertiesFile* p = nullptr; return p; }

    inline juce::StringArray stuck()
    {
        juce::StringArray a;
        if (auto* p = settings()) a.addLines (p->getValue ("stuckPlugins"));
        a.removeEmptyStrings();
        return a;
    }

    inline void store (const juce::StringArray& a)
    {
        if (auto* p = settings()) { p->setValue ("stuckPlugins", a.joinIntoString ("\n")); p->saveIfNeeded(); }
    }

    // at start-up: the name of the plugin that was loading when the app stopped last time (empty: none)
    inline juce::String setup (const juce::File& settingsDir, juce::PropertiesFile& props)
    {
        settings() = &props;
        markerFile() = settingsDir.getChildFile ("Loading plugin.txt");
        if (! markerFile().existsAsFile())
            return {};
        juce::StringArray lines;
        lines.addLines (markerFile().loadFileAsString());
        markerFile().deleteFile();
        if (lines.size() < 2 || lines[0].isEmpty())
            return {};
        auto a = stuck();
        a.addIfNotAlreadyThere (lines[0]);
        store (a);
        return lines[1];
    }

    inline bool froze (const juce::PluginDescription& d)       { return stuck().contains (d.createIdentifierString()); }

    inline void forgive (const juce::PluginDescription& d)
    {
        auto a = stuck();
        a.removeString (d.createIdentifierString());
        store (a);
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
