#pragma once
#include <JuceHeader.h>

namespace te = tracktion;

// Which audio device to use, and keeping it that way.
//  - First run on Windows: picks your audio interface's own ASIO driver (skips generic ones
//    like ASIO4ALL or "Generic Low Latency"), at the buffer size and rate set in its control panel.
//  - Remembers the device you pick in Settings > Audio.
//  - If that device can't be opened at start-up (another program, like Cubase, has it),
//    the app runs on Windows audio meanwhile and tells you; retry() switches back.
//  - After every device change it puts the inputs back to single channels at your bit depth.
class AudioSetup : private juce::ChangeListener
{
public:
    AudioSetup (te::Engine&, juce::PropertiesFile&);
    ~AudioSetup() override;

    void openPreferred();                           // at start-up
    juce::String retry();                           // "" when it worked, else the reason
    void rememberCurrent();                         // the device now open becomes the one you want

    struct Status
    {
        enum Level { good, fallback, none } level = none;
        juce::String text;                          // short, for the bottom bar
        juce::String detail;                        // longer, for its tooltip
        int dropouts = 0;
    };
    Status status() const;

    juce::String problem;                           // why your chosen device couldn't be opened ("" = fine)

    // Is sound actually flowing? The device is open and the engine has been called for audio in the last second
    // and a half. An open device can still be silent: held by another program, or stuck at a rate it can't run.
    bool running() const;
    juce::String deviceName() const;                // "" when none is open

    // Dropouts (short gaps when the computer can't keep up) since the device started or since the last reset.
    // -1 when the driver can't tell (ASIO can; Windows audio can't).
    int dropouts() const;
    void resetDropouts();
    juce::String preferredName() const              { return props.getValue ("audioOut"); }
    bool hasControlPanel() const;
    void showControlPanel();                        // the driver's own settings window (ASIO)

    // Single-channel inputs (Input 1, Input 2...) at the recording bit depth from Settings.
    static void applyInputPrefs (te::Engine&, juce::PropertiesFile&);

private:
    te::Engine& engine;
    juce::PropertiesFile& props;
    juce::AudioDeviceManager& adm;
    mutable juce::AudioIODevice* countedDevice = nullptr;
    mutable double lastStream = -1.0;
    mutable juce::uint32 lastMove = 0;
    mutable int dropoutBase = 0;

    juce::String open (const juce::String& type, const juce::String& out, const juce::String& in, double rate, int buffer);
    bool isOnPreferred() const;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
};
