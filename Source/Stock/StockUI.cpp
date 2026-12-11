#include "StockUI.h"
#include <BinaryData.h>

namespace Stock::UI
{
namespace
{
    struct Faces
    {
        juce::Typeface::Ptr inter[4], mono[3];
        Faces()
        {
            auto load = [] (const char* d, int s) { return juce::Typeface::createSystemTypefaceFor (d, (size_t) s); };
            inter[0] = load (BinaryData::inter400_ttf, BinaryData::inter400_ttfSize);
            inter[1] = load (BinaryData::inter500_ttf, BinaryData::inter500_ttfSize);
            inter[2] = load (BinaryData::inter600_ttf, BinaryData::inter600_ttfSize);
            inter[3] = load (BinaryData::inter700_ttf, BinaryData::inter700_ttfSize);
            mono[0] = load (BinaryData::robotomono400_ttf, BinaryData::robotomono400_ttfSize);
            mono[1] = load (BinaryData::robotomono500_ttf, BinaryData::robotomono500_ttfSize);
            mono[2] = load (BinaryData::robotomono600_ttf, BinaryData::robotomono600_ttfSize);
        }
    };
    Faces& faces()                 { static Faces f; return f; }
    int pick (int weight, int n)   { return juce::jlimit (0, n - 1, (weight - 350) / 100); }
}

juce::Font inter (float px, int weight) { return juce::Font (juce::FontOptions().withTypeface (faces().inter[pick (weight, 4)]).withPointHeight (px)); }
juce::Font mono (float px, int weight)  { return juce::Font (juce::FontOptions().withTypeface (faces().mono[pick (weight, 3)]).withPointHeight (px)); }

void drawGem (juce::Graphics& g, juce::Rectangle<float> r)
{
    const float s = juce::jmin (r.getWidth() / 30.0f, r.getHeight() / 32.0f);
    auto t = juce::AffineTransform::scale (s).translated (r.getCentreX() - 15.0f * s, r.getCentreY() - 16.0f * s);
    auto facet = [&] (float x1, float y1, float x2, float y2, float x3, float y3, juce::Colour c)
    {
        juce::Path p;
        p.addTriangle (x1, y1, x2, y2, x3, y3);
        g.setColour (c);
        g.fillPath (p, t);
    };
    facet (15, 0, 0, 16, 15, 16, juce::Colour (190, 184, 170));
    facet (15, 0, 30, 16, 15, 16, juce::Colour (243, 234, 216));
    facet (0, 16, 15, 32, 15, 16, juce::Colour (70, 68, 64));
    facet (30, 16, 15, 32, 15, 16, juce::Colour (120, 116, 108));
}

void readout (juce::Graphics& g, juce::Rectangle<float> area, const juce::String& big, const juce::String& label, bool right, juce::Colour c)
{
    auto r = area.reduced (14.0f, 12.0f);
    const auto just = right ? juce::Justification::topRight : juce::Justification::topLeft;
    g.setColour (c);
    g.setFont (mono (18.0f, 500));
    g.drawText (big, r.removeFromTop (22.0f), just, false);
    g.setColour (C::faint);
    g.setFont (mono (10.0f, 400).withExtraKerningFactor (0.1f));
    g.drawText (label, r.removeFromTop (14.0f), just, false);
}

void Persp::floor (juce::Graphics& g, juce::Colour c, float x0, float x1, int cols, int rows) const
{
    juce::Path p;
    for (int i = 0; i <= cols; ++i)
    {
        const float x = x0 + (x1 - x0) * (float) i / (float) cols;
        p.startNewSubPath ((*this) (x, 0, 0)); p.lineTo ((*this) (x, 0, 1));
    }
    for (int j = 0; j <= rows; ++j)
    {
        const float z = (float) j / (float) rows;
        p.startNewSubPath ((*this) (x0, 0, z)); p.lineTo ((*this) (x1, 0, z));
    }
    g.setColour (c);
    g.strokePath (p, juce::PathStrokeType (1.0f));
}

//==============================================================================
Dial::Dial (juce::RangedAudioParameter* p, juce::String l, int s, bool acc, bool bip) : size (s), accent (acc), bipolar (bip)
{
    setWantsKeyboardFocus (true);
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    setParameter (p, l);
    setSize (preferredWidth(), preferredHeight());
}

void Dial::setParameter (juce::RangedAudioParameter* p, juce::String l)
{
    attach.reset();
    param = p;
    label = l.isNotEmpty() ? l : (p != nullptr ? p->getName (32) : juce::String());
    if (param == nullptr) return;
    attach = std::make_unique<juce::ParameterAttachment> (*param, [this] (float v) { norm = param->convertTo0to1 (v); repaint(); });
    attach->sendInitialUpdate();
    setTitle (label);
    setDescription (label);
    repaint();
}

void Dial::setNorm (float n, bool gesture)
{
    if (param == nullptr) return;
    n = juce::jlimit (0.0f, 1.0f, n);
    const float v = param->convertFrom0to1 (n);
    if (gesture) attach->setValueAsPartOfGesture (v); else attach->setValueAsCompleteGesture (v);
}

void Dial::mouseDown (const juce::MouseEvent& e)
{
    if (param == nullptr || ! e.mods.isLeftButtonDown()) return;
    dragging = true;
    dragStartY = e.getScreenY();
    dragStartNorm = norm;
    attach->beginGesture();
    repaint();
}

void Dial::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging) return;
    const float sens = e.mods.isShiftDown() ? 900.0f : 220.0f;     // Shift: fine
    const int y = e.getScreenY();
    dragStartNorm = juce::jlimit (0.0f, 1.0f, dragStartNorm + (float) (dragStartY - y) / sens);
    dragStartY = y;
    setNorm (dragStartNorm, true);
}

