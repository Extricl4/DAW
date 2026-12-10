#include "Widgets.h"

using namespace Theme;

namespace
{
    // the design's MONO / STEREO marks: one ring, or two
    void rings (juce::Graphics& g, juce::Rectangle<float> r, bool two, juce::Colour c)
    {
        const float s = juce::jmin (r.getWidth() / 18.0f, r.getHeight() / 12.0f);
        auto ctr = r.getCentre();
        auto ring = [&] (float cx)
        {
            g.drawEllipse (juce::Rectangle<float> (8.4f * s, 8.4f * s).withCentre ({ ctr.x + (cx - 9.0f) * s, ctr.y }), 1.7f * s);
        };
        g.setColour (c);
        if (two) { ring (6.2f); ring (11.8f); } else ring (9.0f);
    }
}

void DButton::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    const bool over = isMouseOver() && isEnabled();
    const float alpha = isEnabled() ? 1.0f : 0.35f;
    auto drawIcon = [&] (juce::Colour c, float size = -1.0f)
    {
        if (iconPath == nullptr) return;
        const float sz = size > 0 ? size : iconSize;
        Theme::icon (g, iconPath, juce::Rectangle<float> (sz, sz).withCentre (r.getCentre()), c.withMultipliedAlpha (alpha), iconStroke);
    };
    auto drawText = [&] (juce::Colour c, juce::Font f, juce::Justification j = juce::Justification::centred, juce::Rectangle<float> a = {})
    {
        g.setColour (c.withMultipliedAlpha (alpha));
        g.setFont (f);
        g.drawText (text, a.isEmpty() ? r : a, j, true);
    };

    switch (kind)
    {
        case Kind::tbtn:
            if (pressed)   { g.setColour (line2); g.fillRoundedRectangle (r, 6.0f); }
            else if (over) { g.setColour (hover); g.fillRoundedRectangle (r, 6.0f); }
            drawText (Theme::text, font (13.0f, 500));
            break;

        case Kind::ib:
        case Kind::ibGrp:
        case Kind::ibPanel:
        case Kind::ibLoop:
        {
            const float rad = kind == Kind::ibGrp ? 5.0f : 6.0f;
            auto fg = kind == Kind::ib ? soft : kind == Kind::ibPanel ? mute : dim;
            if (pressed && tone == Tone::pw)    fg = blue;            // a plugin window's power button (.pwr)
            else if (tone == Tone::pw)          fg = mute;
            if (pressed && tone != Tone::pw)
            {
                if (kind == Kind::ibLoop)       { g.setColour (juce::Colour (0x299fd0ff)); fg = loop; }
                else if (kind == Kind::ibPanel) { g.setColour (juce::Colour (0xff36383c)); fg = juce::Colours::white; }
                else                            { g.setColour (hi); fg = juce::Colours::white; }
                g.fillRoundedRectangle (r, rad);
            }
            else if (over) { g.setColour (hover); g.fillRoundedRectangle (r, rad); }
            if (kind == Kind::ibPanel)
            {
                // a window outline with one side filled: tracks (left), controls (bottom), browser (right)
                auto box = juce::Rectangle<float> (18.0f, 18.0f).withCentre (r.getCentre());
                const float s = 18.0f / 24.0f;
                auto frame = juce::Rectangle<float> (box.getX() + 3 * s, box.getY() + 4 * s, 18 * s, 16 * s);
                g.setColour (fg);
                g.drawRoundedRectangle (frame, 2.5f * s, 1.6f * s);
                juce::Rectangle<float> part;
                if (text == "left")        part = { box.getX() + 5.5f * s, box.getY() + 6.5f * s, 4 * s, 11 * s };
                else if (text == "bottom") part = { box.getX() + 5.5f * s, box.getY() + 13 * s, 13 * s, 4.5f * s };
                else                       part = { box.getX() + 14.5f * s, box.getY() + 6.5f * s, 4 * s, 11 * s };
                g.fillRoundedRectangle (part, 1.0f * s);
            }
            else
                drawIcon (fg);
            break;
        }

        case Kind::sq:
        {
            auto bgc = ctl, fg = Theme::text, border = cline;
            if (tone == Tone::au) fg = dim;
            if (pressed)
                switch (tone)
                {
                    case Tone::m:   bgc = mOn; fg = dark; break;
                    case Tone::s:   bgc = sOn; fg = dark; break;
                    case Tone::arm: bgc = arm; break;
                    case Tone::mon: bgc = mon; fg = dark; break;
                    case Tone::au:  bgc = autoC; border = autoC; fg = dark; break;
                    case Tone::snd: bgc = Theme::text; fg = dark; break;
                    default: break;
                }
            g.setColour (bgc);
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (border);
            g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
            if (tone == Tone::arm)
            {
                g.setColour (pressed ? dark : mute);
                g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre (r.getCentre()));
            }
            else if (tone == Tone::ch)
                rings (g, juce::Rectangle<float> (16.0f, 11.0f).withCentre (r.getCentre()), stereo, fg);
            else if (iconPath != nullptr)
                drawIcon (fg);
            else
                drawText (fg, font (12.0f, 600));
            break;
        }

        case Kind::btn:
        {
            g.setColour (pressed ? Theme::text : over ? juce::Colour (0xff333539) : ctl);
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (pressed ? Theme::text : cline);
            g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
            drawText (pressed ? dark : Theme::text, font (12.0f));
            break;
        }

        case Kind::sbtn:
        {
            g.setColour (primary ? Theme::text : over ? juce::Colour (0xff26272a) : field);
            g.fillRoundedRectangle (r, 7.0f);
            g.setColour (primary ? Theme::text : line2);
            g.drawRoundedRectangle (r.reduced (0.5f), 7.0f, 1.0f);
            drawText (primary ? dark : Theme::text, font (12.0f, 600));
            break;
        }

        case Kind::open:
            g.setColour (over ? line2 : juce::Colour (0xff303236));
            g.fillRoundedRectangle (r, 5.0f);
            drawText (juce::Colour (0xffd6d8db), font (11.0f));
            break;

        case Kind::cbtn:
            if (over) { g.setColour (juce::Colour (0xff36383c)); tone == Tone::pw ? g.fillEllipse (r) : g.fillRoundedRectangle (r, 4.0f); }
            drawIcon (tone == Tone::pw ? (pressed ? Theme::text : juce::Colour (0xff55585e)) : faint);
            break;

        case Kind::ftab:
        {
            // a tab hanging from the top of the bottom bar: square top, 8 px round bottom corners
            auto t = pressed ? r : r.withTrimmedTop (1.0f).withHeight (31.0f);
            juce::Path p;
            p.addRoundedRectangle (t.getX(), t.getY(), t.getWidth(), t.getHeight(), 8.0f, 8.0f, false, false, true, true);
            g.setColour (pressed ? panel : juce::Colour (0xff2b2c2f));
            g.fillPath (p);
            g.setColour (pressed ? edge : juce::Colour (0xff1c1d1f));
            juce::Path edgeLine;
            edgeLine.addRoundedRectangle (t.getX() + 0.5f, t.getY() - 2.0f, t.getWidth() - 1.0f, t.getHeight() + 1.5f, 8.0f, 8.0f, false, false, true, true);
            g.strokePath (edgeLine, juce::PathStrokeType (1.0f));
            drawText (pressed ? juce::Colours::white : over ? soft : mute, font (12.5f, 600), juce::Justification::centred, t);
            break;
        }

        case Kind::tpPlay:
        case Kind::tpRec:
        {
            const bool lit = pressed;
            if (lit)       { g.setColour (kind == Kind::tpPlay ? Theme::text : rec); g.fillRoundedRectangle (r, 6.0f); }
            else if (over) { g.setColour (hover); g.fillRoundedRectangle (r, 6.0f); }
            auto box = juce::Rectangle<float> (15.0f, 15.0f).withCentre (r.getCentre());
            if (kind == Kind::tpPlay)
                iconFill (g, Icons::play, box, lit ? dark : Theme::text);
            else
            {
                g.setColour (lit ? juce::Colours::white : rec);
                g.fillEllipse (juce::Rectangle<float> (box.getWidth() * 14.0f / 24.0f, box.getHeight() * 14.0f / 24.0f).withCentre (box.getCentre()));
            }
            break;
        }

        case Kind::met:
            if (pressed) { g.setColour (Theme::text); g.fillRoundedRectangle (r, 5.0f); }
            drawIcon (pressed ? dark : dim);
            break;

        case Kind::navi:
        {
            if (pressed)   { g.setColour (juce::Colour (0xff34363a)); g.fillRoundedRectangle (r, 7.0f); }
            else if (over) { g.setColour (juce::Colour (0xff2a2b2e)); g.fillRoundedRectangle (r, 7.0f); }
            const auto fg = pressed ? juce::Colours::white : juce::Colour (0xffb9bcc2);
            if (iconPath != nullptr)
                Theme::icon (g, iconPath, juce::Rectangle<float> (r.getX() + 10.0f, r.getCentreY() - 7.5f, 15.0f, 15.0f), fg, 2.0f);
            drawText (fg, font (12.5f, 500), juce::Justification::centredLeft, r.withTrimmedLeft (35.0f));
            break;
        }

        case Kind::seg:
            if (pressed) { g.setColour (line2); g.fillRoundedRectangle (r, 5.0f); }
            drawText (pressed ? juce::Colours::white : dim, font (12.0f, 600));
            break;

        case Kind::eseg:
            // the export dialog's two-way switch (.eseg): the outline is drawn by the dialog
            g.setColour (pressed ? hi : ctl);
            g.fillRect (r);
            drawText (pressed ? white : dim, font (12.0f, 500));
            break;

        case Kind::bcat:
        {
            // a browser category: chevron (turned when open), name in small caps, count at the right
            auto chev = juce::Rectangle<float> (r.getX() + 6.0f, r.getCentreY() - 5.0f, 10.0f, 10.0f);
            {
                juce::Graphics::ScopedSaveState s (g);
                if (pressed) g.addTransform (juce::AffineTransform::rotation (juce::MathConstants<float>::halfPi, chev.getCentreX(), chev.getCentreY()));
                Theme::icon (g, Icons::chev, chev, dim, 3.0f);
            }
            g.setColour (dim);
            g.setFont (font (10.5f, 700).withExtraKerningFactor (0.06f));
            g.drawText (text, r.withTrimmedLeft (22.0f).withTrimmedRight (30.0f), juce::Justification::centredLeft, true);
            g.setColour (juce::Colour (0xff6f7276));
            g.setFont (font (10.5f, 500));
            g.drawText (sub, r.withTrimmedRight (6.0f), juce::Justification::centredRight, false);
            break;
        }

        case Kind::lnk:
            g.setColour (over ? juce::Colours::white : juce::Colour (0xffd6d8db));
            g.setFont (font (10.5f, 700).withExtraKerningFactor (0.06f));
            g.drawText (text, r, juce::Justification::centredRight, false);
            break;
    }
}

