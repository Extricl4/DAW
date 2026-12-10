#include "PluginWindows.h"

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
    : juce::DocumentWindow (p.getName(), Theme::panel, juce::DocumentWindow::closeButton, true),
      plugin (p)
{
    setUsingNativeTitleBar (true);
    content.addAndMakeVisible (power);
    content.addAndMakeVisible (pin);
    power.setClickingTogglesState (true);
    pin.setClickingTogglesState (true);
    power.setToggleState (plugin.isEnabled(), juce::dontSendNotification);
    power.setTooltip ("On / bypass");
    pin.setTooltip ("Keep this window on top");
    power.onClick = [this] { plugin.edit.getUndoManager().beginNewTransaction ("Bypass"); plugin.setEnabled (power.getToggleState()); };
    pin.setToggleState (true, juce::dontSendNotification);
    pin.onClick = [this] { setAlwaysOnTop (pin.getToggleState()); };
    setAlwaysOnTop (true);                      // plugin windows float above the main window
    recreateEditor();
    auto pos = plugin.windowState->lastWindowBounds.has_value() ? plugin.windowState->lastWindowBounds->getPosition()
                                                                : plugin.windowState->choosePositionForPluginWindow();
    setTopLeftPosition (pos);
    setVisible (true);
    storeBounds = true;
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
    content.setSize (juce::jmax (300, editor->getWidth()), editor->getHeight() + Content::barH);
    setContentNonOwned (&content, true);
    setResizable (editor->allowWindowResizing(), false);
}

void PluginWindow::Content::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
    auto bar = getLocalBounds().removeFromTop (barH);
    g.setColour (Theme::bar);
    g.fillRect (bar);
    g.setColour (Theme::dim);
    g.setFont (Theme::mono (11.0f));
    g.drawText (owner.latency, bar.reduced (10, 0).withTrimmedRight (110), juce::Justification::centredLeft, false);
}

void PluginWindow::Content::resized()
{
    auto r = getLocalBounds();
    auto bar = r.removeFromTop (barH).reduced (6, 4);
    owner.pin.setBounds (bar.removeFromRight (46));
    bar.removeFromRight (4);
    owner.power.setBounds (bar.removeFromRight (46));
    if (owner.editor != nullptr)
        owner.editor->setBounds (r.withSize (owner.editor->getWidth(), owner.editor->getHeight()).withX ((getWidth() - owner.editor->getWidth()) / 2));
}

void PluginWindow::Content::childBoundsChanged (juce::Component* c)
{
    // the plugin resized its own screen: fit the window to it
    if (c == owner.editor.get())
        setSize (juce::jmax (300, c->getWidth()), c->getHeight() + barH);
}

void PluginWindow::timerCallback()
{
    auto ms = plugin.getLatencySeconds() * 1000.0;
    auto text = ms > 0.05 ? "Latency " + juce::String (ms, 1) + " ms" : juce::String();
    if (text != latency) { latency = text; content.repaint(); }
    if (power.getToggleState() != plugin.isEnabled()) power.setToggleState (plugin.isEnabled(), juce::dontSendNotification);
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
        auto w = std::make_unique<PluginWindow> (ws->plugin);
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
                progress = (double) task.getCurrentTaskProgress();
            }
            if (threadShouldExit()) task.signalJobShouldExit();
            finished = true;
        }
        te::ThreadPoolJobWithProgress& task;
        double progress = 0.0;
        std::atomic<bool> finished { false };
    };

    Worker worker (job);
    TaskProgressWindow window (job.getJobName(), worker.progress);
    window.onCancel = [&worker] { worker.signalThreadShouldExit(); };
    window.enterModalState (true);
    worker.startThread();
    while (! worker.finished)
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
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
