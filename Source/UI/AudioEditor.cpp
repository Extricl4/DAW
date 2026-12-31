#include "AudioEditor.h"
#include "Waveform.h"
#include "Core/HitFinder.h"

namespace
{
    // the design's order: Smooth, Straight, Slow start, Fast start
    const char* shapeNames[] = { "Smooth", "Straight", "Slow start", "Fast start" };
    const te::AudioFadeCurve::Type shapeTypes[] = { te::AudioFadeCurve::sCurve, te::AudioFadeCurve::linear, te::AudioFadeCurve::concave, te::AudioFadeCurve::convex };
    int shapeIndex (te::AudioFadeCurve::Type t)     { for (int i = 0; i < 4; ++i) if (shapeTypes[i] == t) return i; return 1; }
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
    for (auto* c : std::initializer_list<juce::Component*> { &gain, &normalize, &reverse, &fadeInShape, &fadeOutShape })
        addChildComponent (c);

    gain.setTag ("Vol");
    gain.slider.setRange (-24.0, 12.0, 0.1);
    gain.slider.setDoubleClickReturnValue (true, 0.0);
    gain.setTooltip ("Clip volume");
    gain.slider.setTooltip ("Clip volume");
    gain.slider.onDragStart = [this] { view.session.mark ("Clip volume"); };
    gain.slider.onValueChange = [this]
    {
        if (clip != nullptr) clip->setGainDB ((float) gain.slider.getValue());
        repaint (gainText);
    };

    normalize.setTooltip ("Normalize");
    normalize.onClick = [this]
    {
        if (clip == nullptr) return;
        measurePeak();
        if (peakDb <= -99.0f) return;
        view.session.mark ("Normalize");
        clip->setGainDB (juce::jlimit (-24.0f, 12.0f, -0.1f - peakDb));
        updateInfo();
    };
    reverse.setTooltip ("Reverse");
    reverse.onClick = [this] { if (clip != nullptr) { view.session.mark ("Reverse"); clip->setIsReversed (! clip->getIsReversed()); updateInfo(); } };