void DButton::addItem (juce::PopupMenu& m, int id, const juce::String& label, const char* ic, bool enabled, juce::Colour colour, const juce::String& keys)
{
    juce::PopupMenu::Item it (label);
    it.itemID = id;
    it.isEnabled = enabled;
    if (ic != nullptr) it.image = Theme::iconDrawable (ic, colour.isTransparent() ? Theme::text : colour);
    if (! colour.isTransparent()) it.colour = colour;
    it.shortcutKeyDescription = keys;
    m.addItem (std::move (it));
}

//==============================================================================
// .catch: an invisible layer over the window; clicking it closes the pop-up
struct Pop::Catcher : public juce::Component
{
    Pop& pop;
    explicit Catcher (Pop& p) : pop (p)   { setInterceptsMouseClicks (true, false); }
    void mouseDown (const juce::MouseEvent&) override  { pop.dismiss(); }
};

Pop* Pop::show (std::unique_ptr<juce::Component> content, const juce::String& title, juce::Point<int> screenPos)
{
    close();
    if (host == nullptr || content == nullptr)
        return nullptr;
    auto* p = new Pop();
    p->title = title;
    p->body = std::move (content);
    p->addAndMakeVisible (*p->body);

    auto* catcher = new Catcher (*p);
    host->addAndMakeVisible (catcher);
    catcher->setBounds (host->getLocalBounds());
    host->addAndMakeVisible (p);
    p->getProperties().set ("catcher", (juce::int64) (juce::pointer_sized_int) catcher);

    // .pop: 6 px padding, the title row (.pop-t) on top; opens at the mouse, kept inside the window
    const int titleH = title.isNotEmpty() ? 25 : 0;
    const int w = p->body->getWidth() + 12, h = p->body->getHeight() + 12 + titleH;
    auto at = host->getLocalPoint (nullptr, screenPos);
    at.x = juce::jlimit (6, juce::jmax (6, host->getWidth() - w), at.x);
    at.y = juce::jlimit (6, juce::jmax (6, host->getHeight() - h), at.y);
    p->setBounds (juce::Rectangle<int> (at.x, at.y, w, h).expanded (margin));
    p->setWantsKeyboardFocus (true);
    current = p;
    p->grabKeyboardFocus();
    return p;
}

