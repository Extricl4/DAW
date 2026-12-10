#include "StartWindow.h"
#include <map>

namespace
{
    const juce::Colour cream { 0xfff3ead8 }, sand { 0xffbeb8aa }, ink { 0xff141416 };
    const juce::Colour leftBg { 0xff1b1c1f }, rightBg { 0xff16171a }, rowHover { 0xff23252a }, line { 0xff2c2e33 };

    // the gem, faint: drawn through a see-through layer so its four facets keep their shading
    void drawFaintGem (juce::Graphics& g, juce::Rectangle<float> r, float alpha)
    {
        g.beginTransparencyLayer (alpha);
        Theme::drawGem (g, r);
        g.endTransparencyLayer();
    }

    juce::String shortFolder (const juce::File& f)
    {
        auto docs = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
        auto dir = f.getParentDirectory();
        if (dir.isAChildOf (docs))
            return "Documents" + juce::File::getSeparatorString() + dir.getRelativePathFrom (docs);
        return dir.getFullPathName();
    }

    // New project / Open other: a big flat button (filled cream, or outlined)
    struct HubButton : public juce::Button
    {
        HubButton (const juce::String& t, const juce::String& sub, bool primary)
            : juce::Button (t), subtitle (sub), filled (primary)
        {
            setWantsKeyboardFocus (false);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }
        juce::String subtitle;
        bool filled;
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            auto r = getLocalBounds().toFloat().reduced (0.5f);
            if (filled)
            {
                g.setColour (down ? cream.darker (0.12f) : over ? cream.brighter (0.05f) : cream);
                g.fillRoundedRectangle (r, 9.0f);
            }
            else
            {
                g.setColour (over ? juce::Colour (0xff25272b) : juce::Colour (0xff1f2023));
                g.fillRoundedRectangle (r, 9.0f);
                g.setColour (over ? juce::Colour (0xff5a5d63) : juce::Colour (0xff3a3c41));
                g.drawRoundedRectangle (r, 9.0f, 1.0f);
            }
            auto text = getLocalBounds().reduced (16, 0);
            g.setColour (filled ? ink : Theme::white);
            g.setFont (Theme::font (14.0f, 600));
            if (subtitle.isEmpty())
                g.drawText (getButtonText(), text, juce::Justification::centredLeft, false);
            else
            {
                g.drawText (getButtonText(), text.withTrimmedBottom (getHeight() / 2 - 2), juce::Justification::bottomLeft, false);
                g.setColour (filled ? ink.withAlpha (0.6f) : Theme::dim);
                g.setFont (Theme::font (11.5f));
                g.drawText (subtitle, text.withTrimmedTop (getHeight() / 2 + 2), juce::Justification::topLeft, false);
            }
        }
    };

    // the projects, one row each: name, folder, when it was last changed; x (on hover) takes it off the list
    struct ProjectList : public juce::Component
    {
        juce::Array<juce::File> files;
        std::function<void (const juce::File&)> onPick, onForget;
        int hover = -1;
        static constexpr int rowH = 56;

        juce::Rectangle<int> rowArea (int i) const   { return { 0, i * rowH, getWidth(), rowH }; }
        juce::Rectangle<int> forgetArea (int i) const { return rowArea (i).removeFromRight (40).withSizeKeepingCentre (24, 24); }

        void paint (juce::Graphics& g) override
        {
            for (int i = 0; i < files.size(); ++i)
            {
                auto r = rowArea (i);
                if (! g.clipRegionIntersects (r)) continue;
                const auto& f = files.getReference (i);
                if (i == hover)
                {
                    g.setColour (rowHover);
                    g.fillRoundedRectangle (r.reduced (0, 2).toFloat(), 8.0f);
                }
                else if (i > 0)
                {
                    g.setColour (line.withAlpha (0.6f));
                    g.fillRect (r.getX() + 12, r.getY(), r.getWidth() - 24, 1);
                }
                auto in = r.reduced (12, 0);
                auto badge = in.removeFromLeft (34).withSizeKeepingCentre (34, 34).toFloat();
                g.setColour (juce::Colour (0xff26282c));
                g.fillRoundedRectangle (badge, 8.0f);
                Theme::drawGem (g, badge.reduced (9.0f));
                in.removeFromLeft (12);
                in.removeFromRight (40);                                       // room for x
                auto when = StartWindow::whenChanged (f.getLastModificationTime());
                g.setFont (Theme::font (11.5f));
                const int ww = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), when) + 4;
                g.setColour (Theme::dim);
                g.drawText (when, in.removeFromRight (ww), juce::Justification::centredRight, false);
                in.removeFromRight (12);
                g.setColour (Theme::white);
                g.setFont (Theme::font (13.5f, 600));
                g.drawText (f.getFileNameWithoutExtension(), in.withTrimmedBottom (rowH / 2 - 1), juce::Justification::bottomLeft, true);
                g.setColour (Theme::faint);
                g.setFont (Theme::font (11.0f));
                g.drawText (shortFolder (f), in.withTrimmedTop (rowH / 2 + 3), juce::Justification::topLeft, true);
                if (i == hover)
                {
                    auto x = forgetArea (i);
                    const bool onX = x.contains (getMouseXYRelative());
                    if (onX)
                    {
                        g.setColour (juce::Colour (0xff34373c));
                        g.fillRoundedRectangle (x.toFloat(), 6.0f);
                    }
                    Theme::icon (g, Theme::Icons::x, x.toFloat().reduced (6.0f), onX ? Theme::white : Theme::dim, 2.0f);
                }
            }
        }
        int rowAt (juce::Point<int> p) const          { return p.y >= 0 && p.y < files.size() * rowH && p.x >= 0 && p.x < getWidth() ? p.y / rowH : -1; }
        void setHover (int h)                         { if (h != hover) { hover = h; repaint(); } else if (h >= 0) repaint (rowArea (h)); }
        void mouseMove (const juce::MouseEvent& e) override
        {
            setHover (rowAt (e.getPosition()));
            setMouseCursor (hover >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        }
        void mouseExit (const juce::MouseEvent&) override  { setHover (-1); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            const int i = rowAt (e.getPosition());
            if (i < 0 || e.mouseWasDraggedSinceMouseDown()) return;
            auto f = files[i];
            if (forgetArea (i).contains (e.getPosition()))
            {
                files.remove (i);
                hover = -1;
                setSize (getWidth(), files.size() * rowH);
                repaint();
                if (onForget) onForget (f);
                return;
            }
            if (onPick) onPick (f);
        }
    };

    // "Show at start": a small check box and its words
    struct ShowAtStart : public juce::Button
    {
        ShowAtStart() : juce::Button ("Show this window at start") { setClickingTogglesState (true); setWantsKeyboardFocus (false); }
        void paintButton (juce::Graphics& g, bool over, bool) override
        {
            auto box = juce::Rectangle<float> (0.0f, (getHeight() - 16) * 0.5f, 16.0f, 16.0f).reduced (0.5f);
            if (getToggleState())
            {
                g.setColour (cream);
                g.fillRoundedRectangle (box, 4.0f);
                juce::Path tick;
                tick.startNewSubPath (box.getX() + 4.0f, box.getCentreY());
                tick.lineTo (box.getX() + 7.0f, box.getBottom() - 4.5f);
                tick.lineTo (box.getRight() - 3.5f, box.getY() + 4.5f);
                g.setColour (ink);
                g.strokePath (tick, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            else
            {
                g.setColour (over ? juce::Colour (0xff7a7d83) : juce::Colour (0xff55585e));
                g.drawRoundedRectangle (box, 4.0f, 1.2f);
            }
            g.setColour (over ? Theme::soft : Theme::dim);
            g.setFont (Theme::font (12.0f));
            g.drawText (getButtonText(), getLocalBounds().withTrimmedLeft (24), juce::Justification::centredLeft, false);
        }
    };
}

//==============================================================================
struct StartWindow::Content : public juce::Component
{
    Content (StartWindow& w, Session& s, juce::PropertiesFile& p) : owner (w), session (s), props (p)
    {
        setOpaque (true);
        list.files = StartWindow::projects (s, p, 14);
        list.onPick = [this] (const juce::File& f) { owner.finish ([o = &owner, f] { if (o->onOpen) o->onOpen (f); }); };
        list.onForget = [this] (const juce::File& f)
        {
            auto recent = juce::StringArray::fromLines (props.getValue ("recent"));
            recent.removeString (f.getFullPathName());
            props.setValue ("recent", recent.joinIntoString ("\n"));
            auto hidden = juce::StringArray::fromLines (props.getValue ("startHidden"));     // not listed again (the file stays)
            hidden.addIfNotAlreadyThere (f.getFullPathName());
            props.setValue ("startHidden", hidden.joinIntoString ("\n"));
            repaint();
        };
        viewport.setViewedComponent (&list, false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);
        addAndMakeVisible (newBtn);
        addAndMakeVisible (openBtn);
        addAndMakeVisible (atStart);
        newBtn.onClick  = [this] { owner.finish ({}); };                     // the new, empty project is already open
        openBtn.onClick = [this] { owner.finish ([o = &owner] { if (o->onOpenOther) o->onOpenOther(); }); };
        atStart.setToggleState (props.getBoolValue ("showStartWindow", true), juce::dontSendNotification);
        atStart.onClick = [this] { props.setValue ("showStartWindow", atStart.getToggleState()); };
        setSize (880, 560);
    }

    StartWindow& owner;
    Session& session;
    juce::PropertiesFile& props;
    ProjectList list;
    juce::Viewport viewport;
    HubButton newBtn { "New project", "An empty song to start from", true },
              openBtn { juce::String::fromUTF8 ("Open other\xe2\x80\xa6"), "A project somewhere else", false };
    ShowAtStart atStart;
    static constexpr int leftW = 300;

    void resized() override
    {
        auto left = getLocalBounds().removeFromLeft (leftW).reduced (28, 0);
        newBtn.setBounds (left.getX(), 262, left.getWidth(), 56);
        openBtn.setBounds (left.getX(), 262 + 56 + 10, left.getWidth(), 56);
        atStart.setBounds (left.getX(), getHeight() - 46, left.getWidth(), 24);

        auto right = getLocalBounds().withTrimmedLeft (leftW).reduced (22, 0).withTrimmedTop (74).withTrimmedBottom (18);
        viewport.setBounds (right);
        list.setSize (right.getWidth() - (list.files.size() * ProjectList::rowH > right.getHeight() ? 10 : 0), list.files.size() * ProjectList::rowH);
    }

    void paint (juce::Graphics& g) override
    {
        const auto w = (float) getWidth(), h = (float) getHeight();
        // the right side, with the gem huge and faint, partly off the edge
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1a1b1f), w * 0.75f, h * 0.2f, rightBg, w * 0.3f, h, true));
        g.fillAll();
        drawFaintGem (g, { w - 330.0f, h - 400.0f, 420.0f, 448.0f }, 0.055f);

        // the left side: the gem, the name, the build
        auto left = getLocalBounds().removeFromLeft (leftW).toFloat();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff202125), 0.0f, 0.0f, leftBg, 0.0f, h, false));
        g.fillRect (left);
        g.setColour (line);
        g.fillRect (left.getRight() - 1.0f, 0.0f, 1.0f, h);
        {
            // a soft glow behind the gem
            const juce::Point<float> c (left.getCentreX(), 104.0f);
            g.setGradientFill (juce::ColourGradient (cream.withAlpha (0.10f), c, cream.withAlpha (0.0f), c.translated (0.0f, 90.0f), true));
            g.fillEllipse (juce::Rectangle<float> (180.0f, 180.0f).withCentre (c));
            Theme::drawGem (g, juce::Rectangle<float> (78.0f, 84.0f).withCentre (c));
        }
        g.setColour (Theme::white);
        g.setFont (Theme::font (25.0f, 700));
        g.drawText (APP_NAME, juce::Rectangle<float> (0.0f, 168.0f, left.getWidth(), 32.0f), juce::Justification::centred, false);
        const juce::String build (APP_BUILD);
        g.setColour (Theme::faint);
        g.setFont (Theme::mono (11.0f));
        g.drawText (build.isNotEmpty() ? "Build " + build : juce::String ("Development build"),
                    juce::Rectangle<float> (0.0f, 202.0f, left.getWidth(), 18.0f), juce::Justification::centred, false);

        // the list's heading, or what to do when there's nothing yet
        auto right = getLocalBounds().withTrimmedLeft (leftW).reduced (34, 0);
        g.setColour (Theme::white);
        g.setFont (Theme::font (16.0f, 600));
        g.drawText ("Your projects", right.withY (30).withHeight (24), juce::Justification::centredLeft, false);
        if (! list.files.isEmpty())
        {
            g.setColour (Theme::faint);
            g.setFont (Theme::font (11.5f));
            g.drawText ("Click one to open it", right.withY (30).withHeight (24), juce::Justification::centredRight, false);
        }
        else
        {
            g.setColour (Theme::soft);
            g.setFont (Theme::font (14.0f, 600));
            g.drawText ("No saved projects yet", right.withY (220).withHeight (22), juce::Justification::centred, false);
            g.setColour (Theme::dim);
            g.setFont (Theme::font (12.0f));
            g.drawText ("The ones you save show up here, newest first.", right.withY (246).withHeight (20), juce::Justification::centred, false);
        }
    }
};

