#pragma once
#include "ViewState.h"
#include "Widgets.h"

// One audio clip, large: crop either end, slide the audio inside the clip, fades with shapes,
// clip volume, normalize, reverse. The whole file shows dim behind the part that plays.
class AudioEditor : public juce::Component,
                    private juce::ValueTree::Listener,
                    private juce::AsyncUpdater
{
public:
    explicit AudioEditor (ViewState&);
    ~AudioEditor() override;
    void setClip (te::WaveAudioClip*);
    te::WaveAudioClip* getClip() const              { return clip.get(); }
    void editChanged()                              { setClip (nullptr); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    enum class Mode { none, trimStart, trimEnd, slip, fadeIn, fadeOut };
    ViewState& view;
    te::WaveAudioClip::Ptr clip;
    juce::ValueTree watched;
    juce::VBlankAttachment vblank;
    double headSec = -1;

    // the toolbar (.cbar): name | Vol [====] +0.0 dB  Normalize  Reverse | Fade in [..]  Fade out [..]      info
    WellSlider gain;
    DButton normalize { DButton::Kind::btn, "Normalize" }, reverse { DButton::Kind::btn, "Reverse" };
    juce::ComboBox fadeInShape, fadeOutShape;
    juce::String nameText, infoText;
    bool infoRed = false;
    juce::Rectangle<int> nameArea, gainText, infoArea, fadeInLabel, fadeOutLabel;
    std::vector<int> seps;

    Mode mode = Mode::none;
    bool seeking = false;
    void seekTo (int x);
    double grabSec = 0, startOff = 0;
    te::ClipPosition startPos;
    float peakDb = -100.0f;
    juce::String measured;                          // the part of the file peakDb is of
    juce::String tip;

    static constexpr int barH = 36;
    // .ed: 8 px top, 12 sides, 10 bottom; a 16 px ruler, 4 px, then the wave box (.edw)
    juce::Rectangle<int> rulerArea() const           { return getLocalBounds().withTrimmedTop (barH + 8).withTrimmedLeft (12).withTrimmedRight (12).withHeight (16); }
    juce::Rectangle<int> body() const               { return getLocalBounds().withTrimmedTop (barH + 8 + 16 + 4).withTrimmedLeft (12).withTrimmedRight (12).withTrimmedBottom (10); }
    double fileLen() const;
    double xToSec (int x) const;
    int secToX (double s) const;
    void updateInfo();
    void measurePeak();
    // the clip changed (an edit here, undo, a change in the arrangement): its peak is looked up again once the mouse is up
    void handleAsyncUpdate() override               { if (mode == Mode::none) measurePeak(); updateInfo(); repaint(); }
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { triggerAsyncUpdate(); }
};
