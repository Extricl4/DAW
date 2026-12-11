#pragma once
// The Obsidian stock plugins' panels: the brand header, the dials, switches and the 3D stage.
#include "StockBase.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace Stock::UI
{
namespace C
{
    inline const juce::Colour body { 0xff212224 }, stage { 0xff17181a }, stageEdge { 0xff2c2e31 }, grid { 0xff222427 },
        text { 0xffe6e7e9 }, white { 0xfff2f3f5 }, soft { 0xffcfd2d6 }, dim { 0xff9b9ea4 }, mute { 0xff8a8d93 }, faint { 0xff7d8086 },
        line { 0xff303235 }, line2 { 0xff3a3c40 }, field { 0xff1a1b1d }, blue { 0xff9fd0ff }, sel { 0xff28394d }, selEdge { 0xff3d5a7a },
        grey5 { 0xff5b5f65 }, grey4 { 0xff45474c }, grey3 { 0xff34373b };
}

juce::Font inter (float px, int weight = 400);
juce::Font mono (float px, int weight = 400);
void drawGem (juce::Graphics&, juce::Rectangle<float>);
// a big number with a small label under it, in a corner of the stage
void readout (juce::Graphics&, juce::Rectangle<float> area, const juce::String& big, const juce::String& label, bool right, juce::Colour = C::text);

// one-point perspective: x -1..1 across, y 0..1 up, z 0..1 into the screen
struct Persp
{
    float cx = 316, hw = 250, fy = 196, h = 150, vx = 316, vy = 8, d = 0.55f;
    juce::Point<float> operator() (float x, float y, float z) const
    {
        const float fx = cx + x * hw, fy0 = fy - y * h, t = z * d;
        return { fx + (vx - fx) * t, fy0 + (vy - fy0) * t };
    }
    void floor (juce::Graphics&, juce::Colour = C::grid, float x0 = -1.2f, float x1 = 1.2f, int cols = 8, int rows = 5) const;
};

//==============================================================================
// A dial bound to a parameter: drag up / down (Shift: fine), double-click resets, arrow keys,
// mouse wheel. Label above, value below.
class Dial : public juce::Component, private juce::Timer
{
public:
    Dial (juce::RangedAudioParameter*, juce::String label = {}, int size = 58, bool accent = false, bool bipolar = false);
    void setParameter (juce::RangedAudioParameter*, juce::String label = {});
    std::function<juce::String (float)> textFn;            // optional: its own value text
    int size;
    bool accent, bipolar;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;
    int preferredWidth() const { return juce::jmax (72, size + 22); }
    int preferredHeight() const { return 14 + 4 + size + 4 + 16; }

private:
    juce::RangedAudioParameter* param = nullptr;
    juce::String label;
    std::unique_ptr<juce::ParameterAttachment> attach;
    float norm = 0, dragStartNorm = 0;
    int dragStartY = 0;
    bool dragging = false;
    void timerCallback() override { repaint(); }
    void setNorm (float, bool gesture);
};

// on / off switch bound to a bool parameter (or to a plain callback)
class Pill : public juce::Component
{
public:
    bool showOnOff = false;          // draws On / Off instead of its text (when a caption names it)
    Pill (juce::RangedAudioParameter*, juce::String text);
    Pill (juce::String text, std::function<bool()> isOn, std::function<void()> flip);
    void rebind (juce::RangedAudioParameter*);
    juce::String text, tip;
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    int preferredWidth() const;
private:
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attach;
    std::function<bool()> isOnFn;
    std::function<void()> flipFn;
    bool on() const;
};

// a control with a small caption above it, the height of a dial (for switches in a dial row)
class Captioned : public juce::Component
{
public:
    Captioned (juce::String caption, juce::Component& child);
    juce::String caption;
    juce::Component& child;
    void paint (juce::Graphics&) override;
    void resized() override;
};

// a row of choices bound to a choice parameter (or to plain callbacks)
class Seg : public juce::Component
{
public:
    Seg (juce::RangedAudioParameter*, juce::StringArray labels = {}, bool monoFont = false);
    Seg (juce::StringArray labels, std::function<int()> current, std::function<void (int)> pick, bool monoFont = false);
    void rebind (juce::RangedAudioParameter*);
    // show the choices in another order: labels as shown, and the choice each one stands for
    Seg& order (juce::StringArray shownLabels, std::vector<int> choiceOfEach);
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    int preferredWidth() const;
    juce::StringArray labels;
    std::vector<int> values;            // the choice behind each cell (empty: 0, 1, 2...)
private:
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attach;
    std::function<int()> currentFn;
    std::function<void (int)> pickFn;
    bool monoFont;
    int current() const;
    juce::Array<juce::Rectangle<int>> cells() const;
};

//==============================================================================
// The 3D stage in the middle of every panel; `tick` runs 30 times a second.
class Stage : public juce::Component
{
public:
    void paint (juce::Graphics& g) override;
    virtual void paintStage (juce::Graphics&) = 0;
    virtual void tick (double /*seconds*/) {}
};

//==============================================================================
// The common panel: header (gem, OBSIDIAN, name, switches), the stage, and a row of dials
// (with a "More" row behind a tab when the plugin has more settings).
class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    Editor (Processor&, std::unique_ptr<Stage>, int width, int height, int stageHeight);   // no stage: just the controls
    static constexpr int compactHeight = 158;
    ~Editor() override;

    Processor& proc;
    std::unique_ptr<Stage> stage;

    // building the panel
    Dial& dial (const char* paramId, juce::String label = {}, bool more = false, int size = 0, bool accent = false, bool bipolar = false);
    Pill& pill (const char* paramId, juce::String text, bool inRow = false, bool more = false);
    Seg& rowSeg (const char* paramId, juce::String caption, juce::StringArray labels = {}, bool monoFont = false, bool more = false);
    Seg& seg (const char* paramId, juce::StringArray labels = {}, bool monoFont = false);
    template <typename T> T& keep (std::unique_ptr<T> c) { auto& r = *c; owned.push_back (std::move (c)); return r; }
    void addHeader (juce::Component&);
    void addRow (juce::Component&, bool more = false);
    // the second tab gets two rows of controls: what is added after this goes on the lower row,
    // and the stage shrinks to `stageHeightThen` while that tab shows
    void secondMoreRow (int stageHeightThen) { moreSecond = true; stageHeightMore = stageHeightThen; }
    void finish (juce::String moreName = "More", juce::String mainName = "Main");
    bool showingMore() const { return moreTab; }
    void showMore (bool more)  { if (tabs != nullptr) { moreTab = more; applyTab(); } }
    std::vector<std::function<void()>> ticks;      // run with the stage, 30 times a second

    void paint (juce::Graphics&) override;
    void resized() override;

protected:
    int stageHeight;
    std::vector<std::unique_ptr<juce::Component>> owned;
    std::vector<juce::Component*> header, mainRow, moreRow, moreRow2;
    std::unique_ptr<Seg> tabs;
    bool moreTab = false, moreSecond = false;
    int stageHeightMore = -1;
    void applyTab();
    juce::uint32 lastTick = 0;
    void timerCallback() override;
    void layoutRow (std::vector<juce::Component*>&, juce::Rectangle<int>, bool spaceAround);
};
} // namespace Stock::UI
