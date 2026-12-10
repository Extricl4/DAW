#include "Theme.h"
#include <BinaryData.h>
#include <map>

namespace Theme
{
//==============================================================================
// fonts
namespace
{
    struct Faces
    {
        juce::Typeface::Ptr inter[4], mono[3];       // 400 500 600 700 / 400 500 600
        Faces()
        {
            auto load = [] (const char* data, int size) { return juce::Typeface::createSystemTypefaceFor (data, (size_t) size); };
            inter[0] = load (BinaryData::inter400_ttf, BinaryData::inter400_ttfSize);
            inter[1] = load (BinaryData::inter500_ttf, BinaryData::inter500_ttfSize);
            inter[2] = load (BinaryData::inter600_ttf, BinaryData::inter600_ttfSize);
            inter[3] = load (BinaryData::inter700_ttf, BinaryData::inter700_ttfSize);
            mono[0] = load (BinaryData::robotomono400_ttf, BinaryData::robotomono400_ttfSize);
            mono[1] = load (BinaryData::robotomono500_ttf, BinaryData::robotomono500_ttfSize);
            mono[2] = load (BinaryData::robotomono600_ttf, BinaryData::robotomono600_ttfSize);
        }
    };
    Faces& faces()                          { static Faces f; return f; }
    int index (int weight, int count)       { return juce::jlimit (0, count - 1, (weight - 350) / 100); }
}

juce::Font font (float px, int weight)
{
    return juce::Font (juce::FontOptions().withTypeface (faces().inter[index (weight, 4)]).withPointHeight (px));
}

juce::Font mono (float px, int weight)
{
    return juce::Font (juce::FontOptions().withTypeface (faces().mono[index (weight, 3)]).withPointHeight (px));
}

//==============================================================================
// icons
juce::Path iconPath (const char* svg)
{
    static std::map<std::string, juce::Path> cache;
    auto [it, fresh] = cache.try_emplace (svg);
    if (fresh) it->second = juce::Drawable::parseSVGPath (svg);
    return it->second;
}

static juce::AffineTransform fitBox (juce::Rectangle<float> box, float viewBox)
{
    const float s = juce::jmin (box.getWidth(), box.getHeight()) / viewBox;
    return juce::AffineTransform::scale (s).translated (box.getCentreX() - viewBox * s * 0.5f, box.getCentreY() - viewBox * s * 0.5f);
}

void icon (juce::Graphics& g, const char* svg, juce::Rectangle<float> box, juce::Colour c, float strokeWidth)
{
    auto p = iconPath (svg);
    const float s = juce::jmin (box.getWidth(), box.getHeight()) / 24.0f;
    p.applyTransform (fitBox (box, 24.0f));
    g.setColour (c);
    g.strokePath (p, juce::PathStrokeType (strokeWidth * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void iconFill (juce::Graphics& g, const char* svg, juce::Rectangle<float> box, juce::Colour c, float viewBox)
{
    auto p = iconPath (svg);
    p.applyTransform (fitBox (box, viewBox));
    g.setColour (c);
    g.fillPath (p);
}

std::unique_ptr<juce::Drawable> iconDrawable (const char* svg, juce::Colour c, float strokeWidth)
{
    auto d = std::make_unique<juce::DrawablePath>();
    d->setPath (iconPath (svg));
    d->setFill (juce::FillType (juce::Colours::transparentBlack));
    d->setStrokeFill (juce::FillType (c));
    d->setStrokeType (juce::PathStrokeType (strokeWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    return d;
}

void drawGem (juce::Graphics& g, juce::Rectangle<float> r)
{
    // the Obsidian gem: four facets in a 30 x 32 box (light top-left / top-right, dark below)
    const float s = juce::jmin (r.getWidth() / 30.0f, r.getHeight() / 32.0f);
    auto t = juce::AffineTransform::scale (s).translated (r.getCentreX() - 15.0f * s, r.getCentreY() - 16.0f * s);
    auto facet = [&] (float x1, float y1, float x2, float y2, float x3, float y3, juce::Colour c)
    {
        juce::Path p;
        p.addTriangle (x1, y1, x2, y2, x3, y3);
        p.applyTransform (t);
        g.setColour (c);
        g.fillPath (p);
    };
    facet (15, 0, 0, 16, 15, 16, juce::Colour (190, 184, 170));
    facet (15, 0, 30, 16, 15, 16, juce::Colour (243, 234, 216));
    facet (0, 16, 15, 32, 15, 16, juce::Colour (70, 68, 64));
    facet (30, 16, 15, 32, 15, 16, juce::Colour (120, 116, 108));
}

namespace
{
    void useSoftwareRenderer (juce::Component& c)
    {
       #if JUCE_WINDOWS
        if (auto* peer = c.getPeer())
        {
            const auto engines = peer->getAvailableRenderingEngines();
            const int software = juce::jmax (0, engines.indexOf ("Software Renderer"));
            if (engines.size() > 1 && peer->getCurrentRenderingEngine() != software)
                peer->setCurrentRenderingEngine (software);
        }
       #else
        juce::ignoreUnused (c);
       #endif
    }

    struct CornerKeeper : public juce::ComponentListener
    {
        // the window got a new native window (shown again): draw it with the software renderer too
        void componentParentHierarchyChanged (juce::Component& c) override   { if (c.isOnDesktop()) useSoftwareRenderer (c); }
        void componentBeingDeleted (juce::Component& c) override             { c.removeComponentListener (this); }
    };
}

void keepCornersClear (juce::Component& c)
{
    static CornerKeeper keeper;              // holds nothing: one for every window
    c.removeComponentListener (&keeper);
    c.addComponentListener (&keeper);
    c.setOpaque (false);
    if (c.isOnDesktop())
        useSoftwareRenderer (c);
}

juce::Image appIcon()
{
    return juce::ImageCache::getFromMemory (BinaryData::obsidianicon_png, BinaryData::obsidianicon_pngSize);
}

//==============================================================================
void drawFlatButton (juce::Graphics& g, juce::Rectangle<float> r, bool on, Colour onColour, bool hoverOn)
{
    g.setColour (on ? onColour : (hoverOn ? hi : ctl));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (on ? onColour : cline);
    g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
}

//==============================================================================
LookAndFeel::LookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, bg);
    setColour (juce::DocumentWindow::backgroundColourId, bg);
    setColour (juce::DocumentWindow::textColourId, text);
    setColour (juce::TextButton::buttonColourId, ctl);
    setColour (juce::TextButton::buttonOnColourId, text);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, dark);
    setColour (juce::Label::textColourId, text);
    setColour (juce::ComboBox::backgroundColourId, bg);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::outlineColourId, cline);
    setColour (juce::ComboBox::arrowColourId, text);
    setColour (juce::PopupMenu::backgroundColourId, popBg.withAlpha (0.99f));   // not opaque: the corners are round
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, line2);
    setColour (juce::PopupMenu::highlightedTextColourId, text);
    setColour (juce::PopupMenu::headerTextColourId, mute);
    setColour (juce::TextEditor::backgroundColourId, field);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::outlineColourId, line2);
    setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (0xff6f7276));
    setColour (juce::TextEditor::highlightColourId, blue.withAlpha (0.35f));
    setColour (juce::TextEditor::highlightedTextColourId, juce::Colours::white);
    setColour (juce::CaretComponent::caretColourId, text);
    setColour (juce::ListBox::backgroundColourId, panel);
    setColour (juce::ListBox::textColourId, text);
    setColour (juce::ScrollBar::thumbColourId, juce::Colour (0xff55585e));
    setColour (juce::Slider::thumbColourId, text);
    setColour (juce::Slider::trackColourId, juce::Colour (0xff5a5c61));
    setColour (juce::Slider::backgroundColourId, well);
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxBackgroundColourId, well);
    setColour (juce::Slider::textBoxOutlineColourId, cline);
    setColour (juce::ToggleButton::textColourId, text);
    setColour (juce::ToggleButton::tickColourId, text);
    setColour (juce::ToggleButton::tickDisabledColourId, mute);
    setColour (juce::TreeView::backgroundColourId, panel);
    setColour (juce::AlertWindow::backgroundColourId, juce::Colour (0xff252628));
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::AlertWindow::outlineColourId, juce::Colour (0xff3e4044));
    setColour (juce::TooltipWindow::backgroundColourId, popBg);
    setColour (juce::TooltipWindow::textColourId, soft);
    setColour (juce::TooltipWindow::outlineColourId, cline);
    setColour (juce::ProgressBar::backgroundColourId, juce::Colour (0xff0d0e0f));
    setColour (juce::ProgressBar::foregroundColourId, blue);
}