void Dial::mouseUp (const juce::MouseEvent&)
{
    if (! dragging) return;
    dragging = false;
    attach->endGesture();
    repaint();
}

void Dial::mouseDoubleClick (const juce::MouseEvent&)
{
    if (param != nullptr) setNorm (param->getDefaultValue(), false);
}

void Dial::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    if (param == nullptr || w.deltaY == 0.0f) return;     // (sideways scrolling isn't for dials)
    setNorm (norm + (w.deltaY > 0 ? 1.0f : -1.0f) * (std::abs (w.deltaY) > 0.2f ? 0.02f : 0.01f), false);
}

bool Dial::keyPressed (const juce::KeyPress& k)
{
    const float step = k.getModifiers().isShiftDown() ? 0.002f : 0.02f;
    if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey) { setNorm (norm + step, false); return true; }
    if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey) { setNorm (norm - step, false); return true; }
    return false;
}

void Dial::paint (juce::Graphics& g)
{
    const float w = (float) getWidth();
    g.setColour (C::dim);
    g.setFont (inter (11.0f, 600));
    g.drawText (label, juce::Rectangle<float> (0, 0, w, 14), juce::Justification::centred, false);

    const float s = (float) size / 100.0f;
    const juce::Point<float> c (w * 0.5f, 18.0f + size * 0.5f);
    const float a0 = -0.75f * juce::MathConstants<float>::pi, a1 = 0.75f * juce::MathConstants<float>::pi;
    const float ang = a0 + norm * (a1 - a0);
    auto arc = [&] (float from, float to, juce::Colour col)
    {
        if (std::abs (to - from) < 0.005f) return;
        juce::Path p;
        p.addCentredArc (c.x, c.y, 45 * s, 45 * s, 0, from, to, true);
        g.setColour (col);
        g.strokePath (p, juce::PathStrokeType (5 * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };
    arc (a0, a1, juce::Colour (0xff2f3134));
    if (bipolar) arc (juce::jmin (0.0f, ang), juce::jmax (0.0f, ang), accent ? C::blue : C::text);
    else arc (a0, ang, accent ? C::blue : C::text);
    // the knob: shadow, lit body, edge
    g.setColour (juce::Colours::black.withAlpha (0.38f));
    g.fillEllipse (c.x - 33 * s, c.y - 33 * s + 4 * s, 66 * s, 66 * s);
    juce::ColourGradient body (juce::Colour (0xff46484d), c.x - 12 * s, c.y - 20 * s, juce::Colour (0xff1f2022), c.x + 22 * s, c.y + 30 * s, true);
    body.addColour (0.55, juce::Colour (0xff2d2f32));
    g.setGradientFill (body);
    g.fillEllipse (c.x - 33 * s, c.y - 33 * s, 66 * s, 66 * s);
    g.setColour (juce::Colour (0xff0e0f10));
    g.drawEllipse (c.x - 33 * s, c.y - 33 * s, 66 * s, 66 * s, 1.5f * s);
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.drawEllipse (c.x - 31.5f * s, c.y - 31.5f * s, 63 * s, 63 * s, 1.0f);
    auto pt = [&] (float r) { return juce::Point<float> (c.x + r * s * std::sin (ang), c.y - r * s * std::cos (ang)); };
    g.setColour (C::white);
    g.drawLine (juce::Line<float> (pt (14), pt (28)), 4.5f * s);

    juce::String t = param == nullptr ? juce::String() : textFn ? textFn (param->convertFrom0to1 (norm)) : param->getText (norm, 16);
    g.setColour (dragging ? C::blue : C::text);
    g.setFont (mono (12.0f, 500));
    g.drawText (t, juce::Rectangle<float> (-10, 18.0f + size + 4, w + 20, 16), juce::Justification::centred, false);
    if (hasKeyboardFocus (false))
    {
        g.setColour (C::blue.withAlpha (0.35f));
        g.drawEllipse (c.x - 39 * s, c.y - 39 * s, 78 * s, 78 * s, 1.0f);
    }
}

//==============================================================================
Pill::Pill (juce::RangedAudioParameter* p, juce::String t) : text (t)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    rebind (p);
    setSize (preferredWidth(), 26);
}

void Pill::rebind (juce::RangedAudioParameter* p)
{
    attach.reset();
    param = p;
    if (param != nullptr)
    {
        attach = std::make_unique<juce::ParameterAttachment> (*param, [this] (float) { repaint(); });
        attach->sendInitialUpdate();
    }
    repaint();
}

Pill::Pill (juce::String t, std::function<bool()> isOn, std::function<void()> flip) : text (t), isOnFn (std::move (isOn)), flipFn (std::move (flip))
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setSize (preferredWidth(), 26);
}

