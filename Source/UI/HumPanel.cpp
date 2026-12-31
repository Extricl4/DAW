#include "HumPanel.h"

namespace
{
    const char* gridNames[] = { "1/4", "1/8", "1/16", "1/32", "1/8 T", "1/16 T" };
    const double gridBeats[] = { 1.0, 0.5, 0.25, 0.125, 1.0 / 3.0, 1.0 / 6.0 };
    const char* micIcon = "M12 3a3 3 0 0 0-3 3v6a3 3 0 0 0 6 0V6a3 3 0 0 0-3-3zM5 11a7 7 0 0 0 14 0M12 18v3";
    // the roll's names: middle C (MIDI 60) is C3, like Cubase
    const char* noteNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    juce::String nameOf (int midi) { midi = juce::jlimit (0, 127, midi); return juce::String (noteNames[midi % 12]) + juce::String (midi / 12 - 2); }
}

int HumButton::widthFor()   { return 10 + 15 + 6 + juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f, 500), "Hum") + 11; }

void HumButton::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool over = isMouseOver();
    g.setColour (on ? Theme::sel : over ? juce::Colour (0xff333539) : Theme::ctl);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (on ? juce::Colour (0xff3d5a7a) : Theme::cline);
    g.drawRoundedRectangle (r, 5.0f, 1.0f);
    const auto c = on ? Theme::blue : Theme::text;
    Theme::icon (g, micIcon, juce::Rectangle<float> (10.0f, (getHeight() - 15) * 0.5f, 15.0f, 15.0f), c, 2.0f);
    g.setColour (c);
    g.setFont (Theme::font (12.0f, 500));
    g.drawText ("Hum", getLocalBounds().withTrimmedLeft (31), juce::Justification::centredLeft, false);
}

HumPanel::HumPanel (ViewState& v) : view (v), adm (v.session.engine.getDeviceManager().deviceManager)
{
    setOpaque (false);
    for (auto* c : std::initializer_list<juce::Component*> { &inputBox, &gridBox, &closeBtn, &barDown, &barUp, &mainBtn, &voiceBtn, &guitarBtn })
        addAndMakeVisible (c);
    voiceBtn.setTooltip ("Humming or singing");
    guitarBtn.setTooltip ("Guitar or bass, one note at a time");
    voiceBtn.onClick = [this] { setMode (hum::Mode::voice); };
    guitarBtn.onClick = [this] { setMode (hum::Mode::guitar); };
    addChildComponent (againBtn);
    Theme::setKind (inputBox, "ssel");
    Theme::setKind (gridBox, "fsel");
    inputBox.setTooltip ("What to listen to: a mic for humming, or a guitar");
    inputBox.onChange = [this]
    {
        const int i = inputBox.getSelectedItemIndex();
        if (i >= 0 && i < (int) inputs.size())
        {
            channel = inputs[(size_t) i].index;
            view.session.settings.setValue ("humInput", inputs[(size_t) i].name);
        }
    };
    for (int i = 0; i < 6; ++i) gridBox.addItem (gridNames[i], i + 1);
    gridBox.setTooltip ("Every note starts and ends on the nearest line of this grid");
    gridBox.onChange = [this]
    {
        const int i = juce::jlimit (0, 5, gridBox.getSelectedItemIndex());
        grid = gridBeats[i];
        view.session.settings.setValue ("humGrid", i);
        update();
        layoutButtons();                // (two notes on one grid line are one: "Keep 7 notes" follows)
        if (onChanged) onChanged();
    };
    closeBtn.setTooltip ("Close");
    closeBtn.onClick = [this] { close(); if (onClosed) onClosed(); };
    barDown.setTooltip ("Start a bar earlier");
    barUp.setTooltip ("Start a bar later");
    barDown.onClick = [this] { if (startBar > firstBar) { --startBar; update(); repaint(); if (onChanged) onChanged(); } };
    barUp.onClick = [this] { if (startBar < 9999) { ++startBar; update(); repaint(); if (onChanged) onChanged(); } };
    mainBtn.onClick = [this]
    {
        if (state == State::idle) startRecording();
        else if (state == State::recording) stopRecording();
        else keep();
    };
    againBtn.look = Action::Look::again;
    againBtn.text = "Again";
    againBtn.setTooltip ("Throw this take away and record again");
    againBtn.onClick = [this] { startRecording(); };
    adm.addChangeListener (this);
    layoutButtons();
}

