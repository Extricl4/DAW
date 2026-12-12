#include "PluginWindows.h"
#include "Browser.h"
#include "../Core/CrashReport.h"

GenericPluginEditor::GenericPluginEditor (te::Plugin& p) : plugin (&p)
{
    inner.owner = this;
    viewport.setViewedComponent (&inner, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);
    for (auto* param : p.getAutomatableParameters())
    {
        Knob k { param, std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow) };
        auto& s = *k.slider;
        auto range = param->getValueRange();
        s.setRange (range.getStart(), range.getEnd(), 0.0);
        s.setValue (param->getCurrentValue(), juce::dontSendNotification);
        s.setTextBoxStyle (juce::Slider::TextBoxBelow, true, 80, 16);
        s.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        s.textFromValueFunction = [param] (double v)
        {
            auto t = param->valueToString ((float) v);
            return t.containsOnly ("-0123456789.") ? juce::String (t.getDoubleValue(), 2) : t;   // "0.3000000" reads as 0.30
        };
        if (auto def = param->getDefaultValue()) s.setDoubleClickReturnValue (true, *def);
        s.onDragStart = [param] { param->parameterChangeGestureBegin(); };
        s.onDragEnd = [param] { param->parameterChangeGestureEnd(); };
        s.onValueChange = [param, &s] { param->setParameter ((float) s.getValue(), juce::sendNotification); };
        s.updateText();
        inner.addAndMakeVisible (s);
        knobs.push_back (std::move (k));
    }
    const int cols = juce::jlimit (1, 6, (int) knobs.size());
    const int rows = ((int) knobs.size() + cols - 1) / cols;
    inner.setSize (cols * 92 + 24, rows * 110 + 24);
    for (size_t i = 0; i < knobs.size(); ++i)
        knobs[i].slider->setBounds (12 + (int) (i % (size_t) cols) * 92, 26 + (int) (i / (size_t) cols) * 110, 88, 80);
    setSize (juce::jmax (240, inner.getWidth() + (inner.getHeight() > 560 ? 12 : 0)), juce::jlimit (120, 560, inner.getHeight()));
    startTimerHz (15);
}

void GenericPluginEditor::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
}

void GenericPluginEditor::Inner::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
    g.setColour (Theme::soft);
    g.setFont (Theme::ui (11.0f, true));
    for (auto& k : owner->knobs)
        g.drawText (k.param->getParameterName(), k.slider->getBounds().withHeight (14).translated (0, -14), juce::Justification::centred, true);
}

void GenericPluginEditor::resized()
{
    viewport.setBounds (getLocalBounds());
}

void GenericPluginEditor::timerCallback()
{
    for (auto& k : knobs)       // follow automation and undo
        if (! k.slider->isMouseButtonDown())
            k.slider->setValue (k.param->getCurrentValue(), juce::dontSendNotification);
}

//==============================================================================
PluginWindow::PluginWindow (te::Plugin& p)
    : juce::DocumentWindow (p.getName(), Theme::panel, 0, true),
      plugin (p)
{
    tips.setOpaque (false);
    Theme::keepCornersClear (tips);
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    for (auto* b : { &power, &pin, &close })
        content.addAndMakeVisible (b);
    power.iconSize = 14.0f;  power.iconStroke = 2.4f;
    pin.iconSize = 14.0f;
    close.iconSize = 14.0f;
    power.setTooltip ("On / off");
    pin.setTooltip ("Keep this window on top");
    close.setTooltip ("Close");
    power.onClick = [this] { plugin.edit.getUndoManager().beginNewTransaction ("Bypass"); plugin.setEnabled (! plugin.isEnabled()); timerCallback(); };
    pin.setPressed (true);
    pin.onClick = [this] { pin.setPressed (! pin.isPressed()); setAlwaysOnTop (pin.isPressed()); };
    close.onClick = [this] { plugin.windowState->closeWindowExplicitly(); };
    if (auto* ext = dynamic_cast<te::ExternalPlugin*> (&plugin))
    {
        auto kind = PluginKinds::of (ext->desc);
        icon = kind.icon;
    }
    setAlwaysOnTop (true);                      // plugin windows float above the main window
    recreateEditor();
    auto pos = plugin.windowState->lastWindowBounds.has_value() ? plugin.windowState->lastWindowBounds->getPosition()
                                                                : plugin.windowState->choosePositionForPluginWindow();
    {
        // where it was last time may be on a screen that's gone now: its title bar must be reachable to move it
        auto& displays = juce::Desktop::getInstance().getDisplays();
        auto onScreen = displays.getRectangleList (true);
        onScreen.clipTo (juce::Rectangle<int> (pos.x, pos.y, getWidth(), Content::barH));
        if (onScreen.getBounds().getWidth() < 120 || onScreen.getBounds().getHeight() < Content::barH / 2)
            if (auto* d = displays.getPrimaryDisplay())
                pos = d->userArea.getCentre() - juce::Point<int> (getWidth() / 2, juce::jmin (getHeight(), d->userArea.getHeight()) / 2);
        if (auto* d = displays.getDisplayForPoint (pos))
            pos.y = juce::jmax (pos.y, d->userArea.getY());          // never above the top of the screen
    }
    setTopLeftPosition (pos);
    setVisible (true);
    storeBounds = true;
    timerCallback();
    startTimerHz (2);
}