bool Pill::on() const { return param != nullptr ? param->getValue() >= 0.5f : (isOnFn && isOnFn()); }
int Pill::preferredWidth() const { return juce::GlyphArrangement::getStringWidthInt (inter (11.0f, 600), text) + 26; }

void Pill::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition())) return;
    if (param != nullptr) attach->setValueAsCompleteGesture (on() ? 0.0f : 1.0f);
    else if (flipFn) flipFn();
    repaint();
}

void Pill::paint (juce::Graphics& g)
{
    const bool o = on();
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (o ? C::sel : C::field);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (o ? C::selEdge : C::line);
    g.drawRoundedRectangle (r, 6.0f, 1.0f);
    g.setColour (o ? C::blue : C::dim);
    g.setFont (inter (11.0f, 600));
    g.drawText (showOnOff ? juce::String (o ? "On" : "Off") : text, getLocalBounds(), juce::Justification::centred, false);
}

//==============================================================================
Captioned::Captioned (juce::String c, juce::Component& ch) : caption (c), child (ch)
{
    addAndMakeVisible (child);
    setSize (juce::jmax (72, child.getWidth()), 96);
}

void Captioned::paint (juce::Graphics& g)
{
    g.setColour (C::dim);
    g.setFont (inter (11.0f, 600));
    g.drawText (caption, getLocalBounds().removeFromTop (14), juce::Justification::centred, false);
}

void Captioned::resized()
{
    child.setTopLeftPosition ((getWidth() - child.getWidth()) / 2, 34);
}

//==============================================================================
Seg::Seg (juce::RangedAudioParameter* p, juce::StringArray l, bool m) : labels (l), monoFont (m)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    if (labels.isEmpty())
        if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (p)) labels = c->choices;
    rebind (p);
    setSize (preferredWidth(), 26);
}

void Seg::rebind (juce::RangedAudioParameter* p)
{
    attach.reset();
    param = p;
    if (param != nullptr)
    {
        attach = std::make_unique<juce::ParameterAttachment> (*param, [this] (float) { repaint(); });
        attach->sendInitialUpdate();
    }
    repaint();
}

Seg::Seg (juce::StringArray l, std::function<int()> cur, std::function<void (int)> pk, bool m)
    : labels (l), currentFn (std::move (cur)), pickFn (std::move (pk)), monoFont (m)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setSize (preferredWidth(), 26);
}

int Seg::current() const
{
    const int v = param != nullptr ? juce::roundToInt (param->convertFrom0to1 (param->getValue())) : currentFn ? currentFn() : 0;
    if (values.empty()) return v;
    for (size_t i = 0; i < values.size(); ++i) if (values[i] == v) return (int) i;
    return -1;
}