HumPanel::~HumPanel()
{
    capturing = false;
    if (listening) adm.removeAudioCallback (this);
    adm.removeChangeListener (this);
}

void HumPanel::open (double partStartBeat, double, double rollGrid)
{
    firstBar = view.tempo().toBarsAndBeats (view.toTime (partStartBeat + 1e-6)).bars + 1;
    startBar = firstBar;
    // the grid: the last one chosen here, else the roll's
    int gi = view.session.settings.getIntValue ("humGrid", -1);
    if (gi < 0 || gi > 5)
    {
        gi = 2;
        for (int i = 0; i < 6; ++i) if (std::abs (gridBeats[i] - rollGrid) < 1e-6) gi = i;
    }
    gridBox.setSelectedItemIndex (gi, juce::dontSendNotification);
    grid = gridBeats[gi];
    analyzer.setMode (view.session.settings.getValue ("humMode") == "guitar" ? hum::Mode::guitar : hum::Mode::voice);
    voiceBtn.setPressed (analyzer.getMode() == hum::Mode::voice);
    guitarBtn.setPressed (analyzer.getMode() == hum::Mode::guitar);
    refreshInputs();
    if (! listening) { adm.addAudioCallback (this); listening = true; }
    state = State::idle;
    take.clear(); trace.clear(); headBeat = -1;
    layoutButtons();
    startTimerHz (30);
    setVisible (true);
}

void HumPanel::close()
{
    capturing = false;
    stopTimer();
    if (listening) { adm.removeAudioCallback (this); listening = false; }
    state = State::idle;
    take.clear(); trace.clear(); headBeat = -1;
    setVisible (false);
    if (onChanged) onChanged();
}

void HumPanel::refreshInputs()
{
    inputs.clear();
    if (auto* dev = adm.getCurrentAudioDevice())
    {
        const auto names = dev->getInputChannelNames();
        const auto on = dev->getActiveInputChannels();
        int k = 0;
        for (int i = 0; i < names.size(); ++i)
            if (on[i]) inputs.push_back ({ names[i] + " \xc2\xb7 " + dev->getName(), k++ });
    }
    inputBox.clear (juce::dontSendNotification);
    for (size_t i = 0; i < inputs.size(); ++i) inputBox.addItem (juce::String::fromUTF8 (inputs[i].name.toRawUTF8()), (int) i + 1);
    const auto remembered = view.session.settings.getValue ("humInput");
    int sel = 0;
    for (size_t i = 0; i < inputs.size(); ++i) if (inputs[i].name == remembered) sel = (int) i;
    if (inputs.empty())
    {
        inputBox.addItem ("No input switched on", 1);
        inputBox.setSelectedItemIndex (0, juce::dontSendNotification);
        inputBox.setEnabled (false);
        channel = -1;
    }
    else
    {
        inputBox.setEnabled (true);
        inputBox.setSelectedItemIndex (sel, juce::dontSendNotification);
        channel = inputs[(size_t) sel].index;
    }
    mainBtn.setEnabled (state == State::idle ? ! inputs.empty() : state == State::recording || ! take.empty());
    mainBtn.repaint();
}

void HumPanel::setMode (hum::Mode m)
{
    view.session.settings.setValue ("humMode", m == hum::Mode::guitar ? "guitar" : "voice");
    voiceBtn.setPressed (m == hum::Mode::voice);
    guitarBtn.setPressed (m == hum::Mode::guitar);
    if (analyzer.getMode() == m) return;
    analyzer.setMode (m);
    if (state == State::idle) return;
    // the take so far (or the finished one), heard again the other way
    if (state == State::recording) decode (true); else analyzer.finish();
    update();
    layoutButtons();
    if (onChanged) onChanged();
}

double HumPanel::firstBeat() const
{
    return view.tempo().toBeats (te::tempo::BarsAndBeats { startBar - 1, {} }).inBeats();
}

