#pragma once
#include "ViewState.h"
#include "Widgets.h"
#include "../Core/HumToMidi.h"

// The piano roll's Hum button: a mic and "Hum", blue while the panel is open
struct HumButton : juce::Component, juce::SettableTooltipClient
{
    HumButton() { setRepaintsOnMouseActivity (true); setMouseClickGrabsKeyboardFocus (false); }
    bool on = false;
    std::function<void()> onClick;
    void setOn (bool b) { if (on != b) { on = b; repaint(); } }
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent& e) override { if (getLocalBounds().contains (e.getPosition()) && onClick) onClick(); }
    static int widthFor();
};

// Hum to MIDI, the panel the piano roll's Hum button opens: choose the input (a mic, or a guitar), what it is
// (Voice or Guitar: they are listened to differently, see HumToMidi.h), the bar the notes start on and the grid
// they snap to, then Record and hum (or play). The notes appear in the roll as you go, with a line showing the
// pitch you're singing; Stop, then Keep (they go in the part, one undo step) or Again. Voice / Guitar can still be
// changed after Stop: the same take is heard again the other way.
// It listens to the audio interface directly, so it needs no track, no arming and no plugin.
class HumPanel : public juce::Component,
                 private juce::Timer,
                 private juce::AudioIODeviceCallback,
                 private juce::ChangeListener
{
public:
    explicit HumPanel (ViewState&);
    ~HumPanel() override;

    // shows the panel (its first bar: where the part starts; its grid: the roll's) and starts listening
    void open (double partStartBeat, double partEndBeat, double rollGrid);
    void close();                                   // stops listening; a take that wasn't kept is dropped
    bool isRecording() const                        { return state == State::recording; }
    bool hasTake() const                            { return state != State::idle; }
    void keepTake()                                 { if (state == State::done) keep(); }

    // the take, for the roll to draw (edit beats); the line is (edit beat, pitch) points, a gap where it breaks
    std::vector<hum::Placed> take;
    std::vector<std::vector<juce::Point<float>>> trace;
    double headBeat = -1;                           // where the recording is now (-1 before the first note)
    std::function<void (const std::vector<hum::Placed>&)> onKeep;
    std::function<void()> onChanged, onClosed;

    static constexpr int panelW = 308;
    int preferredHeight() const;

    void paint (juce::Graphics&) override;
    void resized() override;

    // the self-test drives it with made-up audio (no interface needed)
    void testFeed (const float* x, int n, double sampleRate);
    void testStop()                                 { stopRecording(); }

private:
    friend class UITest;
    enum class State { idle, recording, done };
    ViewState& view;
    juce::AudioDeviceManager& adm;
    State state = State::idle;
    bool listening = false;

    // the inputs: the audio interface's channels that are switched on
    struct Input { juce::String name; int index; };     // index: among the channels the interface sends
    std::vector<Input> inputs;
    std::atomic<int> channel { -1 };
    std::atomic<double> deviceRate { 0.0 };
    std::atomic<float> peak { 0.0f };
    float meter = 0;
    std::atomic<bool> capturing { false }, deviceLost { false };
    juce::AbstractFifo fifo { 1 << 18 };
    std::vector<float> fifoBuf = std::vector<float> ((size_t) (1 << 18));
    std::vector<float> chunk = std::vector<float> ((size_t) (1 << 16));

    hum::Analyzer analyzer;
    int startBar = 1, firstBar = 1;
    double grid = 0.25, recordedSec = 0;
    double nextDecodeMs = 0;                        // (a long take is worked out less often: see decode())

    juce::ComboBox inputBox, gridBox;
    DButton voiceBtn { DButton::Kind::seg, "Voice" }, guitarBtn { DButton::Kind::seg, "Guitar" };
    DButton closeBtn { DButton::Kind::cbtn, {}, Theme::Icons::x };
    DButton barDown { DButton::Kind::ib, {}, "M6 12h12" }, barUp { DButton::Kind::ib, {}, Theme::Icons::plus };
    struct Action : juce::Component, juce::SettableTooltipClient
    {
        enum class Look { record, stop, keep, again } look = Look::record;
        juce::String text, sub;
        std::function<void()> onClick;
        void paint (juce::Graphics&) override;
        void mouseUp (const juce::MouseEvent& e) override { if (isEnabled() && getLocalBounds().contains (e.getPosition()) && onClick) onClick(); }
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override  { repaint(); }
    };
    Action mainBtn, againBtn;
    juce::Rectangle<int> inputLabel, meterArea, modeRow, barRow, gridRow, liveArea, header;

    void refreshInputs();
    void startRecording();
    void stopRecording();
    void keep();
    void setMode (hum::Mode);                       // Voice or Guitar (remembered); a take is heard again that way
    void decode (bool now);                         // the notes, from everything heard so far
    void update();                                  // the take: those notes, put on the bar and the grid
    void drain();                                   // what the interface sent, into the analyser
    double firstBeat() const;
    void layoutButtons();
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refreshInputs(); }

    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
};