//==============================================================================
StartWindow::StartWindow (Session& s, juce::PropertiesFile& p)
    : juce::DocumentWindow (APP_NAME, juce::Colour (0xff16171a), juce::DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    setIcon (Theme::appIcon());
    content = std::make_unique<Content> (*this, s, p);
    setContentNonOwned (content.get(), true);
    setResizable (false, false);
}

StartWindow::~StartWindow()
{
    clearContentComponent();
}

void StartWindow::closeButtonPressed()
{
    finish ({});                                 // closed: carry on with the new, empty project
}

bool StartWindow::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey || k == juce::KeyPress::returnKey)
    {
        finish ({});
        return true;
    }
    return juce::DocumentWindow::keyPressed (k);
}

void StartWindow::finish (std::function<void()> then)
{
    // leave the window first (it is deleted by its owner), then do what was asked
    setVisible (false);
    if (isCurrentlyModal()) exitModalState (0);
    juce::MessageManager::callAsync ([done = onDone, then]
    {
        if (then) then();
        if (done) done();
    });
}

juce::String StartWindow::whenChanged (juce::Time t)
{
    const auto now = juce::Time::getCurrentTime();
    auto day = [] (juce::Time x) { return juce::Time (x.getYear(), x.getMonth(), x.getDayOfMonth(), 0, 0, 0, 0, true); };
    const auto days = (int) std::round ((day (now) - day (t)).inDays());
    const auto clock = t.formatted ("%H:%M");
    if (days <= 0)  return "Today, " + clock;
    if (days == 1)  return "Yesterday, " + clock;
    if (days < 7)   return t.getWeekdayName (false) + ", " + clock;
    return juce::String (t.getDayOfMonth()) + " " + t.getMonthName (true) + " " + juce::String (t.getYear());
}

