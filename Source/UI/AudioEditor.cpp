#include "AudioEditor.h"
#include "Core/HitFinder.h"

namespace
{
    const char* shapeNames[] = { "Straight", "Fast start", "Slow start", "Smooth" };
    const te::AudioFadeCurve::Type shapeTypes[] = { te::AudioFadeCurve::linear, te::AudioFadeCurve::convex, te::AudioFadeCurve::concave, te::AudioFadeCurve::sCurve };
    int shapeIndex (te::AudioFadeCurve::Type t)     { for (int i = 0; i < 4; ++i) if (shapeTypes[i] == t) return i; return 0; }
}

AudioEditor::AudioEditor (ViewState& v) : view (v), vblank (this, [this]
{
    if (clip == nullptr) return;
    auto pos = clip->getPosition();
    auto s = (view.session.transport().getPosition() - pos.getStart()).inSeconds() + pos.getOffset().inSeconds();
    if (std::abs (s - headSec) * body().getWidth() / juce::jmax (0.001, fileLen()) < 0.5) return;
    auto b = body();
    repaint (secToX (headSec) - 1, b.getY(), 3, b.getHeight());
    headSec = s;
    repaint (secToX (headSec) - 1, b.getY(), 3, b.getHeight());
})
{
    setOpaque (true);
    for (auto* c : std::initializer_list<juce::Component*> { &name, &info, &gain, &normalize, &reverse, &fadeInShape, &fadeOutShape, &fadeInLabel, &fadeOutLabel })
        addChildComponent (c);
    name.setFont (Theme::ui (13.0f, true));
    info.setFont (Theme::mono (11.0f));
    info.setJustificationType (juce::Justification::centredRight);
    info.setColour (juce::Label::textColourId, Theme::soft);
    for (auto* l : { &fadeInLabel, &fadeOutLabel }) { l->setColour (juce::Label::textColourId, Theme::dim); l->setFont (Theme::ui (12.0f)); }

    gain.setSliderStyle (juce::Slider::LinearHorizontal);
    gain.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
    gain.setRange (-24.0, 12.0, 0.1);
    gain.setDoubleClickReturnValue (true, 0.0);
    gain.textFromValueFunction = [] (double v) { return (v > 0 ? "+" : "") + juce::String (v, 1) + " dB"; };
    gain.valueFromTextFunction = [] (const juce::String& t) { return t.getDoubleValue(); };
    gain.setTooltip ("Clip volume. Double-click for 0 dB");
    gain.onDragStart = [this] { view.session.mark ("Clip volume"); };
    gain.onValueChange = [this] { if (clip != nullptr) clip->setGainDB ((float) gain.getValue()); };

    normalize.setTooltip ("Turn the clip up until its loudest point is just under 0 dB");
    normalize.onClick = [this]
    {
        if (clip == nullptr) return;
        measurePeak();
        if (peakDb <= -99.0f) return;
        view.session.mark ("Normalize");
        clip->setGainDB (juce::jlimit (-24.0f, 24.0f, -0.1f - peakDb));
        updateInfo();
    };
    reverse.setClickingTogglesState (false);
    reverse.setTooltip ("Play the clip backwards");
    reverse.onClick = [this] { if (clip != nullptr) { view.session.mark ("Reverse"); clip->setIsReversed (! clip->getIsReversed()); updateInfo(); } };

    for (auto* cb : { &fadeInShape, &fadeOutShape })
        for (int i = 0; i < 4; ++i) cb->addItem (shapeNames[i], i + 1);
    fadeInShape.onChange = [this] { if (clip != nullptr) { view.session.mark ("Fade shape"); clip->setFadeInType (shapeTypes[juce::jmax (0, fadeInShape.getSelectedItemIndex())]); } };
    fadeOutShape.onChange = [this] { if (clip != nullptr) { view.session.mark ("Fade shape"); clip->setFadeOutType (shapeTypes[juce::jmax (0, fadeOutShape.getSelectedItemIndex())]); } };
}

AudioEditor::~AudioEditor()
{
    if (watched.isValid()) watched.removeListener (this);
}

void AudioEditor::setClip (te::WaveAudioClip* c)
{
    if (c == clip.get()) return;
    if (watched.isValid()) watched.removeListener (this);
    clip = c;
    thumb.reset();
    peakDb = -100.0f;
    watched = c != nullptr ? c->state : juce::ValueTree();
    if (watched.isValid()) watched.addListener (this);
    if (c != nullptr)
    {
        thumb = std::make_unique<te::SmartThumbnail> (c->edit.engine, c->getPlaybackFile(), *this, &c->edit);
        measurePeak();
    }
    for (auto* ch : getChildren()) ch->setVisible (c != nullptr);
    updateInfo();
    resized();
    repaint();
}

