#pragma once
// Obsidian's own stock plugins (EQ, compressor, reverb, delay...). They live inside the app as a
// plugin format of their own ("Obsidian"), so the browser, the chain, plugin windows, automation
// and saved projects treat them exactly like VST3 plugins.
#include <juce_audio_processors/juce_audio_processors.h>

namespace StockPlugins
{
inline const juce::String formatName { "Obsidian" };

// adds the format and lists every stock plugin (call once at start, and again after the list was cleared)
void install (juce::AudioPluginFormatManager&, juce::KnownPluginList&);
void listIn (juce::KnownPluginList&);
bool isStock (const juce::PluginDescription&);
juce::Array<juce::PluginDescription> descriptions();
std::unique_ptr<juce::AudioPluginInstance> create (const juce::String& fileOrIdentifier);

// developer checks (--stocktest): every plugin loads, processes cleanly, saves and reloads
int runTests (juce::String& report);
}