juce::Array<juce::File> StartWindow::projects (Session& s, juce::PropertiesFile& p, int max)
{
    juce::Array<juce::File> all;
    const auto hidden = juce::StringArray::fromLines (p.getValue ("startHidden"));
    const auto current = s.getFile();
    auto add = [&] (const juce::File& f)
    {
        if (! f.existsAsFile() || ! f.hasFileExtension (te::editFileSuffix) || all.contains (f)) return;
        if (f.getFileNameWithoutExtension().endsWith (".autosave")) return;              // backups aren't projects
        if (hidden.contains (f.getFullPathName())) return;
        if (f == current && s.isFresh()) return;                                         // the empty one just made
        if (f.getSize() < 8192 && ! f.loadFileAsString().contains ("AUDIOTRACK")) return;  // an empty one left behind
        all.add (f);
    };
    for (auto& path : juce::StringArray::fromLines (p.getValue ("recent")))
        if (juce::File::isAbsolutePath (path)) add (juce::File (path));
    for (auto& dir : Session::projectsFolder().findChildFiles (juce::File::findDirectories, false))
        for (auto& f : dir.findChildFiles (juce::File::findFiles, false, "*" + juce::String (te::editFileSuffix)))
            add (f);
    std::map<juce::String, juce::int64> when;                     // read each file's time once
    for (auto& f : all) when[f.getFullPathName()] = f.getLastModificationTime().toMilliseconds();
    std::sort (all.begin(), all.end(), [&when] (const juce::File& a, const juce::File& b)
               { return when[a.getFullPathName()] > when[b.getFullPathName()]; });
    while (all.size() > max) all.removeLast();
    return all;
}
