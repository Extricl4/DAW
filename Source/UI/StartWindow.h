#pragma once
#include "Theme.h"
#include "../Core/Session.h"

// The start window, like Cubase's Hub: shown when the app opens (Settings: "Show at start"), and from File > Start window.
// The Obsidian gem big and faint behind everything, your projects newest first with when each was last changed,
// New project and Open other. Click a project to open it.
class StartWindow : public juce::DocumentWindow
{
public:
    StartWindow (Session&, juce::PropertiesFile&);
    ~StartWindow() override;

    void closeButtonPressed() override;
    bool keyPressed (const juce::KeyPress&) override;

    std::function<void (const juce::File&)> onOpen;    // a project was picked
    std::function<void()> onOpenOther;                 // "Open other..." (a file chooser)
    std::function<void()> onDone;                      // the window is finished with (its owner deletes it)

    // the projects to list: the ones you opened or saved lately, and the others in Documents/Obsidian DAW/Projects,
    // newest first (not the empty new one that's open right now)
    static juce::Array<juce::File> projects (Session&, juce::PropertiesFile&, int max);
    static juce::String whenChanged (juce::Time);       // "Today, 21:40", "Yesterday, 18:02", "Monday, 09:15", "3 Dec 2026"

private:
    struct Content;
    std::unique_ptr<Content> content;
    void finish (std::function<void()> then);
};