double AudioEditor::fileLen() const
{
    return clip != nullptr ? juce::jmax (0.001, clip->getSourceLength().inSeconds()) : 1.0;
}

double AudioEditor::xToSec (int x) const    { auto b = body(); return (x - b.getX()) / (double) juce::jmax (1, b.getWidth()) * fileLen(); }
int AudioEditor::secToX (double s) const    { auto b = body(); return b.getX() + (int) std::round (s / fileLen() * b.getWidth()); }

void AudioEditor::measurePeak()
{
    peakDb = -100.0f;
    if (clip == nullptr) return;
    auto f = clip->getOriginalFile();
    std::unique_ptr<juce::AudioFormatReader> r (clip->edit.engine.getAudioFileFormatManager().readFormatManager.createReaderFor (f));
    if (r == nullptr) return;
    auto pos = clip->getPosition();
    auto start = (juce::int64) (pos.getOffset().inSeconds() * r->sampleRate);
    auto num = (juce::int64) (pos.getLength().inSeconds() * r->sampleRate);
    std::vector<juce::Range<float>> levels ((size_t) juce::jmax (1, (int) r->numChannels));
    r->readMaxLevels (start, num, levels.data(), (int) r->numChannels);
    float peak = 0;
    for (auto& l : levels) peak = juce::jmax (peak, std::abs (l.getStart()), std::abs (l.getEnd()));
    peakDb = peak > 0 ? juce::Decibels::gainToDecibels (peak) : -100.0f;
}

void AudioEditor::updateInfo()
{
    if (clip == nullptr) return;
    name.setText (clip->getName(), juce::dontSendNotification);
    if (! gain.isMouseButtonDown()) gain.setValue (clip->getGainDB(), juce::dontSendNotification);
    reverse.setToggleState (clip->getIsReversed(), juce::dontSendNotification);
    fadeInShape.setSelectedItemIndex (shapeIndex (clip->getFadeInType()), juce::dontSendNotification);
    fadeOutShape.setSelectedItemIndex (shapeIndex (clip->getFadeOutType()), juce::dontSendNotification);
    if (tip.isNotEmpty()) { info.setText (tip, juce::dontSendNotification); return; }
    auto pos = clip->getPosition();
    auto bar = view.tempo().toBarsAndBeats (pos.getStart()).bars + 1;
    auto pk = peakDb + clip->getGainDB();
    info.setText ("Length " + juce::String (pos.getLength().inSeconds(), 2) + " s  -  starts at bar " + juce::String (bar)
                  + "  -  peak " + (peakDb > -99.0f ? juce::String (pk, 1) + " dB" : juce::String ("-inf")), juce::dontSendNotification);
    info.setColour (juce::Label::textColourId, pk > 0.05f ? Theme::rec : Theme::soft);
}

void AudioEditor::resized()
{
    auto r = getLocalBounds().removeFromTop (34).reduced (10, 6);
    name.setBounds (r.removeFromLeft (160));
    r.removeFromLeft (6);
    gain.setBounds (r.removeFromLeft (200));
    r.removeFromLeft (8);
    normalize.setBounds (r.removeFromLeft (84));
    r.removeFromLeft (4);
    reverse.setBounds (r.removeFromLeft (74));
    r.removeFromLeft (12);
    fadeInLabel.setBounds (r.removeFromLeft (52));
    fadeInShape.setBounds (r.removeFromLeft (100));
    r.removeFromLeft (8);
    fadeOutLabel.setBounds (r.removeFromLeft (60));
    fadeOutShape.setBounds (r.removeFromLeft (100));
    r.removeFromLeft (8);
    info.setBounds (r);
}