void HumPanel::startRecording()
{
    double rate = deviceRate.load();
    if (rate <= 0) if (auto* dev = adm.getCurrentAudioDevice()) rate = dev->getCurrentSampleRate();
    if (rate <= 0 || channel.load() < 0) return;
    capturing = false;
    deviceLost = false;
    // what's left from before: thrown away
    for (int ready = fifo.getNumReady(); ready > 0; ready = fifo.getNumReady())
    {
        int s1, z1, s2, z2;
        fifo.prepareToRead (ready, s1, z1, s2, z2);
        fifo.finishedRead (z1 + z2);
    }
    analyzer.prepare (rate);
    recordedSec = 0;
    nextDecodeMs = 0;
    take.clear(); trace.clear(); headBeat = -1;
    state = State::recording;
    capturing = true;
    layoutButtons();
    if (onChanged) onChanged();
}

void HumPanel::stopRecording()
{
    if (state != State::recording) return;
    capturing = false;
    drain();                            // what the interface sent until now
    analyzer.finish();
    state = State::done;
    update();
    // nothing heard, either way of listening: back to Record. (Nothing this way only: the take stays, for the other.)
    if (take.empty())
    {
        const auto was = analyzer.getMode();
        analyzer.setMode (was == hum::Mode::voice ? hum::Mode::guitar : hum::Mode::voice);
        analyzer.finish();
        const bool other = ! analyzer.notes.empty();
        analyzer.setMode (was);
        analyzer.finish();
        if (! other) state = State::idle;
    }
    layoutButtons();
    if (onChanged) onChanged();
}

void HumPanel::keep()
{
    if (take.empty()) return;
    auto notes = take;
    close();
    if (onKeep && ! notes.empty()) onKeep (notes);
    if (onClosed) onClosed();
}

void HumPanel::testFeed (const float* x, int n, double sampleRate)
{
    if (state != State::recording)
    {
        stopTimer();                    // (the test plays the interface: nothing else feeds it)
        capturing = false;
        deviceRate = sampleRate;
        analyzer.prepare (sampleRate);
        recordedSec = 0;
        state = State::recording;
        layoutButtons();
    }
    analyzer.push (x, n);
    recordedSec += n / sampleRate;
    decode (true);
    update();
    if (onChanged) onChanged();
}

// The notes are worked out again from everything heard so far (so what shows while recording is what Stop gives).
// That takes longer the longer the take is (a few thousandths of a second per minute of it), so it is done as often
// as leaves it a tenth of the time: every tick at first, a few times a second ten minutes in.
void HumPanel::decode (bool now)
{
    const double t = juce::Time::getMillisecondCounterHiRes();
    if (! now && t < nextDecodeMs) return;
    analyzer.decode();
    nextDecodeMs = t + 10.0 * (juce::Time::getMillisecondCounterHiRes() - t);
}

void HumPanel::update()
{
    take.clear(); trace.clear(); headBeat = -1;
    if (state == State::idle) return;
    const auto& notes = analyzer.notes;             // (the one still sounding is the last of them)
    if (notes.empty()) return;
    const double first = firstBeat();
    const double bpm = juce::jmax (1.0, view.tempo().getBpmAt (view.toTime (first)));
    take = hum::place (notes, first, bpm, grid);
    if (state != State::recording) return;
    // the pitch line: from just before the first note, in step with the notes (and the singer's own tuning taken off)
    const double t0 = notes.front().start, perSec = bpm / 60.0;
    std::vector<juce::Point<float>> seg;
    for (auto& f : analyzer.frames)
    {
        if (f.t < t0 - 0.15) continue;
        if (f.midi < 0) { if (seg.size() > 1) trace.push_back (std::move (seg)); seg.clear(); continue; }
        seg.push_back ({ (float) (first + (f.t - t0) * perSec), f.midi - f.tune });
    }
    if (seg.size() > 1) trace.push_back (std::move (seg));
    headBeat = first + (analyzer.nowSec() - t0) * perSec;
}

void HumPanel::drain()
{
    for (int ready = fifo.getNumReady(); ready > 0; ready = fifo.getNumReady())
    {
        const int n = juce::jmin (ready, (int) chunk.size());
        int s1, z1, s2, z2;
        fifo.prepareToRead (n, s1, z1, s2, z2);
        if (z1 > 0) std::copy (fifoBuf.begin() + s1, fifoBuf.begin() + s1 + z1, chunk.begin());
        if (z2 > 0) std::copy (fifoBuf.begin() + s2, fifoBuf.begin() + s2 + z2, chunk.begin() + z1);
        fifo.finishedRead (z1 + z2);
        analyzer.push (chunk.data(), z1 + z2);
        recordedSec += (z1 + z2) / juce::jmax (1.0, deviceRate.load());
    }
}