Seg& Seg::order (juce::StringArray shown, std::vector<int> choiceOfEach)
{
    labels = shown;
    values = std::move (choiceOfEach);
    setSize (preferredWidth(), getHeight());
    repaint();
    return *this;
}

juce::Array<juce::Rectangle<int>> Seg::cells() const
{
    juce::Array<juce::Rectangle<int>> out;
    const auto f = monoFont ? mono (11.0f, 600) : inter (11.0f, 600);
    int x = 3;
    for (auto& l : labels)
    {
        const int w = juce::jmax (26, juce::GlyphArrangement::getStringWidthInt (f, l) + 18);
        out.add ({ x, 3, w, getHeight() - 6 });
        x += w + 2;
    }
    return out;
}

int Seg::preferredWidth() const
{
    const auto f = monoFont ? mono (11.0f, 600) : inter (11.0f, 600);
    int x = 4;
    for (auto& l : labels) x += juce::jmax (26, juce::GlyphArrangement::getStringWidthInt (f, l) + 18) + 2;
    return x + 2;
}

void Seg::mouseUp (const juce::MouseEvent& e)
{
    const auto cs = cells();
    for (int i = 0; i < cs.size(); ++i)
        if (cs[i].contains (e.getPosition()))
        {
            const int v = values.empty() ? i : values[(size_t) i];
            if (param != nullptr) attach->setValueAsCompleteGesture ((float) v);
            else if (pickFn) pickFn (v);
            repaint();
            return;
        }
}

void Seg::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (C::field);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (C::line);
    g.drawRoundedRectangle (r, 6.0f, 1.0f);
    const auto cs = cells();
    const int cur = current();
    g.setFont (monoFont ? mono (11.0f, 600) : inter (11.0f, 600));
    for (int i = 0; i < cs.size(); ++i)
    {
        if (i == cur)
        {
            g.setColour (C::sel);
            g.fillRoundedRectangle (cs[i].toFloat(), 4.0f);
        }
        g.setColour (i == cur ? C::blue : C::dim);
        g.drawText (labels[i], cs[i], juce::Justification::centred, false);
    }
}

//==============================================================================
void Stage::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    juce::Path clip;
    clip.addRoundedRectangle (r, 8.0f);
    g.setColour (C::stage);
    g.fillPath (clip);
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (clip);
        paintStage (g);
    }
    g.setColour (C::stageEdge);
    g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);
}

//==============================================================================
Editor::Editor (Processor& p, std::unique_ptr<Stage> st, int w, int h, int sh)
    : juce::AudioProcessorEditor (p), proc (p), stage (std::move (st)), stageHeight (sh)
{
    setOpaque (true);
    if (stage != nullptr) addAndMakeVisible (*stage);
    else stageHeight = 0;
    setSize (w, h);
}

Editor::~Editor() { stopTimer(); }

Dial& Editor::dial (const char* id, juce::String label, bool more, int sz, bool accent, bool bipolar)
{
    auto d = std::make_unique<Dial> (proc.param (id), label, sz > 0 ? sz : (more ? 50 : 58), accent, bipolar);
    auto& ref = *d;
    addRow (ref, more);
    owned.push_back (std::move (d));
    return ref;
}

Pill& Editor::pill (const char* id, juce::String text, bool inRow, bool more)
{
    auto p = std::make_unique<Pill> (proc.param (id), text);
    auto& ref = *p;
    owned.push_back (std::move (p));
    if (inRow)
    {
        ref.showOnOff = true;
        ref.setSize (60, 26);
        addRow (keep (std::make_unique<Captioned> (text, ref)), more);
    }
    else addHeader (ref);
    return ref;
}

Seg& Editor::rowSeg (const char* id, juce::String caption, juce::StringArray labels, bool monoFont, bool more)
{
    auto s = std::make_unique<Seg> (proc.param (id), labels, monoFont);
    auto& ref = *s;
    owned.push_back (std::move (s));
    addRow (keep (std::make_unique<Captioned> (caption, ref)), more);
    return ref;
}

Seg& Editor::seg (const char* id, juce::StringArray labels, bool monoFont)
{
    auto s = std::make_unique<Seg> (proc.param (id), labels, monoFont);
    auto& ref = *s;
    addHeader (ref);
    owned.push_back (std::move (s));
    return ref;
}