    for (auto* cb : { &fadeInShape, &fadeOutShape })
    {
        Theme::setKind (*cb, "fsel");
        for (int i = 0; i < 4; ++i) cb->addItem (shapeNames[i], i + 1);
    }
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
    peakDb = -100.0f;
    measured = {};
    watched = c != nullptr ? c->state : juce::ValueTree();
    if (watched.isValid()) watched.addListener (this);
    if (c != nullptr)
        measurePeak();
    for (auto* ch : std::initializer_list<juce::Component*> { &gain, &normalize, &reverse, &fadeInShape, &fadeOutShape })
        ch->setVisible (c != nullptr);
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

// The loudest point of the part that plays.
void AudioEditor::measurePeak()
{
    if (clip == nullptr) { peakDb = -100.0f; measured = {}; return; }
    const auto f = clip->getOriginalFile();
    const auto pos = clip->getPosition();
    const double len = pos.getLength().inSeconds();
    double from = pos.getOffset().inSeconds();
    if (clip->getIsReversed())                       // a reversed clip plays the file backwards: counted from its end
        from = clip->getSourceLength().inSeconds() - from - len;
    const auto part = f.getFullPathName() + "|" + juce::String (from, 6) + "|" + juce::String (len, 6);
    if (part == measured) return;                    // the same part as last time: nothing is read again

    float peak = -1.0f;
    if (auto p = view.session.peaks != nullptr ? view.session.peaks->peaksFor (f) : nullptr)
    {
        // from the waveform that's already in memory (the lowest and highest of every 64 samples): no reading at all
        using P = WavePeaks::Peaks;
        const int bins = p->bins (false), per = p->channels * 3;
        const int a = juce::jlimit (0, bins, (int) std::floor (from * p->sampleRate / P::fineBin));
        const int b = juce::jlimit (a, bins, (int) std::ceil ((from + len) * p->sampleRate / P::fineBin));
        int top = 0;
        for (size_t i = (size_t) a * (size_t) per, end = (size_t) b * (size_t) per; i + 1 < end; i += 3)
            top = juce::jmax (top, std::abs ((int) p->fine[i]), std::abs ((int) p->fine[i + 1]));
        if (top < 32767) peak = (float) top / 32767.0f;       // at full scale the file may be louder still: it's read
    }
    if (peak < 0.0f)
    {
        std::unique_ptr<juce::AudioFormatReader> r (clip->edit.engine.getAudioFileFormatManager().readFormatManager.createReaderFor (f));
        if (r == nullptr) { peakDb = -100.0f; measured = {}; return; }       // (not there yet: asked again next time)
        std::vector<juce::Range<float>> levels ((size_t) juce::jmax (1, (int) r->numChannels));
        r->readMaxLevels ((juce::int64) (from * r->sampleRate), (juce::int64) (len * r->sampleRate), levels.data(), (int) r->numChannels);
        peak = 0.0f;
        for (auto& l : levels) peak = juce::jmax (peak, std::abs (l.getStart()), std::abs (l.getEnd()));
    }
    peakDb = peak > 0 ? juce::Decibels::gainToDecibels (peak) : -100.0f;
    measured = part;
}

void AudioEditor::updateInfo()
{
    if (clip == nullptr) return;
    nameText = clip->getName();
    if (! gain.slider.isMouseButtonDown()) gain.slider.setValue (clip->getGainDB(), juce::dontSendNotification);
    reverse.setPressed (clip->getIsReversed());
    fadeInShape.setSelectedItemIndex (shapeIndex (clip->getFadeInType()), juce::dontSendNotification);
    fadeOutShape.setSelectedItemIndex (shapeIndex (clip->getFadeOutType()), juce::dontSendNotification);
    auto pos = clip->getPosition();
    auto bar = view.tempo().toBarsAndBeats (pos.getStart()).bars + 1;
    auto pk = peakDb + clip->getGainDB();
    infoRed = tip.isEmpty() && peakDb > -99.0f && pk > 0.05f;
    infoText = tip.isNotEmpty() ? tip
             : juce::String::fromUTF8 ("Length ") + juce::String (pos.getLength().inSeconds(), 2) + juce::String::fromUTF8 (" s \xc2\xb7 starts at bar ") + juce::String (bar)
               + juce::String::fromUTF8 (" \xc2\xb7 peak ") + (peakDb > -99.0f ? Fmt::signedNum (pk, 1) + " dB" : Fmt::db (-100.0, 1));
    repaint();
}

void AudioEditor::resized()
{
    // .cbar, 8 px between things
    auto r = getLocalBounds().removeFromTop (barH - 1).reduced (8, 0);
    const int cy = r.getCentreY();
    int x = r.getX();
    seps.clear();
    const int nw = juce::jmin (180, juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f, 600), nameText) + 2);
    nameArea = { x, cy - 10, nw, 20 };                x += nw + 8;
    x += 4; seps.push_back (x); x += 1 + 4 + 8;
    gain.setBounds (x, cy - 10, 150, 20);              x += 150 + 8;
    gainText = { x, cy - 10, 56, 20 };                 x += 56 + 8;
    const int bw1 = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), "Normalize") + 22;
    normalize.setBounds (x, cy - 13, bw1, 26);         x += bw1 + 8;
    const int bw2 = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), "Reverse") + 22;
    reverse.setBounds (x, cy - 13, bw2, 26);           x += bw2 + 8;
    x += 4; seps.push_back (x); x += 1 + 4 + 8;
    const int sw = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), "Slow start") + 16 + 22;
    const int l1 = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), "Fade in");
    fadeInLabel = { x, cy - 10, l1, 20 };              x += l1 + 6;
    fadeInShape.setBounds (x, cy - 13, sw, 26);        x += sw + 8;
    const int l2 = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), "Fade out");
    fadeOutLabel = { x, cy - 10, l2, 20 };             x += l2 + 6;
    fadeOutShape.setBounds (x, cy - 13, sw, 26);       x += sw + 8;
    infoArea = juce::Rectangle<int>::leftTopRightBottom (x, cy - 10, r.getRight(), cy + 10);
}