juce::Typeface::Ptr LookAndFeel::getTypefaceForFont (const juce::Font& f)
{
    if (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName())
        return faces().inter[f.isBold() ? 2 : 0];
    if (f.getTypefaceName() == juce::Font::getDefaultMonospacedFontName())
        return faces().mono[f.isBold() ? 2 : 0];
    return juce::LookAndFeel_V4::getTypefaceForFont (f);
}

// Plain JUCE buttons look like the design's .sbtn (dialog buttons); "pri" is the light one.
void LookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const bool pri = b.getProperties()["pri"] || b.getToggleState();
    g.setColour (pri ? text : (over || down ? juce::Colour (0xff26272a) : field));
    g.fillRoundedRectangle (r, 7.0f);
    g.setColour (pri ? text : line2);
    g.drawRoundedRectangle (r, 7.0f, 1.0f);
}

void LookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    const bool pri = b.getProperties()["pri"] || b.getToggleState();
    g.setFont (font (12.0f, 600));
    g.setColour ((pri ? dark : text).withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.45f));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (10, 2), juce::Justification::centred, 1);
}

// Toggle buttons are the design's checkboxes (.ck)
void LookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    auto r = b.getLocalBounds().toFloat();
    if (over) { g.setColour (juce::Colour (0xff222325)); g.fillRoundedRectangle (r, 5.0f); }
    auto box = juce::Rectangle<float> (r.getX() + 6.0f, r.getCentreY() - 8.0f, 16.0f, 16.0f);
    const bool on = b.getToggleState();
    if (on)
    {
        g.setColour (text);
        g.fillRoundedRectangle (box, 4.0f);
        icon (g, Icons::check, box.reduced (2.5f), dark, 3.4f);
    }
    else
    {
        g.setColour (juce::Colour (0xff55585e));
        g.drawRoundedRectangle (box.reduced (0.75f), 4.0f, 1.5f);
    }
    g.setColour (on ? text : faint);
    g.setFont (font (12.5f));
    g.drawText (b.getButtonText(), r.withTrimmedLeft (32.0f), juce::Justification::centredLeft, true);
}