void AudioEditor::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
    g.setColour (Theme::line);
    g.fillRect (0, 33, getWidth(), 1);
    if (clip == nullptr || thumb == nullptr) return;

    auto b = body();
    auto pos = clip->getPosition();
    const double off = pos.getOffset().inSeconds(), len = pos.getLength().inSeconds(), total = fileLen();

    // seconds ruler
    auto ruler = juce::Rectangle<int> (b.getX(), 34, b.getWidth(), 18);
    double step = 0.05;
    for (double s : { 0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0 }) if (total / step > 12) step = s;
    g.setFont (Theme::mono (10.0f));
    for (double s = 0; s < total * 0.97; s += step)
    {
        auto x = secToX (s);
        g.setColour (juce::Colour (0xff6a6e74));
        g.fillRect (x, ruler.getY() + 4, 1, 14);
        g.setColour (Theme::dim);
        g.drawText (juce::String ((int) s / 60) + ":" + juce::String (std::fmod (s, 60.0), step < 1.0 ? 2 : 0).paddedLeft ('0', step < 1.0 ? 5 : 2),
                    x + 4, ruler.getY(), 70, 16, juce::Justification::centredLeft, false);
    }

    g.setColour (juce::Colour (0xff17181a));
    g.fillRoundedRectangle (b.toFloat(), 6.0f);

    // the whole file, dim
    g.setColour (Theme::wave.withAlpha (0.22f));
    thumb->drawChannels (g, b.reduced (0, 4), { te::TimePosition(), te::TimePosition::fromSeconds (total) }, juce::Decibels::decibelsToGain (clip->getGainDB()));

    // the part that plays, bright
    auto reg = juce::Rectangle<int>::leftTopRightBottom (secToX (off), b.getY(), secToX (off + len), b.getBottom());
    g.setColour (juce::Colour (0xd0282c31));
    g.fillRect (reg);
    g.saveState();
    g.reduceClipRegion (reg);
    g.setColour (Theme::wave);
    thumb->drawChannels (g, b.reduced (0, 4), { te::TimePosition(), te::TimePosition::fromSeconds (total) }, juce::Decibels::decibelsToGain (clip->getGainDB()));

    // hits: a line on each attack
    if (view.session.hits != nullptr)
        if (auto hits = view.session.hits->hitsFor (clip->getPlaybackFile().getFile()))
        {
            int lastX = -10;
            for (auto h : *hits)
            {
                const int x = secToX (h);
                if (x - lastX < 3) continue;
                const bool playing = h >= off && h <= off + len;
                g.setColour (Theme::hit.withMultipliedAlpha (playing ? 1.0f : 0.35f));
                g.fillRect (x, b.getY() + 2, 1, b.getHeight() - 4);
                lastX = x;
            }
        }

    // fades
    const double pxs = b.getWidth() / total;
    auto fi = clip->getFadeIn().inSeconds() * pxs, fo = clip->getFadeOut().inSeconds() * pxs;
    auto curve = [&] (bool in, double w) -> juce::Path
    {
        juce::Path p;
        auto type = in ? clip->getFadeInType() : clip->getFadeOutType();
        const int steps = 32;
        for (int i = 0; i <= steps; ++i)
        {
            float u = i / (float) steps, gn = 1.0f;
            switch (type)
            {
                case te::AudioFadeCurve::convex:  gn = std::sin (u * juce::MathConstants<float>::halfPi); break;
                case te::AudioFadeCurve::concave: gn = 1.0f - std::cos (u * juce::MathConstants<float>::halfPi); break;
                case te::AudioFadeCurve::sCurve:  gn = 0.5f - 0.5f * std::cos (u * juce::MathConstants<float>::pi); break;
                default:                          gn = u; break;
            }
            auto x = in ? reg.getX() + u * (float) w : reg.getRight() - u * (float) w;
            auto y = reg.getBottom() - gn * reg.getHeight();
            if (i == 0) p.startNewSubPath ((float) x, (float) y); else p.lineTo ((float) x, (float) y);
        }
        return p;
    };
    g.setColour (juce::Colours::white.withAlpha (0.9f));
    if (fi > 0.5) g.strokePath (curve (true, fi), juce::PathStrokeType (1.5f));
    if (fo > 0.5) g.strokePath (curve (false, fo), juce::PathStrokeType (1.5f));
    g.restoreState();

    // crop handles and fade handles
    g.setColour (Theme::blue);
    g.fillRect (reg.getX(), reg.getY(), 2, reg.getHeight());
    g.fillRect (reg.getRight() - 2, reg.getY(), 2, reg.getHeight());
    g.setColour (Theme::text);
    g.drawRect (juce::Rectangle<float> ((float) (reg.getX() + fi) - 5.0f, (float) reg.getY() + 4.0f, 10.0f, 10.0f), 1.5f);
    g.drawRect (juce::Rectangle<float> ((float) (reg.getRight() - fo) - 5.0f, (float) reg.getY() + 4.0f, 10.0f, 10.0f), 1.5f);

    // playhead
    if (headSec >= 0 && headSec <= total)
    {
        g.setColour (juce::Colours::white);
        g.fillRect (secToX (headSec), b.getY(), 1, b.getHeight());
    }
}