PluginWindow::~PluginWindow()
{
    storeBounds = false;
    plugin.edit.flushPluginStateIfNeeded (plugin);
    clearContentComponent();
    editor.reset();
}

void PluginWindow::recreateEditor()
{
    clearContentComponent();
    if (editor != nullptr) content.removeChildComponent (editor.get());
    editor = plugin.createEditor();
    if (editor == nullptr && dynamic_cast<te::ExternalPlugin*> (&plugin) == nullptr)
        editor = std::make_unique<GenericPluginEditor> (plugin);
    if (editor == nullptr)
        return;
    content.addAndMakeVisible (*editor);
    content.setSize (juce::jmax (320, editor->getWidth() + 2), editor->getHeight() + Content::barH + 1);
    setContentNonOwned (&content, true);
    setResizable (editor->allowWindowResizing(), false);
}

void PluginWindow::Content::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
    // .wtitle: icon, name, then the CPU and latency
    auto bar = getLocalBounds().removeFromTop (barH);
    g.setColour (Theme::ruler);
    g.fillRect (bar);
    g.setColour (Theme::edge);
    g.fillRect (bar.removeFromBottom (1));
    bar.removeFromLeft (12);
    const auto fg = owner.front ? Theme::text : Theme::dim;
    Theme::icon (g, owner.icon, bar.removeFromLeft (14).withSizeKeepingCentre (14, 14).toFloat(), fg);
    bar.removeFromLeft (8);
    bar.removeFromRight (getWidth() - owner.power.getX() + 4);
    g.setColour (Theme::mute);
    g.setFont (Theme::mono (11.0f, 500));
    const int iw = juce::GlyphArrangement::getStringWidthInt (Theme::mono (11.0f, 500), owner.info) + 4;
    g.drawText (owner.info, bar.removeFromRight (iw), juce::Justification::centredRight, false);
    g.setColour (fg);
    g.setFont (Theme::font (12.5f, 600));
    g.drawText (owner.plugin.getName(), bar, juce::Justification::centredLeft, true);
}

void PluginWindow::Content::paintOverChildren (juce::Graphics& g)
{
    // a lighter edge on the window in front
    g.setColour (owner.front ? juce::Colour (0xff6a6e74) : juce::Colour (0xff4a4d52));
    g.drawRect (getLocalBounds(), 1);
}

void PluginWindow::Content::resized()
{
    auto r = getLocalBounds().reduced (1, 0);
    auto bar = r.removeFromTop (barH).withTrimmedBottom (1).withTrimmedRight (4);
    owner.close.setBounds (bar.removeFromRight (28).withSizeKeepingCentre (28, 26));
    bar.removeFromRight (2);
    owner.pin.setBounds (bar.removeFromRight (28).withSizeKeepingCentre (28, 26));
    bar.removeFromRight (2);
    owner.power.setBounds (bar.removeFromRight (28).withSizeKeepingCentre (28, 26));
    if (owner.editor != nullptr)
        owner.editor->setBounds (r.withSize (owner.editor->getWidth(), owner.editor->getHeight()).withX ((getWidth() - owner.editor->getWidth()) / 2));
}

void PluginWindow::Content::mouseDown (const juce::MouseEvent& e)
{
    if (e.y < barH) dragger.startDraggingComponent (&owner, e.getEventRelativeTo (&owner));
}

void PluginWindow::Content::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mouseDownPosition.y < barH) dragger.dragComponent (&owner, e.getEventRelativeTo (&owner), nullptr);
}

void PluginWindow::Content::childBoundsChanged (juce::Component* c)
{
    // the plugin resized its own screen: fit the window to it
    if (c == owner.editor.get())
        setSize (juce::jmax (320, c->getWidth() + 2), c->getHeight() + barH + 1);
}