void HumPanel::timerCallback()
{
    const float p = peak.exchange (0.0f);
    meter = juce::jmax (p, meter * 0.82f);
    if (state == State::recording)
    {
        if (deviceLost.exchange (false) || ! isShowing()) { stopRecording(); return; }   // the interface went away, or the roll did
        drain();
        if (recordedSec > 600) { stopRecording(); return; }      // ten minutes is a take
        decode (false);
        update();
        mainBtn.sub = juce::String ((int) recordedSec / 60) + ":" + juce::String ((int) recordedSec % 60).paddedLeft ('0', 2);
        mainBtn.repaint();
        if (onChanged) onChanged();
    }
    repaint (meterArea.expanded (2));
    if (state == State::recording) repaint (liveArea);
}

void HumPanel::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                                 const juce::AudioIODeviceCallbackContext&)
{
    for (int c = 0; c < numOut; ++c)
        if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], n);
    const int ch = channel.load();
    if (ch < 0 || ch >= numIn || in[ch] == nullptr || n <= 0) return;
    const auto range = juce::FloatVectorOperations::findMinAndMax (in[ch], n);
    const float pk = juce::jmax (std::abs (range.getStart()), std::abs (range.getEnd()));
    if (pk > peak.load()) peak = pk;
    if (! capturing) return;
    int s1, z1, s2, z2;
    fifo.prepareToWrite (n, s1, z1, s2, z2);
    if (z1 > 0) std::copy (in[ch], in[ch] + z1, fifoBuf.begin() + s1);
    if (z2 > 0) std::copy (in[ch] + z1, in[ch] + z1 + z2, fifoBuf.begin() + s2);
    fifo.finishedWrite (z1 + z2);
}

void HumPanel::audioDeviceAboutToStart (juce::AudioIODevice* d)
{
    const double r = d != nullptr ? d->getCurrentSampleRate() : 0.0;
    // the rate changed under a recording: what was heard so far is kept, the rest would be at the wrong speed
    if (capturing && r != deviceRate.load()) { capturing = false; deviceLost = true; }
    deviceRate = r;
}

void HumPanel::audioDeviceStopped()
{
    if (capturing) { capturing = false; deviceLost = true; }
    deviceRate = 0.0;
}

//==============================================================================
int HumPanel::preferredHeight() const
{
    return 14 + 26 + 12 + 14 + 6 + 32 + 6 + 4 + 12 + 26 + 10 + 62 + 12 + 38 + 14;
}

void HumPanel::layoutButtons()
{
    mainBtn.look = state == State::idle ? Action::Look::record : state == State::recording ? Action::Look::stop : Action::Look::keep;
    mainBtn.text = state == State::idle ? "Record" : state == State::recording ? "Stop" : "Keep " + juce::String ((int) take.size()) + (take.size() == 1 ? " note" : " notes");
    mainBtn.sub = state == State::recording ? "0:00" : "";
    mainBtn.setTooltip (state == State::idle ? "Start listening: hum or play" : state == State::recording ? "Stop" : "Put these notes in the part");
    mainBtn.setEnabled (state == State::idle ? ! inputs.empty() : state == State::recording || ! take.empty());
    againBtn.setVisible (state == State::done);
    inputBox.setEnabled (state != State::recording && ! inputs.empty());
    // while recording, the note being sung takes the place of the bar and the grid
    for (auto* c : std::initializer_list<juce::Component*> { &barDown, &barUp, &gridBox })
        c->setVisible (state != State::recording);
    resized();
    repaint();
}

