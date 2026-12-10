#include "Theme.h"

namespace Theme
{
juce::Font ui (float size, bool bold)
{
    return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain));
}

juce::Font mono (float size, bool bold)
{
    return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), size, bold ? juce::Font::bold : juce::Font::plain));
}

void drawFlatButton (juce::Graphics& g, juce::Rectangle<float> r, bool on, Colour onColour, bool hover)
{
    g.setColour (on ? onColour : (hover ? ctlHi : ctl));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (on ? onColour : line2);
    g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
}

LookAndFeel::LookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, bg);
    setColour (juce::DocumentWindow::backgroundColourId, bg);
    setColour (juce::TextButton::buttonColourId, ctl);
    setColour (juce::TextButton::buttonOnColourId, ctlHi);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    setColour (juce::Label::textColourId, text);
    setColour (juce::ComboBox::backgroundColourId, well);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::outlineColourId, line2);
    setColour (juce::ComboBox::arrowColourId, soft);
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff2a2b2e));
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, blue.withAlpha (0.35f));
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour (juce::PopupMenu::headerTextColourId, dim);
    setColour (juce::TextEditor::backgroundColourId, well);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::outlineColourId, line2);
    setColour (juce::TextEditor::focusedOutlineColourId, blue);
    setColour (juce::TextEditor::highlightColourId, blue.withAlpha (0.4f));
    setColour (juce::CaretComponent::caretColourId, text);
    setColour (juce::ListBox::backgroundColourId, panel);
    setColour (juce::ListBox::textColourId, text);
    setColour (juce::ScrollBar::thumbColourId, juce::Colour (0xff55585e));
    setColour (juce::Slider::thumbColourId, text);
    setColour (juce::Slider::trackColourId, line2);
    setColour (juce::Slider::backgroundColourId, well);
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxBackgroundColourId, well);
    setColour (juce::Slider::textBoxOutlineColourId, line2);
    setColour (juce::ToggleButton::textColourId, text);
    setColour (juce::ToggleButton::tickColourId, blue);
    setColour (juce::ToggleButton::tickDisabledColourId, mute);
    setColour (juce::TreeView::backgroundColourId, panel);
    setColour (juce::TableHeaderComponent::backgroundColourId, bar);
    setColour (juce::TableHeaderComponent::textColourId, text);
    setColour (juce::AlertWindow::backgroundColourId, panel);
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::AlertWindow::outlineColourId, line2);
    setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xff2a2b2e));
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::TooltipWindow::outlineColourId, line2);
    setColour (juce::ProgressBar::backgroundColourId, well);
    setColour (juce::ProgressBar::foregroundColourId, blue);
    setColour (juce::TabbedButtonBar::tabTextColourId, soft);
    setColour (juce::TabbedButtonBar::frontTextColourId, juce::Colours::white);
    setColour (juce::TabbedComponent::backgroundColourId, panel);
    setColour (juce::TabbedComponent::outlineColourId, line);
}

void LookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base, bool hover, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    auto c = b.getToggleState() ? b.findColour (juce::TextButton::buttonOnColourId) : base;
    if (down)       c = c.brighter (0.15f);
    else if (hover) c = c.brighter (0.08f);
    g.setColour (c);
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (b.getToggleState() ? c : line2);
    g.drawRoundedRectangle (r, 4.0f, 1.0f);
}

void LookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId)
                  .withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (6, 2), juce::Justification::centred, 1);
}

void LookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                    juce::Slider::SliderStyle style, juce::Slider& s)
{
    const bool vertical = style == juce::Slider::LinearVertical;
    auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
    if (vertical)
    {
        auto track = juce::Rectangle<float> (r.getCentreX() - 2.0f, r.getY(), 4.0f, r.getHeight());
        g.setColour (well);
        g.fillRoundedRectangle (track, 2.0f);
        auto cap = juce::Rectangle<float> (0, 0, juce::jmin (26.0f, r.getWidth()), 12.0f).withCentre ({ r.getCentreX(), pos });
        g.setColour (juce::Colour (0xffd9dce0));
        g.fillRoundedRectangle (cap, 2.5f);
        g.setColour (dark);
        g.fillRect (cap.withSizeKeepingCentre (cap.getWidth() - 6.0f, 1.5f));
    }
    else
    {
        auto track = juce::Rectangle<float> (r.getX(), r.getCentreY() - 1.0f, r.getWidth(), 2.0f);
        g.setColour (line2);
        g.fillRect (track);
        if (s.getProperties()["bipolar"])
        {
            auto mid = r.getCentreX();
            g.setColour (soft);
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (mid, pos), track.getY(), juce::jmax (mid, pos), track.getBottom()));
        }
        g.setColour (text);
        g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ pos, r.getCentreY() }));
        g.setColour (dark);
        g.drawEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ pos, r.getCentreY() }), 1.0f);
    }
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
    g.setColour (blue);
    g.strokePath (val, juce::PathStrokeType (2.0f));
    g.setColour (ctlHi);
    g.fillEllipse (c.reduced (size * 0.2f));
    auto p = c.getCentre().getPointOnCircumference (size * 0.26f, angle);
    g.setColour (text);
    g.drawLine ({ c.getCentre(), p }, 1.6f);
}

void LookAndFeel::drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y, int w, int h, bool vertical,
                                 int thumbStart, int thumbSize, bool over, bool down)
{
    g.setColour (bg);
    g.fillRect (x, y, w, h);
    auto t = vertical ? juce::Rectangle<int> (x + 2, thumbStart, w - 4, thumbSize) : juce::Rectangle<int> (thumbStart, y + 2, thumbSize, h - 4);
    g.setColour (juce::Colour (down ? 0xff7a7e85 : over ? 0xff676b72 : 0xff4d5056));
    g.fillRoundedRectangle (t.toFloat(), 3.0f);
}

void LookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
    g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (line2);
    g.drawRoundedRectangle (r, 4.0f, 1.0f);
    juce::Path arrow;
    auto ax = (float) w - 12.0f, ay = (float) h * 0.5f;
    arrow.addTriangle (ax - 4.0f, ay - 2.0f, ax + 4.0f, ay - 2.0f, ax, ay + 3.0f);
    g.setColour (soft);
    g.fillPath (arrow);
}

void LookAndFeel::drawTextEditorOutline (juce::Graphics& g, int w, int h, juce::TextEditor& e)
{
    g.setColour (e.hasKeyboardFocus (true) ? blue : line2);
    g.drawRoundedRectangle (juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f), 4.0f, 1.0f);
}

void LookAndFeel::fillTextEditorBackground (juce::Graphics& g, int w, int h, juce::TextEditor& e)
{
    g.setColour (e.findColour (juce::TextEditor::backgroundColourId));
    g.fillRoundedRectangle (juce::Rectangle<float> (0, 0, (float) w, (float) h), 4.0f);
}
}

// Message boxes: a flat panel with a thin coloured edge instead of JUCE's big icon.
void Theme::LookAndFeel::drawAlertBox (juce::Graphics& g, juce::AlertWindow& alert, const juce::Rectangle<int>&, juce::TextLayout& layout)
{
    auto b = alert.getLocalBounds().toFloat();
    g.setColour (panel);
    g.fillRoundedRectangle (b, 6.0f);
    g.setColour (line2);
    g.drawRoundedRectangle (b.reduced (0.5f), 6.0f, 1.0f);

    auto type = alert.getAlertType();
    if (type != juce::MessageBoxIconType::NoIcon)
    {
        g.setColour (type == juce::MessageBoxIconType::WarningIcon ? juce::Colour (0xffe8a33d) : blue);
        g.fillRoundedRectangle (b.removeFromLeft (4.0f).reduced (0.0f, 6.0f).translated (6.0f, 0.0f), 2.0f);
    }
    g.setColour (text);
    layout.draw (g, juce::Rectangle<float> (26.0f, 26.0f, layout.getWidth(), (float) alert.getHeight() - 26.0f - getAlertWindowButtonHeight() - 20.0f));
}

void Theme::notify (const juce::String& title, const juce::String& message, juce::Component* near, bool warning)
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