void PluginWindow::timerCallback()
{
    // "CPU 1.2% · 0.0 ms" (.pwi), and the power button: blue when on, grey when off (.pwr)
    auto ms = plugin.getLatencySeconds() * 1000.0;
    auto text = "CPU " + juce::String (plugin.getCpuUsage() * 100.0, 1) + juce::String::fromUTF8 ("% \xc2\xb7 ") + juce::String (ms, 1) + " ms";
    if (text != info) { info = text; content.repaint(); }
    const bool on = plugin.isEnabled();
    power.tone = DButton::Tone::pw;
    if (power.isPressed() != on) power.setPressed (on);
}

void PluginWindow::moved()
{
    if (storeBounds)
        plugin.windowState->lastWindowBounds = getBounds();
}

std::unique_ptr<juce::Component> AppUIBehaviour::createPluginWindow (te::PluginWindowState& pws)
{
    if (auto* ws = dynamic_cast<te::Plugin::WindowState*> (&pws))
    {
        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (&ws->plugin))
            if (ext->getAudioPluginInstance() == nullptr)
                return {};          // the plugin failed to load: nothing to show
        CrashReport::Doing doing ("Opening the window of " + ws->plugin.getName());
        auto w = std::make_unique<PluginWindow> (ws->plugin);
        CrashReport::reinstall();
        if (w->hasEditor())
            return w;
    }
    return {};
}

void AppUIBehaviour::recreatePluginWindowContentAsync (te::Plugin& p)
{
    if (auto* w = dynamic_cast<PluginWindow*> (p.windowState->pluginWindow.get()))
    {
        juce::Component::SafePointer<juce::Component> safe (w);
        juce::MessageManager::callAsync ([safe] { if (auto* pw = dynamic_cast<PluginWindow*> (safe.getComponent())) pw->recreateEditor(); });
        return;
    }
    te::UIBehaviour::recreatePluginWindowContentAsync (p);
}

// Exports and freezing. The engine expects this to return only when the job is completely finished,
// and it calls it from the middle of its own work - so the window stays modal (nothing else in the app
// can run an action) until the worker thread has really stopped, even after Cancel.
void AppUIBehaviour::runTaskWithProgressBar (te::ThreadPoolJobWithProgress& job)
{
    struct Worker : public juce::Thread
    {
        explicit Worker (te::ThreadPoolJobWithProgress& j) : juce::Thread (j.getJobName()), task (j) {}
        void run() override
        {
            while (! threadShouldExit())
            {
                if (task.runJob() != juce::ThreadPoolJob::jobNeedsRunningAgain) break;
                progress = (double) task.getCurrentTaskProgress();        // (atomic: the window reads it)
            }
            if (threadShouldExit()) task.signalJobShouldExit();
            finished = true;
        }
        te::ThreadPoolJobWithProgress& task;
        std::atomic<double> progress { 0.0 };
        std::atomic<bool> finished { false };
    };

    Worker worker (job);
    const juce::ScopedValueSetter<bool> busy (rendering, true);
    if (auto sink = AppUIBehaviour::progressSink)
    {
        // the export dialog shows the progress itself; nothing else in the app may run meanwhile
        juce::Component blocker;
        blocker.enterModalState (false);
        worker.startThread();
        while (! worker.finished)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil (15);
            sink (worker.progress);
        }
        worker.stopThread (-1);
        blocker.exitModalState (0);
        return;
    }
    double shown = 0.0;                                 // the bar's copy, only ever touched here on the message thread
    TaskProgressWindow window (job.getJobName(), shown);
    window.onCancel = [&worker] { worker.signalThreadShouldExit(); };
    window.enterModalState (true);
    worker.startThread();
    while (! worker.finished)
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
        shown = worker.progress.load();
    }
    worker.stopThread (-1);
    window.exitModalState (0);
}

TaskProgressWindow::TaskProgressWindow (const juce::String& title, double& progressValue)
    : juce::DocumentWindow (title, Theme::panel, 0, true), bar (progressValue)
{
    setUsingNativeTitleBar (true);
    content.addAndMakeVisible (bar);
    content.addAndMakeVisible (cancel);
    cancel.onClick = [this] { cancel.setEnabled (false); cancel.setButtonText ("Stopping..."); if (onCancel) onCancel(); };
    content.setSize (380, 96);
    setContentNonOwned (&content, true);
    centreWithSize (getWidth(), getHeight());
    setAlwaysOnTop (true);
    setVisible (true);
}

void TaskProgressWindow::Content::resized()
{
    auto r = getLocalBounds().reduced (16);
    if (auto* b = getChildComponent (0)) b->setBounds (r.removeFromTop (24));
    r.removeFromTop (12);
    if (auto* c = getChildComponent (1)) c->setBounds (r.removeFromRight (110));
}