void Pop::dismiss()
{
    if (closing) return;
    closing = true;
    setVisible (false);
    auto* catcher = (juce::Component*) (juce::pointer_sized_int) (juce::int64) getProperties()["catcher"];
    if (current == this) current = nullptr;
    auto cb = std::move (onClose);
    // deleted after this event is done (a click inside us may still be running)
    juce::MessageManager::callAsync ([self = juce::Component::SafePointer<Pop> (this), catcher = juce::Component::SafePointer<juce::Component> (catcher)]
    {
        delete catcher.getComponent();
        delete self.getComponent();
    });
    if (cb) cb();
}

void Pop::paint (juce::Graphics& g)
{
    auto box = getLocalBounds().reduced (margin);
    auto r = box.toFloat();
    // shadow: 0 14px 36px rgba(0,0,0,.55)
    shadow.draw (g, box, 9.0f, juce::Colours::black.withAlpha (0.55f), 36, { 0, 14 });
    g.setColour (Theme::popBg);
    g.fillRoundedRectangle (r, 9.0f);
    g.setColour (Theme::cline);
    g.drawRoundedRectangle (r.reduced (0.5f), 9.0f, 1.0f);
    if (title.isNotEmpty())
    {
        g.setColour (Theme::mute);
        g.setFont (Theme::font (11.0f));
        g.drawText (title, juce::Rectangle<int> (box.getX() + 6 + 8, box.getY() + 6 + 4, box.getWidth() - 28, 15), juce::Justification::centredLeft, true);
    }
}

void Pop::resized()
{
    if (body != nullptr)
        body->setTopLeftPosition (margin + 6, margin + 6 + (title.isNotEmpty() ? 25 : 0));
}

bool Pop::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey) { dismiss(); return true; }
    return false;
}