void HumPanel::resized()
{
    auto r = getLocalBounds().reduced (14);
    header = r.removeFromTop (26);
    closeBtn.setBounds (header.removeFromRight (26));
    r.removeFromTop (12);
    inputLabel = r.removeFromTop (14);
    r.removeFromTop (6);
    inputBox.setBounds (r.removeFromTop (32));
    r.removeFromTop (6);
    meterArea = r.removeFromTop (4);
    r.removeFromTop (12);
    modeRow = r.removeFromTop (26);
    {
        // Voice | Guitar: two halves of one box at the right, as wide as the bar and grid boxes below it
        auto box = modeRow.withLeft (modeRow.getRight() - 132).reduced (2);
        voiceBtn.setBounds (box.removeFromLeft (box.getWidth() / 2));
        guitarBtn.setBounds (box);
    }
    r.removeFromTop (10);
    auto mid = r.removeFromTop (62);
    liveArea = state == State::recording ? mid : juce::Rectangle<int>();
    barRow = mid.removeFromTop (26);
    {
        auto s = barRow;
        barUp.setBounds (s.removeFromRight (26).reduced (0, 1));
        s.removeFromRight (34);
        barDown.setBounds (s.removeFromRight (26).reduced (0, 1));
    }
    mid.removeFromTop (10);
    gridRow = mid.removeFromTop (26);
    gridBox.setBounds (gridRow.withLeft (gridRow.getRight() - 78));
    r.removeFromTop (12);
    auto b = r.removeFromTop (38);
    if (state == State::done)
    {
        againBtn.setBounds (b.removeFromRight (78));
        b.removeFromRight (8);
    }
    mainBtn.setBounds (b);
}

void HumPanel::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    juce::DropShadow (juce::Colours::black.withAlpha (0.5f), 18, { 0, 8 }).drawForRectangle (g, getLocalBounds().reduced (6));
    g.setColour (Theme::popBg);
    g.fillRoundedRectangle (r, 10.0f);
    g.setColour (Theme::line2);
    g.drawRoundedRectangle (r, 10.0f, 1.0f);

    auto h = header;
    Theme::icon (g, micIcon, h.removeFromLeft (16).withSizeKeepingCentre (16, 16).toFloat(), Theme::blue, 2.0f);
    h.removeFromLeft (8);
    g.setColour (Theme::white);
    g.setFont (Theme::font (13.0f, 600));
    g.drawText ("Hum to MIDI", h, juce::Justification::centredLeft, false);

    g.setColour (Theme::dim);
    g.setFont (Theme::font (11.5f, 600));
    g.drawText ("Input", inputLabel, juce::Justification::centredLeft, false);
    g.drawText ("Listen for", modeRow, juce::Justification::centredLeft, false);
    {
        auto box = modeRow.withLeft (modeRow.getRight() - 132).toFloat();
        g.setColour (Theme::field);
        g.fillRoundedRectangle (box, 6.0f);
        g.setColour (Theme::line);
        g.drawRoundedRectangle (box.reduced (0.5f), 6.0f, 1.0f);
        g.setColour (Theme::dim);
    }
    if (state != State::recording)
    {
        g.drawText ("Start at bar", barRow, juce::Justification::centredLeft, false);
        g.drawText ("Snap to grid", gridRow, juce::Justification::centredLeft, false);
    }

    // the input's level
    auto m = meterArea.toFloat();
    g.setColour (Theme::field);
    g.fillRoundedRectangle (m, 2.0f);
    const float db = juce::Decibels::gainToDecibels (meter, -60.0f);
    const float w = m.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
    if (w > 0.5f)
    {
        g.setColour (meter > 0.89f ? Theme::rec : Theme::blue);
        g.fillRoundedRectangle (m.withWidth (w), 2.0f);
    }

    // the bar the notes start on
    if (state != State::recording)
    {
        auto box = barRow.withLeft (barDown.getX() - 2).withRight (barUp.getRight() + 2).toFloat();
        g.setColour (Theme::field);
        g.fillRoundedRectangle (box, 6.0f);
        g.setColour (Theme::line);
        g.drawRoundedRectangle (box.reduced (0.5f), 6.0f, 1.0f);
        g.setColour (Theme::white);
        g.setFont (Theme::mono (12.5f, 600));
        g.drawText (juce::String (startBar), juce::Rectangle<int> (barDown.getRight(), barRow.getY(), barUp.getX() - barDown.getRight(), barRow.getHeight()),
                    juce::Justification::centred, false);
    }

    // while recording: the note being sung, and how far off it is
    if (! liveArea.isEmpty())
    {
        auto a = liveArea.toFloat();
        g.setColour (Theme::field);
        g.fillRoundedRectangle (a, 6.0f);
        g.setColour (Theme::line);
        g.drawRoundedRectangle (a.reduced (0.5f), 6.0f, 1.0f);
        const bool on = analyzer.sounding();
        juce::String note = juce::String::fromUTF8 ("\xe2\x80\x93"), cents;
        if (on)
        {
            const auto c = analyzer.current();
            if (c.midi >= 0)
            {
                note = nameOf (c.midi);
                const int ct = juce::jlimit (-50, 50, juce::roundToInt ((c.pitch - analyzer.tuning() - c.midi) * 100.0f));
                cents = (ct >= 0 ? "+" : juce::String::fromUTF8 ("\xe2\x88\x92")) + juce::String (std::abs (ct)) + " ct";
            }
        }
        const auto big = Theme::font (26.0f, 600), small = Theme::mono (11.5f, 500);
        const int nw = juce::GlyphArrangement::getStringWidthInt (big, note), cw = cents.isEmpty() ? 0 : juce::GlyphArrangement::getStringWidthInt (small, cents) + 10;
        const int x = liveArea.getCentreX() - (nw + cw) / 2;
        g.setColour (on ? Theme::white : Theme::barLine);
        g.setFont (big);
        g.drawText (note, juce::Rectangle<int> (x, liveArea.getY(), nw + 2, liveArea.getHeight()), juce::Justification::centredLeft, false);
        if (cw > 0)
        {
            g.setColour (Theme::dim);
            g.setFont (small);
            g.drawText (cents, juce::Rectangle<int> (x + nw + 10, liveArea.getY(), cw, liveArea.getHeight()), juce::Justification::centredLeft, false);
        }
    }
}