void AudioEditor::mouseMove (const juce::MouseEvent& e)
{
    if (clip == nullptr) return;
    auto pos = clip->getPosition();
    auto x0 = secToX (pos.getOffset().inSeconds()), x1 = secToX ((pos.getOffset() + pos.getLength()).inSeconds());
    using MC = juce::MouseCursor;
    if (std::abs (e.x - x0) <= 6 || std::abs (e.x - x1) <= 6)  setMouseCursor (MC::LeftRightResizeCursor);
    else if (e.x > x0 && e.x < x1 && body().contains (e.getPosition())) setMouseCursor (MC::DraggingHandCursor);
    else setMouseCursor (MC::NormalCursor);
}

void AudioEditor::mouseDown (const juce::MouseEvent& e)
{
    mode = Mode::none;
    if (clip == nullptr || ! body().expanded (8, 0).contains (e.getPosition())) return;
    startPos = clip->getPosition();
    grabSec = xToSec (e.x);
    startOff = startPos.getOffset().inSeconds();
    auto b = body();
    const double pxs = b.getWidth() / fileLen();
    auto x0 = secToX (startOff), x1 = secToX (startOff + startPos.getLength().inSeconds());
    auto fiX = x0 + clip->getFadeIn().inSeconds() * pxs, foX = x1 - clip->getFadeOut().inSeconds() * pxs;

    if (e.y < b.getY() + 20 && std::abs (e.x - fiX) <= 8)       mode = Mode::fadeIn;
    else if (e.y < b.getY() + 20 && std::abs (e.x - foX) <= 8)  mode = Mode::fadeOut;
    else if (std::abs (e.x - x0) <= 6)                          mode = Mode::trimStart;
    else if (std::abs (e.x - x1) <= 6)                          mode = Mode::trimEnd;
    else if (e.x > x0 && e.x < x1)                              mode = Mode::slip;
    if (mode != Mode::none)
        view.session.mark ("Edit clip");
}

void AudioEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (clip == nullptr || mode == Mode::none) return;
    const double d = xToSec (e.x) - grabSec, total = fileLen();
    const double len = startPos.getLength().inSeconds();
    auto secs = [] (double s) { return juce::String (s, 3) + " s"; };

    switch (mode)
    {
        case Mode::trimStart:
        {
            auto dd = juce::jlimit (-startOff, juce::jmax (-startOff, len - 0.01), d);
            dd = juce::jmax (dd, -startPos.getStart().inSeconds());
            clip->setStart (startPos.getStart() + te::TimeDuration::fromSeconds (dd), true, false);
            tip = "Start cropped - length " + secs (len - dd);
            break;
        }
        case Mode::trimEnd:
        {
            auto dd = juce::jlimit (0.01 - len, juce::jmax (0.01 - len, total - startOff - len), d);
            clip->setEnd (startPos.getEnd() + te::TimeDuration::fromSeconds (dd), true);
            tip = "End cropped - length " + secs (len + dd);
            break;
        }
        case Mode::slip:
        {
            auto newOff = juce::jlimit (0.0, juce::jmax (0.0, total - len), startOff - d);
            clip->setOffset (te::TimeDuration::fromSeconds (newOff));
            tip = "Audio slid " + juce::String (newOff < startOff ? "later" : "earlier") + " by " + secs (std::abs (newOff - startOff));
            break;
        }
        case Mode::fadeIn:
        case Mode::fadeOut:
        {
            auto t = xToSec (e.x) - startOff;
            auto f = mode == Mode::fadeIn ? t : len - t;
            auto other = (mode == Mode::fadeIn ? clip->getFadeOut() : clip->getFadeIn()).inSeconds();
            f = juce::jlimit (0.0, juce::jmax (0.0, len - other), f);
            if (mode == Mode::fadeIn) clip->setFadeIn (te::TimeDuration::fromSeconds (f));
            else                      clip->setFadeOut (te::TimeDuration::fromSeconds (f));
            tip = (mode == Mode::fadeIn ? "Fade in " : "Fade out ") + secs (f);
            break;
        }
        case Mode::none: break;
    }
    updateInfo();
    repaint();
}

void AudioEditor::mouseUp (const juce::MouseEvent&)
{
    mode = Mode::none;
    tip = {};
    measurePeak();
    updateInfo();
    repaint();
}