void Editor::addHeader (juce::Component& c)          { header.push_back (&c); addAndMakeVisible (c); }
void Editor::addRow (juce::Component& c, bool more)
{
    (more ? (moreSecond ? moreRow2 : moreRow) : mainRow).push_back (&c);
    addChildComponent (c);
    c.setVisible (! more);
}

void Editor::applyTab()
{
    for (auto* c : mainRow) c->setVisible (! moreTab);
    for (auto* c : moreRow) c->setVisible (moreTab);
    for (auto* c : moreRow2) c->setVisible (moreTab);
    resized();
}

void Editor::finish (juce::String moreName, juce::String mainName)
{
    if (! moreRow.empty())
    {
        tabs = std::make_unique<Seg> (juce::StringArray { mainName, moreName }, [this] { return moreTab ? 1 : 0; },
                                      [this] (int i) { moreTab = i == 1; applyTab(); });
        addHeader (*tabs);
    }
    resized();
    startTimerHz (30);
}

void Editor::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    const double dt = lastTick == 0 ? 1.0 / 30.0 : juce::jlimit (0.0, 0.2, (now - lastTick) / 1000.0);
    lastTick = now;
    for (auto& f : ticks) f();
    if (stage != nullptr)
    {
        stage->tick (dt);
        stage->repaint();
    }
}

void Editor::paint (juce::Graphics& g)
{
    g.fillAll (C::body);
    auto h = juce::Rectangle<float> (14, 12, 400, 28);
    drawGem (g, h.removeFromLeft (17).withSizeKeepingCentre (17, 18));
    h.removeFromLeft (10);
    g.setColour (C::mute);
    auto brand = inter (10.5f, 700).withExtraKerningFactor (0.28f);
    g.setFont (brand);
    const int bw = juce::GlyphArrangement::getStringWidthInt (brand, "OBSIDIAN");
    g.drawText ("OBSIDIAN", h.removeFromLeft ((float) bw + 4), juce::Justification::centredLeft, false);
    h.removeFromLeft (8);
    g.setColour (C::text);
    g.setFont (inter (14.0f, 600).withExtraKerningFactor (0.11f));
    g.drawText (juce::String (proc.info.name).toUpperCase(), h, juce::Justification::centredLeft, false);
}

void Editor::layoutRow (std::vector<juce::Component*>& row, juce::Rectangle<int> r, bool spaceAround)
{
    std::vector<juce::Component*> vis;
    int total = 0;
    for (auto* c : row) if (c->isVisible()) { vis.push_back (c); total += c->getWidth(); }
    if (vis.empty()) return;
    const int n = (int) vis.size();
    const float gap = spaceAround ? (float) (r.getWidth() - total) / (float) n : (float) (r.getWidth() - total) / (float) juce::jmax (1, n - 1);
    float x = (float) r.getX() + (spaceAround ? gap * 0.5f : 0.0f);
    for (auto* c : vis)
    {
        c->setTopLeftPosition (juce::roundToInt (x), r.getY());
        x += (float) c->getWidth() + gap;
    }
}

void Editor::resized()
{
    auto r = getLocalBounds().withTrimmedLeft (14).withTrimmedRight (14).withTrimmedTop (12).withTrimmedBottom (10);
    auto head = r.removeFromTop (28);
    int x = head.getRight();
    for (auto it = header.rbegin(); it != header.rend(); ++it)
    {
        auto* c = *it;
        x -= c->getWidth();
        c->setTopLeftPosition (x, head.getCentreY() - c->getHeight() / 2);
        x -= 8;
    }
    r.removeFromTop (10);
    if (stage != nullptr)
    {
        stage->setBounds (r.removeFromTop (moreTab && stageHeightMore >= 0 ? stageHeightMore : stageHeight));
        r.removeFromTop (10);
    }
    layoutRow (mainRow, r, true);
    if (moreRow2.empty())
        layoutRow (moreRow, r.reduced (2, 0).withTrimmedTop (4), moreRow.size() > 5 ? false : true);
    else
    {
        // two rows: as tall as their tallest control, one under the other
        int h1 = 0;
        for (auto* c : moreRow) h1 = juce::jmax (h1, c->getHeight());
        layoutRow (moreRow, r.reduced (2, 0), moreRow.size() > 6 ? false : true);
        layoutRow (moreRow2, r.reduced (2, 0).withTrimmedTop (h1 + 4), moreRow2.size() > 6 ? false : true);
    }
}
} // namespace Stock::UI