//==============================================================================
int LookAndFeel::getSliderThumbRadius (juce::Slider& s)
{
    return kindOf (s) == "vfader" ? 7 : 5;
}

void LookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                    juce::Slider::SliderStyle style, juce::Slider& s)
{
    auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
    if (style == juce::Slider::LinearVertical)
    {
        // the mixer's fader (.vfader): a dark slot and a ridged cap with a white line
        auto slot = juce::Rectangle<float> (r.getCentreX() - 2.5f, r.getY(), 5.0f, r.getHeight());
        g.setColour (juce::Colour (0xff0c0d0e));
        g.fillRoundedRectangle (slot, 2.5f);
        g.setColour (juce::Colour (0xff34363a));
        g.drawRoundedRectangle (slot.reduced (0.5f), 2.5f, 1.0f);
        auto cap = juce::Rectangle<float> (26.0f, 13.0f).withCentre ({ r.getCentreX(), pos });
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRoundedRectangle (cap.translated (0.0f, 2.0f).expanded (1.0f), 3.0f);
        juce::ColourGradient grad (juce::Colour (0xff34373b), cap.getX(), 0, juce::Colour (0xff34373b), cap.getRight(), 0, false);
        grad.addColour (0.5, juce::Colour (0xff55585e));
        g.setGradientFill (grad);
        g.fillRoundedRectangle (cap, 3.0f);
        g.setColour (white);
        g.fillRect (cap.withSizeKeepingCentre (cap.getWidth() - 2.0f, 2.0f));
        g.setColour (juce::Colour (0xff9a9ea4));
        g.drawRoundedRectangle (cap.reduced (0.5f), 3.0f, 1.0f);
        return;
    }
    // the thin fader inside a well (.fader): a 2 px line and a small ring
    g.setColour (juce::Colour (0xff5a5c61));
    g.fillRect (juce::Rectangle<float> (r.getX(), r.getCentreY() - 1.0f, r.getWidth(), 2.0f));
    auto knob = juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ pos, r.getCentreY() });
    g.setColour (well);
    g.fillEllipse (knob);
    g.setColour (juce::Colour (0xffd6d8db));
    g.drawEllipse (knob.reduced (0.75f), 1.5f);
}

void LookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&)
{
    auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (2.0f);
    auto size = juce::jmin (r.getWidth(), r.getHeight());
    auto c = r.withSizeKeepingCentre (size, size);
    auto angle = a0 + pos * (a1 - a0);
    juce::Path arc;
    arc.addCentredArc (c.getCentreX(), c.getCentreY(), size * 0.42f, size * 0.42f, 0, a0, a1, true);
    g.setColour (line2);
    g.strokePath (arc, juce::PathStrokeType (2.0f));
    juce::Path val;
    val.addCentredArc (c.getCentreX(), c.getCentreY(), size * 0.42f, size * 0.42f, 0, a0, angle, true);
    g.setColour (soft);
    g.strokePath (val, juce::PathStrokeType (2.0f));
    g.setColour (ctl);
    g.fillEllipse (c.reduced (size * 0.2f));
    g.setColour (text);
    g.drawLine ({ c.getCentre(), c.getCentre().getPointOnCircumference (size * 0.26f, angle) }, 1.6f);
}

void LookAndFeel::drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y, int w, int h, bool vertical,
                                 int thumbStart, int thumbSize, bool over, bool down)
{
    juce::ignoreUnused (x, y, w, h);
    auto t = vertical ? juce::Rectangle<int> (x + 2, thumbStart, w - 4, thumbSize) : juce::Rectangle<int> (thumbStart, y + 2, thumbSize, h - 4);
    g.setColour (juce::Colour (down ? 0xff8a8e94 : over ? 0xff74787e : 0xff5d6066));
    g.fillRoundedRectangle (t.toFloat(), 3.0f);
}

//==============================================================================
// pop-up menus: .pop (#2a2b2e, a 1 px #45474c edge, 9 px corners), .mi (30 px rows), .msep, .pop-t
void LookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
{
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h);
    g.setColour (popBg);
    g.fillRoundedRectangle (r, 9.0f);
    g.setColour (cline);
    g.drawRoundedRectangle (r.reduced (0.5f), 9.0f, 1.0f);
}

void LookAndFeel::drawPopupMenuBackgroundWithOptions (juce::Graphics& g, int w, int h, const juce::PopupMenu::Options&)
{
    drawPopupMenuBackground (g, w, h);
}

void LookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                                     bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& txt,
                                     const juce::String& keys, const juce::Drawable* ic, const juce::Colour* textColour)
{
    if (isSeparator)
    {
        g.setColour (juce::Colour (0xff3e4044));
        g.fillRect (area.reduced (4, 0).withSizeKeepingCentre (area.getWidth() - 8, 1));
        return;
    }
    auto r = area.toFloat();
    if (isTicked)              { g.setColour (juce::Colour (0xff36383c)); g.fillRoundedRectangle (r, 6.0f); }
    if (isHighlighted && isActive) { g.setColour (line2); g.fillRoundedRectangle (r, 6.0f); }

    auto inner = area.reduced (8, 0);
    const auto fg = (textColour != nullptr ? *textColour : text).withMultipliedAlpha (isActive ? 1.0f : 0.4f);
    if (ic != nullptr)
    {
        auto box = inner.removeFromLeft (14).withSizeKeepingCentre (14, 14).toFloat();
        if (auto* dp = dynamic_cast<const juce::DrawablePath*> (ic))
        {
            auto p = dp->getPath();
            p.applyTransform (fitBox (box, 24.0f));
            g.setColour (fg);
            g.strokePath (p, juce::PathStrokeType (2.0f * 14.0f / 24.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        else
            ic->drawWithin (g, box, juce::RectanglePlacement::centred, 1.0f);
        inner.removeFromLeft (9);
    }
    if (isTicked)
        icon (g, Icons::check, inner.removeFromRight (14).withSizeKeepingCentre (14, 14).toFloat(), text, 2.6f);
    if (hasSubMenu)
        icon (g, Icons::chev, inner.removeFromRight (12).withSizeKeepingCentre (10, 10).toFloat(), mute, 3.0f);
    if (keys.isNotEmpty())
    {
        g.setFont (font (11.0f));
        g.setColour (mute);
        g.drawText (keys, inner, juce::Justification::centredRight, false);
    }
    g.setFont (font (12.5f));
    g.setColour (fg);
    g.drawText (txt, inner, juce::Justification::centredLeft, true);
}

void LookAndFeel::drawPopupMenuSectionHeader (juce::Graphics& g, const juce::Rectangle<int>& area, const juce::String& txt)
{
    g.setFont (font (11.0f));
    g.setColour (mute);
    g.drawText (txt, area.withTrimmedLeft (8).withTrimmedRight (8), juce::Justification::centredLeft, true);
}

void LookAndFeel::getIdealPopupMenuItemSize (const juce::String& txt, bool isSeparator, int, int& w, int& h)
{
    if (isSeparator) { w = 50; h = 9; return; }
    h = 30;
    w = juce::GlyphArrangement::getStringWidthInt (font (12.5f), txt) + 16 + 23 + 70;
}

//==============================================================================
// selects: .gsel (the grid size: no box), .fsel (26 px, a box on the page colour), .ssel (settings: 32 px)
juce::Font LookAndFeel::getComboBoxFont (juce::ComboBox& b)
{
    auto k = kindOf (b);
    return font (k == "ssel" ? 12.5f : 12.0f, b.getProperties()["bold"] ? 600 : 400);
}

void LookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool down, int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h);
    auto k = kindOf (box);
    if (k == "gsel")
    {
        if (box.isMouseOver (true) || down) { g.setColour (hover); g.fillRoundedRectangle (r, 5.0f); }
    }
    else
    {
        const float rad = k == "ssel" ? 7.0f : 5.0f;
        g.setColour (k == "ssel" ? field : bg);
        g.fillRoundedRectangle (r, rad);
        g.setColour (k == "ssel" ? line2 : cline);
        g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);
    }
    auto arrow = juce::Rectangle<float> ((float) w - (k == "ssel" ? 24.0f : k == "gsel" ? 16.0f : 20.0f), 0, 12.0f, (float) h);
    icon (g, Icons::down, arrow.withSizeKeepingCentre (12.0f, 12.0f), k == "gsel" ? text : soft, 2.4f);
}

void LookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    auto k = kindOf (box);
    const int padL = k == "ssel" ? 10 : k == "gsel" ? 4 : 8, padR = k == "ssel" ? 28 : k == "gsel" ? 16 : 22;
    label.setBounds (padL, 0, box.getWidth() - padL - padR, box.getHeight());
    label.setFont (getComboBoxFont (box));
    label.setBorderSize ({});
    label.setJustificationType (juce::Justification::centredLeft);
}

juce::PopupMenu::Options LookAndFeel::getOptionsForComboBoxPopupMenu (juce::ComboBox& box, juce::Label& label)
{
    return juce::LookAndFeel_V4::getOptionsForComboBoxPopupMenu (box, label).withMinimumWidth (box.getWidth()).withStandardItemHeight (28);
}

//==============================================================================
// text boxes: .num (BPM, signature), .srch (search), .einp (export name), .rn (rename)
void LookAndFeel::fillTextEditorBackground (juce::Graphics& g, int w, int h, juce::TextEditor& e)
{
    auto k = kindOf (e);
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h);
    if (k == "num")       { g.setColour (juce::Colour (0xff26272a)); g.fillRoundedRectangle (r, 6.0f); }
    else if (k == "rn")   { g.setColour (well); g.fillRoundedRectangle (r, 3.0f); }
    else                  { g.setColour (field); g.fillRoundedRectangle (r, 6.0f); }
}

