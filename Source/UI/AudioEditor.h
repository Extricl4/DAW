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
    std::unique_ptr<te::SmartThumbnail> thumb;
    juce::ValueTree watched;
    juce::VBlankAttachment vblank;
    double headSec = -1;

    juce::Label name, info;
    juce::Slider gain;
    juce::TextButton normalize { "Normalize" }, reverse { "Reverse" };
    juce::ComboBox fadeInShape, fadeOutShape;
    juce::Label fadeInLabel { {}, "Fade in" }, fadeOutLabel { {}, "Fade out" };

    Mode mode = Mode::none;
    double grabSec = 0, startOff = 0;
    te::ClipPosition startPos;
    float peakDb = -100.0f;
    juce::String tip;

    juce::Rectangle<int> body() const               { return getLocalBounds().withTrimmedTop (34 + 18).reduced (12, 8); }
    double fileLen() const;
    double xToSec (int x) const;
    int secToX (double s) const;
    void updateInfo();
    void measurePeak();
    void handleAsyncUpdate() override               { updateInfo(); repaint(); }
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { triggerAsyncUpdate(); }
};