void AudioEditor::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
    g.setColour (juce::Colour (0xff2a2b2e));
    g.fillRect (0, 0, getWidth(), barH);
    g.setColour (Theme::edge);
    g.fillRect (0, barH - 1, getWidth(), 1);
    if (clip == nullptr || view.session.peaks == nullptr) return;

    // ---- toolbar text
    g.setColour (Theme::text);
    g.setFont (Theme::font (12.0f, 600));
    g.drawText (nameText, nameArea, juce::Justification::centredLeft, true);
    for (auto x : seps) paintSep (g, { x, 0, 1, barH });
    g.setColour (Theme::soft);
    g.setFont (Theme::mono (11.0f, 500));
    g.drawText (Fmt::signedNum (gain.slider.getValue(), 1) + " dB", gainText, juce::Justification::centredLeft, false);
    g.setColour (Theme::dim);
    g.setFont (Theme::font (12.0f));
    g.drawText ("Fade in", fadeInLabel, juce::Justification::centredLeft, false);
    g.drawText ("Fade out", fadeOutLabel, juce::Justification::centredLeft, false);
    g.setColour (infoRed ? Theme::rec : Theme::mute);
    g.setFont (Theme::mono (11.0f, 500));
    g.drawText (infoText, infoArea, juce::Justification::centredRight, true);

    auto b = body();
    auto pos = clip->getPosition();
    const double off = pos.getOffset().inSeconds(), len = pos.getLength().inSeconds(), total = fileLen();
    const auto file = clip->getPlaybackFile().getFile();
    const float gainLin = juce::Decibels::decibelsToGain (clip->getGainDB());
    const bool two = clip->getAudioFile().getNumChannels() > 1;

    // ---- seconds ruler (.edrul)
    auto ruler = rulerArea();
    g.setColour (juce::Colour (0xff3a3d42));
    g.fillRect (ruler.removeFromBottom (1));
    double step = 60.0;
    for (double s : { 0.05, 0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 30.0, 60.0 }) if (total / s <= 12) { step = s; break; }
    g.setFont (Theme::mono (10.0f, 500));
    for (double s = 0; s <= total * 0.95; s += step)
    {
        auto x = secToX (s);
        g.setColour (juce::Colour (0xff6a6e74));
        g.fillRect (x, ruler.getY() + 2, 1, ruler.getHeight() - 2);
        g.setColour (Theme::dim);
        auto secs = std::fmod (s, 60.0);
        g.drawText (juce::String ((int) (s / 60)) + ":" + (secs < 10 ? "0" : "") + juce::String (secs, step < 1.0 ? 2 : 0),
                    x + 4, ruler.getY(), 80, ruler.getHeight() - 2, juce::Justification::bottomLeft, false);
    }

    // ---- the wave box (.edw)
    g.setColour (juce::Colour (0xff17181a));
    g.fillRoundedRectangle (b.toFloat(), 6.0f);
    g.saveState();
    juce::Path box;
    box.addRoundedRectangle (b.toFloat(), 6.0f);
    g.reduceClipRegion (box);

    // level lines (.edgrid) at -6, -12 (-18 for one channel) dB, labelled at the left (.edglab)
    {
        const bool full = Waveform::fullerWaves;
        struct Ch { float centre, amp; const char* name; };
        std::vector<Ch> chans = two ? std::vector<Ch> { { 0.25f, 0.225f, "L" }, { 0.75f, 0.225f, "R" } } : std::vector<Ch> { { 0.5f, 0.46f, "" } };
        g.setFont (Theme::mono (9.0f, 500));
        for (auto& ch : chans)
        {
            for (int db : two ? std::vector<int> { -6, -12 } : std::vector<int> { -6, -12, -18 })
            {
                auto a = std::pow (10.0f, db / 20.0f);
                auto y = (full ? std::pow (a, 0.72f) : a) * ch.amp;
                for (float yy : { ch.centre - y, ch.centre + y })
                {
                    g.setColour (juce::Colour (0xff30353b));
                    g.fillRect ((float) b.getX(), b.getY() + yy * b.getHeight(), (float) b.getWidth(), 1.0f);
                }
                g.setColour (juce::Colour (0xff5f666f));
                g.drawText (Fmt::signedNum (db, 0), b.getX() + 4, (int) (b.getY() + (ch.centre - y) * b.getHeight()) - 6, 30, 12, juce::Justification::centredLeft, false);
            }
            if (*ch.name)
            {
                g.setColour (juce::Colour (0xff5f666f));
                g.drawText (ch.name, b.getX() + 4, (int) (b.getY() + ch.centre * b.getHeight()) - 6, 30, 12, juce::Justification::centredLeft, false);
            }
        }
    }

    Waveform::Style st;
    st.split = true;
    st.fuller = Waveform::fullerWaves;
    st.height = two ? 0.9f : 0.92f;

    // the whole file, faint (.edfull)
    auto reg = juce::Rectangle<int>::leftTopRightBottom (secToX (off), b.getY(), secToX (off + len), b.getBottom());
    {
        juce::Graphics::ScopedSaveState outside (g);
        g.excludeClipRegion (reg);
        auto faint = st;
        faint.wave = Theme::wave.withMultipliedAlpha (0.26f);
        faint.mid = Theme::waveMid.withMultipliedAlpha (0.26f);
        Waveform::draw (g, b, *view.session.peaks, file, 0.0, total, gainLin, faint);
    }

    // the part that plays (.edreg): a lighter box with its waveform, fades and handles
    g.setColour (juce::Colour (0xd1282c31));
    g.fillRect (reg);
    g.saveState();
    g.reduceClipRegion (reg);
    auto lit = st;
    lit.gainAt = [this, off] (double fileSec) { return Waveform::fadeGain (*clip, fileSec - off); };
    if (! Waveform::draw (g, b, *view.session.peaks, file, 0.0, total, gainLin, lit))
    {
        g.setColour (Theme::waveMid);
        g.fillRect (reg.getX(), b.getCentreY(), reg.getWidth(), 1);
    }
    if (auto hits = view.session.hits != nullptr ? view.session.hits->hitsFor (file) : nullptr)
        Waveform::drawHits (g, b, *hits, 0.0, total, Theme::hit);

    // fades (.fades): shaded above the curve, the curve as a white line
    const double fi = juce::jmin (clip->getFadeIn().inSeconds(), len), fo = juce::jmin (clip->getFadeOut().inSeconds(), len - fi);
    auto regF = reg.toFloat();
    auto curve = [&] (double a, double c)
    {
        juce::Path p;
        for (int k = 0; k <= 20; ++k)
        {
            const double t = a + (c - a) * k / 20.0;
            const float x = regF.getX() + (float) (t / juce::jmax (0.001, len)) * regF.getWidth();
            const float y = regF.getY() + (1.0f - Waveform::fadeGain (*clip, t)) * regF.getHeight();
            if (k == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        return p;
    };
    for (int side = 0; side < 2; ++side)
    {
        const bool in = side == 0;
        if ((in ? fi : fo) <= 0) continue;
        auto line = in ? curve (0.0, fi) : curve (len - fo, len);
        auto shade = line;
        const float xa = regF.getX() + (float) ((in ? 0.0 : len - fo) / len) * regF.getWidth();
        const float xb = regF.getX() + (float) ((in ? fi : len) / len) * regF.getWidth();
        shade.lineTo (in ? xb : xb, regF.getY());
        shade.lineTo (in ? xa : xa, regF.getY());
        shade.closeSubPath();
        g.setColour (juce::Colour (0x800a0b0c));
        g.fillPath (shade);
        g.setColour (Theme::white);
        g.strokePath (line, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.restoreState();
    g.setColour (juce::Colour (0xff4a4e55));
    g.drawRect (reg, 1);

    // crop handles (.edh): a 2 px blue line at each end; fade handles (.efh): small squares at the top
    g.setColour (Theme::blue);
    g.fillRect (reg.getX() - 1, reg.getY(), 2, reg.getHeight());
    g.fillRect (reg.getRight() - 1, reg.getY(), 2, reg.getHeight());
    const double pxs = b.getWidth() / total;
    for (auto hx : { reg.getX() + fi * pxs, reg.getRight() - fo * pxs })
    {
        auto sq = juce::Rectangle<float> (11.0f, 11.0f).withCentre ({ (float) hx, (float) reg.getY() + 4.0f + 5.5f });
        g.setColour (juce::Colour (0xff1f2124));
        g.fillRoundedRectangle (sq, 2.0f);
        g.setColour (Theme::white);
        g.drawRoundedRectangle (sq.reduced (0.75f), 2.0f, 1.5f);
    }

    // playhead (.edhead)
    if (headSec >= 0 && headSec <= total)
    {
        g.setColour (Theme::white);
        g.fillRect (secToX (headSec), b.getY(), 1, b.getHeight());
    }
    g.restoreState();
    g.setColour (juce::Colour (0xff2c2e32));
    g.drawRoundedRectangle (b.toFloat().reduced (0.5f), 6.0f, 1.0f);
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
    if (clip == nullptr) return;
    if (rulerArea().contains (e.getPosition())) { seeking = true; seekTo (e.x); return; }
    if (! body().expanded (8, 0).contains (e.getPosition())) return;
    startPos = clip->getPosition();
    grabSec = xToSec (e.x);
    startOff = startPos.getOffset().inSeconds();
    auto b = body();
    const double pxs = b.getWidth() / fileLen();
    auto x0 = secToX (startOff), x1 = secToX (startOff + startPos.getLength().inSeconds());
    auto fiX = x0 + clip->getFadeIn().inSeconds() * pxs, foX = x1 - clip->getFadeOut().inSeconds() * pxs;

    if (e.y < b.getY() + 20 && std::abs (e.x - fiX) <= 8)       mode = Mode::fadeIn;
    else if (e.y < b.getY() + 20 && std::abs (e.x - foX) <= 8)  mode = Mode::fadeOut;
    else if (rulerArea().contains (e.getPosition()))            { seekTo (e.x); return; }
    else if (std::abs (e.x - x0) <= 6)                          mode = Mode::trimStart;
    else if (std::abs (e.x - x1) <= 6)                          mode = Mode::trimEnd;
    else if (e.x > x0 && e.x < x1)                              mode = Mode::slip;
    if (mode != Mode::none)
        view.session.mark ("Edit clip");
}

void AudioEditor::seekTo (int x)
{
    // the ruler moves the playhead (the file's time, placed where the clip puts it)
    if (clip == nullptr) return;
    auto pos = clip->getPosition();
    auto t = pos.getStart() - pos.getOffset() + te::TimeDuration::fromSeconds (juce::jlimit (0.0, fileLen(), xToSec (x)));
    view.session.setPlayhead (juce::jmax (te::TimePosition(), t));
}

void AudioEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (seeking) { seekTo (e.x); return; }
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
            tip = juce::String::fromUTF8 ("Start cropped \xc2\xb7 length ") + secs (len - dd);
            break;
        }
        case Mode::trimEnd:
        {
            auto dd = juce::jlimit (0.01 - len, juce::jmax (0.01 - len, total - startOff - len), d);
            dd = juce::jmin (dd, juce::jmax (0.0, (view.endTime() - startPos.getEnd()).inSeconds()));    // not past the song's end
            clip->setEnd (startPos.getEnd() + te::TimeDuration::fromSeconds (dd), true);
            tip = juce::String::fromUTF8 ("End cropped \xc2\xb7 length ") + secs (len + dd);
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
    seeking = false;
    mode = Mode::none;
    tip = {};
    measurePeak();
    updateInfo();
    repaint();
}