void LookAndFeel::drawTextEditorOutline (juce::Graphics& g, int w, int h, juce::TextEditor& e)
{
    auto k = kindOf (e);
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
    const bool focus = e.hasKeyboardFocus (true);
    if (k == "num")       g.setColour (focus ? juce::Colour (0xff6f7276) : juce::Colour (0xff34363a));
    else if (k == "rn")   g.setColour (juce::Colour (0xff6f7276));
    else if (k == "einp") g.setColour (focus ? juce::Colour (0xff6f7276) : cline);
    else                  g.setColour (focus ? juce::Colour (0xff6f7276) : line2);
    g.drawRoundedRectangle (r, k == "rn" ? 3.0f : 6.0f, 1.0f);
}

//==============================================================================
juce::Rectangle<int> LookAndFeel::getTooltipBounds (const juce::String& tip, juce::Point<int> pos, juce::Rectangle<int> parent)
{
    juce::AttributedString s;
    s.append (tip, font (11.5f), soft);
    juce::TextLayout tl;
    tl.createLayoutWithBalancedLineLengths (s, 320.0f);
    const int w = (int) std::ceil (tl.getWidth()) + 18, h = (int) std::ceil (tl.getHeight()) + 10;   // whole pixels up, so no word drops to a hidden line
    return juce::Rectangle<int> (pos.x > parent.getCentreX() ? pos.x - (w + 12) : pos.x + 12,
                                 pos.y > parent.getCentreY() ? pos.y - (h + 6) : pos.y + 18, w, h).constrainedWithin (parent);
}

void LookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& tip, int w, int h)
{
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h);
    g.setColour (popBg);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (cline);
    g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
    juce::AttributedString s;
    s.append (tip, font (11.5f), soft);
    juce::TextLayout tl;
    tl.createLayoutWithBalancedLineLengths (s, (float) w - 14.0f);
    tl.draw (g, r.reduced (8.0f, 5.0f).withWidth ((float) w - 14.0f));
}

void LookAndFeel::drawProgressBar (juce::Graphics& g, juce::ProgressBar&, int w, int h, double progress, const juce::String&)
{
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).withSizeKeepingCentre ((float) w, 8.0f);
    g.setColour (juce::Colour (0xff0d0e0f));
    g.fillRoundedRectangle (r, 4.0f);
    if (progress >= 0.0 && progress <= 1.0)
    {
        g.setColour (blue);
        g.fillRoundedRectangle (r.withWidth (r.getWidth() * (float) progress), 4.0f);
    }
}

void LookAndFeel::drawDocumentWindowTitleBar (juce::DocumentWindow& win, juce::Graphics& g, int w, int h, int, int, const juce::Image*, bool)
{
    // .wtitle: 34 px, the ruler colour, a dark line under it
    g.fillAll (ruler);
    g.setColour (edge);
    g.fillRect (0, h - 1, w, 1);
    g.setColour (win.isActiveWindow() ? text : dim);
    g.setFont (font (12.5f, 600));
    g.drawText (win.getName(), 12, 0, w - 120, h, juce::Justification::centredLeft, true);
}

// Message boxes look like the design's dialogs (.dlg): #252628, a #3e4044 edge, 12 px corners.
void LookAndFeel::drawAlertBox (juce::Graphics& g, juce::AlertWindow& alert, const juce::Rectangle<int>&, juce::TextLayout& layout)
{
    auto b = alert.getLocalBounds().toFloat();
    g.setColour (juce::Colour (0xff252628));
    g.fillRoundedRectangle (b, 12.0f);
    g.setColour (juce::Colour (0xff3e4044));
    g.drawRoundedRectangle (b.reduced (0.5f), 12.0f, 1.0f);
    g.setColour (text);
    layout.draw (g, juce::Rectangle<float> (22.0f, 22.0f, layout.getWidth(), (float) alert.getHeight() - 22.0f - getAlertWindowButtonHeight() - 20.0f));
}

void notify (const juce::String& title, const juce::String& message, juce::Component* near, bool warning)
{
    juce::Component::SafePointer<juce::Component> safe (near);
    juce::MessageManager::callAsync ([title, message, safe, warning]
    {
        auto o = juce::MessageBoxOptions().withIconType (warning ? juce::MessageBoxIconType::WarningIcon : juce::MessageBoxIconType::InfoIcon)
                                          .withTitle (title).withMessage (message).withButton ("OK");
        if (safe != nullptr)
            o = o.withAssociatedComponent (safe.getComponent());
        juce::AlertWindow::showAsync (o, [] (int) {});
    });
}
}