void HumPanel::Action::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool over = isMouseOver() && isEnabled();
    juce::Colour bg, edge, fg;
    switch (look)
    {
        case Look::record: bg = Theme::rec.brighter (over ? 0.08f : 0.0f); edge = juce::Colour (0xffb8333a); fg = juce::Colours::white; break;
        case Look::stop:   bg = over ? juce::Colour (0xff45474c) : Theme::line2; edge = Theme::barLine; fg = juce::Colours::white; break;
        case Look::keep:   bg = over ? juce::Colour (0xff2f4560) : Theme::sel; edge = juce::Colour (0xff3d5a7a); fg = Theme::blue; break;
        case Look::again:  bg = over ? Theme::hover : Theme::ctl; edge = Theme::line2; fg = Theme::text; break;
    }
    if (! isEnabled()) { bg = Theme::ctl; edge = Theme::line2; fg = Theme::faint; }
    g.setColour (bg);
    g.fillRoundedRectangle (r, 7.0f);
    g.setColour (edge);
    g.drawRoundedRectangle (r, 7.0f, 1.0f);
    const auto f = Theme::font (13.0f, 600), fs = Theme::mono (11.5f, 500);
    const int tw = juce::GlyphArrangement::getStringWidthInt (f, text), sw = sub.isEmpty() ? 0 : juce::GlyphArrangement::getStringWidthInt (fs, sub) + 8;
    const bool mark = look == Look::record || look == Look::stop;
    const int total = (mark ? 18 : 0) + tw + sw;
    int x = getWidth() / 2 - total / 2;
    const float cy = getHeight() * 0.5f;
    if (mark)
    {
        g.setColour (look == Look::record ? juce::Colours::white : Theme::rec);
        if (look == Look::record) g.fillEllipse ((float) x, cy - 5.0f, 10.0f, 10.0f);
        else g.fillRoundedRectangle ((float) x, cy - 5.0f, 10.0f, 10.0f, 2.0f);
        x += 18;
    }
    g.setColour (fg);
    g.setFont (f);
    g.drawText (text, juce::Rectangle<int> (x, 0, tw + 2, getHeight()), juce::Justification::centredLeft, false);
    if (sw > 0)
    {
        g.setColour (Theme::soft);
        g.setFont (fs);
        g.drawText (sub, juce::Rectangle<int> (x + tw + 8, 0, sw, getHeight()), juce::Justification::centredLeft, false);
    }
}
