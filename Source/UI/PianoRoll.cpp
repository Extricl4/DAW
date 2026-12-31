#include "PianoRoll.h"
#include "Browser.h"

static bool isBlack (int n)    { n %= 12; return n == 1 || n == 3 || n == 6 || n == 8 || n == 10; }

// note names the way Cubase writes them: middle C (MIDI 60) is C3
static juce::String noteName (int n)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    n = juce::jlimit (0, 127, n);
    return juce::String (names[n % 12]) + juce::String (n / 12 - 2);
}

PianoRoll::PianoRoll (ViewState& v) : view (v), vblank (this, [this]
{
    // the playhead line: only the two thin strips it leaves and enters are repainted
    if (clip == nullptr) return;
    auto b = view.toBeat (view.session.transport().getPosition()) - contentStart();
    if (std::abs (b - headBeat) * zoom < 0.5) return;
    auto g = gridArea();
    auto oldX = beatToX (headBeat), newX = beatToX (b);
    headBeat = b;
    repaint (oldX - 1, g.getY() - rulerH, 3, g.getHeight() + rulerH);
    repaint (newX - 1, g.getY() - rulerH, 3, g.getHeight() + rulerH);
    if (view.session.transport().isPlaying()) repaint (0, g.getY(), keyW, g.getHeight());     // keys light up as notes play
})
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    for (auto& t : tools) addAndMakeVisible (t);
    for (auto* c : std::initializer_list<juce::Component*> { &snapBtn, &gridBox, &hearBtn, &lenBox, &quantizeBtn, &popBtn, &drumBtn })
        addAndMakeVisible (c);
    drumBtn.setTooltip ("Drum mode");
    drumBtn.onClick = [this] { setDrumMode (! drumMode, true); };
    addAndMakeVisible (humBtn);
    humBtn.setTooltip ("Hum to MIDI: hum or play a melody, get the notes");
    humBtn.onClick = [this] { if (hum != nullptr && hum->isVisible()) closeHum(); else openHum(); };

    const char* tips[] = { "Select (1)", "Pencil (2)", "Eraser (3)" };
    for (int i = 0; i < 3; ++i)
    {
        tools[i].setTooltip (tips[i]);
        tools[i].onClick = [this, i] { setToolIndex (i); };
    }
    tools[0].setPressed (true);
    snapBtn.setTooltip ("Snap notes to grid");
    snapBtn.setPressed (rollSnap);
    snapBtn.onClick = [this] { rollSnap = ! rollSnap; snapBtn.setPressed (rollSnap); repaint(); };
    Theme::setKind (gridBox, "gsel");
    gridBox.setTooltip ("Piano roll grid");
    gridBox.addItemList ({ "1/4", "1/8", "1/16", "1/32", "1/64", "1/8 T", "1/16 T", "1/32 T" }, 1);
    gridBox.setSelectedItemIndex (2, juce::dontSendNotification);
    gridBox.onChange = [this]
    {
        const double v[] = { 1.0, 0.5, 0.25, 0.125, 0.0625, 1.0 / 3.0, 1.0 / 6.0, 1.0 / 12.0 };
        rollGrid = v[juce::jlimit (0, 7, gridBox.getSelectedItemIndex())];
        repaint();
    };
    hearBtn.setTooltip ("Hear notes");
    hearBtn.setPressed (hear);
    hearBtn.onClick = [this] { hear = ! hear; hearBtn.setPressed (hear); };
    Theme::setKind (lenBox, "fsel");
    lenBox.addItemList ({ "Grid", "1/1", "1/2", "1/4", "1/8", "1/16", "1/32" }, 1);
    lenBox.setSelectedItemIndex (0, juce::dontSendNotification);
    lenBox.onChange = [this]
    {
        const double v[] = { 0.0, 4.0, 2.0, 1.0, 0.5, 0.25, 0.125 };
        noteLen = v[juce::jlimit (0, 6, lenBox.getSelectedItemIndex())];
    };
    quantizeBtn.setTooltip ("Quantize (Q)");
    quantizeBtn.onClick = [this] { quantize(); };
    popBtn.iconStroke = 2.2f;
    popBtn.setTooltip ("Open in its own window");
    popBtn.onClick = [this] { if (onPopOut) onPopOut(); };
    addChildComponent (velTab);
    addAndMakeVisible (namesBtn);
    namesOnNotes = view.session.settings.getBoolValue ("rollNamesNotes", true);
    namesOnKeys = view.session.settings.getBoolValue ("rollNamesKeys", true);
    namesBtn.setTooltip ("Note names");
    namesBtn.onClick = [this]
    {
        juce::PopupMenu m;
        m.addSectionHeader ("Note names");
        m.addItem (1, "On the notes", true, namesOnNotes);
        m.addItem (2, "On the piano keys", true, namesOnKeys);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&namesBtn).withMinimumWidth (190),
                         [safe = juce::Component::SafePointer<PianoRoll> (this)] (int r)
        {
            if (safe == nullptr || r <= 0) return;
            if (r == 1) safe->namesOnNotes = ! safe->namesOnNotes;
            if (r == 2) safe->namesOnKeys = ! safe->namesOnKeys;
            safe->view.session.settings.setValue ("rollNamesNotes", safe->namesOnNotes);
            safe->view.session.settings.setValue ("rollNamesKeys", safe->namesOnKeys);
            safe->repaint();
        });
    };
    showVel = view.session.settings.getBoolValue ("rollVelocityShown", false);    // only when you ask for it
    laneH = juce::jlimit (60, 400, view.session.settings.getIntValue ("rollVelocityHeight", 130));
    velTab.setPressed (showVel);
    velTab.setTooltip ("Velocity lane");
    velTab.onClick = [this]
    {
        showVel = ! showVel;
        velTab.setPressed (showVel);
        view.session.settings.setValue ("rollVelocityShown", showVel);
        layoutVelocity();
    };
    releaser.fn = [this] { stopNotes(); };
    view.addChangeListener (this);
}

void PianoRoll::layoutKeys()
{
    namesW = hasDrumNames ? (big ? 152 : 128) : 0;
    keyW = (big ? 96 : 72) + namesW;
}

namespace
{
    // the General MIDI drum map (most drum plugins follow it for the main pieces)
    const char* gmDrum (int n)
    {
        static const char* names[] = { "Kick 2", "Kick", "Side stick", "Snare", "Clap", "Snare 2", "Low floor tom", "Hi-hat closed",
                                       "High floor tom", "Hi-hat pedal", "Low tom", "Hi-hat open", "Low-mid tom", "High-mid tom",
                                       "Crash", "High tom", "Ride", "China", "Ride bell", "Tambourine", "Splash", "Cowbell", "Crash 2",
                                       "Vibraslap", "Ride 2", "High bongo", "Low bongo", "Mute high conga", "Open high conga", "Low conga",
                                       "High timbale", "Low timbale", "High agogo", "Low agogo", "Cabasa", "Maracas", "Short whistle",
                                       "Long whistle", "Short guiro", "Long guiro", "Claves", "High wood block", "Low wood block",
                                       "Mute cuica", "Open cuica", "Mute triangle", "Open triangle" };
        return n >= 35 && n <= 81 ? names[n - 35] : nullptr;
    }
    bool looksLikeDrums (const juce::String& name)          // a drum plugin or a track for drums, by its name
    {
        const auto n = " " + name.toLowerCase() + " ";
        for (auto* w : { "drum", "superior", "ezdrummer", "ssd", "slate", "getgood", "ggd ", "battery", "bfd", " kit", "perc",
                         "808", "909", "beat", "kick", "snare" })
            if (n.contains (w)) return true;
        return false;
    }
    juce::Colour drumFamily (const juce::String& name)       // a quiet colour per kind of drum: easier to find your way
    {
        const auto n = name.toLowerCase();
        auto has = [&n] (std::initializer_list<const char*> words) { for (auto* w : words) if (n.contains (w)) return true; return false; };
        if (has ({ "kick", "bass drum", "bd" }))                                   return juce::Colour (0xffe0864a);
        if (has ({ "snare", "rim", "stick", "clap", "sd" }))                       return juce::Colour (0xffe05563);
        if (has ({ "hat", "hh" }))                                                 return juce::Colour (0xffe3c457);
        if (has ({ "tom" }))                                                       return juce::Colour (0xff5b94e3);
        if (has ({ "crash", "ride", "china", "splash", "cymbal", "bell", "stack" })) return juce::Colour (0xff45c2a8);
        return juce::Colour (0xffa184e0);
    }
    bool looksLikeNoteName (const juce::String& s)          // "C3", "F#-1": a plugin naming keys the usual way, not a drum map
    {
        auto t = s.trim();
        if (t.length() < 2 || t.length() > 4 || juce::String ("CDEFGAB").indexOfChar (t[0]) < 0) return false;
        auto rest = t.substring (1);
        if (rest.startsWithChar ('#') || rest.startsWithChar ('b')) rest = rest.substring (1);
        return rest.isNotEmpty() && rest.removeCharacters ("-").containsOnly ("0123456789");
    }
}

void PianoRoll::updateDrums (bool force)
{
    te::Plugin* inst = nullptr;
    auto* track = clip != nullptr ? dynamic_cast<te::AudioTrack*> (clip->getTrack()) : nullptr;
    if (track != nullptr) inst = view.session.instrumentOf (*track);
    drumCheckQueued = false;
    const auto id = inst != nullptr ? inst->itemID : te::EditItemID();
    const auto trackName = track != nullptr ? track->getName() : juce::String();
    if (! force && id == drumsFor && trackName == drumsTrackName) return;
    drumsFor = id;
    drumsTrackName = trackName;                                        // (renamed to "Drums": it's looked at again)
    for (auto& n : drumNames) n = {};
    pluginNames = false;

    // Not pitched (a drum kit, a set of sounds on keys): the plugin's own names for its keys, if it has them
    bool drumKit = false;
    if (auto* ext = dynamic_cast<te::ExternalPlugin*> (inst))
    {
        drumKit = PluginKinds::of (ext->desc).group == "Drums" || looksLikeDrums (ext->desc.name);
        if (auto* pi = ext->getAudioPluginInstance())
        {
            // one question first: a synth that names no keys (nearly all of them) isn't asked about the other 127
            auto nameOf = [pi] (int n) -> juce::String
            {
                auto name = pi->getNameForMidiNoteNumber (n, 1);
                return name.has_value() && ! looksLikeNoteName (*name) ? name->trim() : juce::String();
            };
            bool any = false;
            for (int probe : { 36, 38, 42 })
                if (nameOf (probe).isNotEmpty()) { any = true; break; }
            if (any)
            {
                int named = 0;
                for (int n = 0; n < 128; ++n)
                    if ((drumNames[(size_t) n] = nameOf (n)).isNotEmpty()) ++named;
                pluginNames = named >= 4;
                if (! pluginNames) for (auto& n : drumNames) n = {};
            }
        }
    }
    if (track != nullptr && looksLikeDrums (track->getName()))
        drumKit = true;                                                // a track called Drums, Kit, Perc… (a drum library in a sampler)
    if (inst != nullptr && juce::SystemStats::getEnvironmentVariable ("OBSIDIAN_TEST_DRUMKIT", {}).isNotEmpty())
        drumKit = true;                                                // tests: any instrument counts as a drum kit
    if (! pluginNames)
        for (int n = 0; n < 128; ++n)                                  // else the General MIDI drum map (most kits follow it)
            if (auto* gm = gmDrum (n)) drumNames[(size_t) n] = gm;

    // drum mode (and the names): on by itself when it isn't pitched, unless you switched it for this track
    bool on = pluginNames || drumKit;
    if (track != nullptr && track->state.hasProperty ("obsDrumMode"))
        on = (bool) track->state.getProperty ("obsDrumMode");
    setDrumMode (on, false);
    repaint();
}

void PianoRoll::setDrumMode (bool on, bool remember)
{
    drumMode = on;
    drumBtn.setPressed (on);
    // the names column shows with drum mode: only for what isn't pitched (a piano never has it)
    if (hasDrumNames != on)
    {
        hasDrumNames = on;
        layoutKeys();
        resized();
    }
    if (remember && clip != nullptr)
        if (auto* t = clip->getTrack())
            t->state.setProperty ("obsDrumMode", on, nullptr);    // per track, kept in the project
    repaint();
}

void PianoRoll::setBig (bool b)
{
    // its own window: 22 px rows, 96 px keys, a 26 px ruler, and the velocity lane under a Velocity tab
    big = b;
    rowH = b ? 22 : 16;
    layoutKeys();
    rulerH = b ? 26 : 22;
    popBtn.iconPath = b ? Theme::Icons::popin : Theme::Icons::popout;
    popBtn.setTooltip (b ? "Put it back in the main window" : "Open in its own window");
    velTab.setVisible (b);
    layoutVelocity();
    if (clip != nullptr) needsFit = true;
}

void PianoRoll::layoutVelocity()
{
    velH = big && showVel ? juce::jmin (laneH, juce::jmax (40, getHeight() - barH - rulerH - tabsH - 120)) : 0;
    resized();
    repaint();
}

PianoRoll::~PianoRoll()
{
    hum.reset();
    releaser.stopTimer();
    stopNotes();
    if (mode == Mode::scrub && view.session.hasEdit())
        view.session.transport().setUserDragging (false);     // closed in the middle of dragging the playhead
    view.removeChangeListener (this);
    if (watched.isValid()) watched.removeListener (this);
}

void PianoRoll::setClip (te::MidiClip* c)
{
    stopNotes();
    if (mode == Mode::scrub)                      // the part changed in the middle of dragging the playhead: let it go
    {
        view.session.transport().setUserDragging (false);
        mode = Mode::none;
    }
    if (watched.isValid()) watched.removeListener (this);
    if (c != clip.get() && hum != nullptr && hum->isVisible()) closeHum();     // the take was for the other part
    clip = c;
    selected.clear();
    watched = c != nullptr ? c->state : juce::ValueTree();
    if (watched.isValid()) watched.addListener (this);
    view.pianoClip = c != nullptr ? c->itemID : te::EditItemID();
    updateDrums (true);
    needsFit = c != nullptr;
    if (needsFit && gridArea().getWidth() > 100) { fit(); needsFit = false; }
    repaint();
}

void PianoRoll::fit()
{
    // the design: from the bar the part starts in, at least 4 bars (8 in its own window), the whole part in view
    auto g = gridArea();
    const double cs = contentStart();
    const double first = view.barStart (clip->getStartBeat().inBeats() + 1e-6);
    double end = first;
    for (int n = 0; n < 64 && (n < (big ? 8 : 4) || end < clip->getEndBeat().inBeats() - 1e-6); ++n)
        end += view.barLength (end + 1e-6);
    zoom = juce::jlimit (8.0, 600.0, g.getWidth() / juce::jmax (1.0, end - first));
    scroll = first - cs;
    auto range = clip->getSequence().getNoteNumberRange();
    const int rows = juce::jmax (1, g.getHeight() / rowH);
    auto centre = clip->getSequence().getNumNotes() > 0 ? (range.getStart() + range.getEnd()) / 2 : 54;
    topNote = juce::jlimit (juce::jlimit (0, 127, rows - 1), 127, centre + rows / 2);
}

double PianoRoll::contentStart() const
{
    return clip != nullptr ? clip->getContentStartBeat().inBeats() : 0.0;
}

juce::Rectangle<int> PianoRoll::gridArea() const
{
    return getLocalBounds().withTrimmedTop (barH + rulerH).withTrimmedLeft (keyW).withTrimmedBottom (velH + bottomH());
}

juce::Rectangle<int> PianoRoll::velRow() const
{
    return getLocalBounds().withTrimmedBottom (bottomH()).removeFromBottom (velH);
}

juce::Rectangle<int> PianoRoll::velArea() const
{
    // 8 px from the top of the velocity lane, 4 from the bottom
    return velRow().withTrimmedLeft (keyW).withTrimmedTop (1 + 8).withTrimmedBottom (4);
}

PianoRoll::FastSelection::FastSelection (const PianoRoll& r) : roll (r)
{
    if (r.fastSel != nullptr || r.clip == nullptr || r.selected.size() < 16)
        return;                                       // already worked out, or so few that searching is just as quick
    // notes are matched by pitch and start first, then by identity
    auto spot = [] (const juce::ValueTree& v)
    {
        return std::hash<double>() ((double) v.getProperty (te::IDs::b)) ^ ((size_t) (int) v.getProperty (te::IDs::p) * (size_t) 0x9e3779b97f4a7c15ull);
    };
    std::unordered_multimap<size_t, int> bySpot;
    bySpot.reserve ((size_t) r.selected.size());
    for (int i = 0; i < r.selected.size(); ++i)
        bySpot.emplace (spot (r.selected.getReference (i)), i);
    for (auto* n : r.clip->getSequence().getNotes())
    {
        auto range = bySpot.equal_range (spot (n->state));
        for (auto it = range.first; it != range.second; ++it)
            if (r.selected.getReference (it->second) == n->state) { notes.insert (n); break; }
    }
    r.fastSel = &notes;
    active = true;
}

PianoRoll::FastSelection::~FastSelection()
{
    if (active) roll.fastSel = nullptr;
}

te::MidiNote* PianoRoll::find (const juce::ValueTree& s) const
{
    if (clip != nullptr)
        for (auto* n : clip->getSequence().getNotes())
            if (n->state == s) return n;
    return nullptr;
}

juce::Array<te::MidiNote*> PianoRoll::selectedNotes() const
{
    juce::Array<te::MidiNote*> list;
    FastSelection fast (*this);
    if (clip != nullptr)
        for (auto* n : clip->getSequence().getNotes())
            if (isSel (*n)) list.add (n);
    return list;
}

juce::Rectangle<int> PianoRoll::noteRect (te::MidiNote& n) const
{
    double s = n.getStartBeat().inBeats(), l = n.getLengthBeats().inBeats();
    int p = n.getNoteNumber();
    if (isSel (n) && mode == Mode::move)   { s += dBeat; p += dPitch; }
    if (isSel (n) && mode == Mode::resize) { l = juce::jmax (step() * 0.25, l + dLen); }
    auto x0 = beatToX (s), x1 = beatToX (s + l);
    if (drumMode)
    {
        const int half = juce::jmax (3, rowH / 2);                    // a diamond around the hit
        return { x0 - half, noteToY (p) + 1, half * 2, rowH - 2 };
    }
    return { x0, noteToY (p) + 1, juce::jmax (3, x1 - x0 - 1), rowH - 2 };
}

te::MidiNote* PianoRoll::noteAt (juce::Point<int> p, bool& onEdge) const
{
    onEdge = false;
    if (clip == nullptr) return nullptr;
    FastSelection fast (*this);
    auto& notes = clip->getSequence().getNotes();
    for (int i = notes.size(); --i >= 0;)
    {
        auto r = noteRect (*notes[i]);
        if (r.expanded (0, 1).contains (p))
        {
            onEdge = ! drumMode && p.x >= r.getRight() - juce::jmin (6, r.getWidth() / 3);
            return notes[i];
        }
    }
    return nullptr;
}

void PianoRoll::play (int note, int vel, bool hold)
{
    if (! hear || clip == nullptr || note < 0 || note == lastHeard) return;
    lastHeard = note;
    if (auto* t = dynamic_cast<te::AudioTrack*> (clip->getTrack()))
    {
        // the note goes to the track's instrument (forced: the engine only plays these when told to);
        // the one before it stops first, so dragging plays one note at a time
        if (soundingTrack != nullptr && soundingTrack.get() != t) soundingTrack->turnOffGuideNotes();
        t->playGuideNote (note, te::MidiChannel (1), juce::jlimit (1, 127, vel), true, true, false);
        soundingTrack = t;
        if (hold) releaser.stopTimer();
        else      releaser.startTimer (350);       // a key press: long enough to hear the instrument
    }
}

void PianoRoll::stopNotes()
{
    if (soundingTrack != nullptr)
        soundingTrack->turnOffGuideNotes();
    soundingTrack = nullptr;
    lastHeard = -1;
}

void PianoRoll::resized()
{
    if (needsFit && clip != nullptr && gridArea().getWidth() > 100) { fit(); needsFit = false; }

    // the toolbar (.cbar): [tools] [snap grid] hear | Note length [..] Quantize ... [pop out]
    auto r = getLocalBounds().removeFromTop (barH - 1).reduced (8, 0);
    const int cy = r.getCentreY();
    int x = r.getX();
    toolGrp = { x, cy - 14, 2 + 3 * 28 + 2 * 2 + 2, 28 };
    x += 2;
    for (auto& t : tools) { t.setBounds (x, cy - 12, 28, 24); x += 30; }
    x += 8;
    const int gw = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), "1/32 T") + 4 + 16;
    snapGrp = { x, cy - 14, 2 + 28 + 2 + gw + 2, 28 };
    x += 2;
    snapBtn.setBounds (x, cy - 12, 28, 24);  x += 30;
    gridBox.setBounds (x, cy - 12, gw, 24);  x += gw + 2 + 8;
    hearBtn.setBounds (x, cy - 15, 30, 30);  x += 30 + 8;
    sepX = x;                                x += 1 + 8;
    const int lw = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), "Note length");
    lenLabel = { x, cy - 10, lw, 20 };       x += lw + 6;
    const int fw = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), "Grid") + 16 + 22;
    lenBox.setBounds (x, cy - 13, fw, 26);   x += fw + 8;
    const int qw = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), "Quantize") + 22;
    quantizeBtn.setBounds (x, cy - 13, qw, 26);     x += qw + 8;
    const int nw = juce::GlyphArrangement::getStringWidthInt (Theme::font (12.0f), namesBtn.text) + 22;
    namesBtn.setBounds (x, cy - 13, nw, 26);  x += nw + 8;
    drumBtn.setBounds (x, cy - 15, 30, 30);  x += 30 + 8;
    humBtn.setBounds (x, cy - 13, HumButton::widthFor(), 26);
    popBtn.setBounds (r.getRight() - 28, cy - 13, 28, 26);
    if (big)
        velTab.setBounds (r.getRight() - 28 - 6 - 32, cy - 15, 32, 30);        // next to the window button
    // which track's part this is: between the drum button and the buttons on the right
    const int right = big ? velTab.getX() - 12 : popBtn.getX() - 12;
    titleArea = juce::Rectangle<int> (humBtn.getRight() + 14, cy - 11, juce::jmax (0, right - humBtn.getRight() - 14), 22);
    layoutHum();
    if (big && showVel && velH != juce::jmin (laneH, juce::jmax (40, getHeight() - barH - rulerH - tabsH - 120)))
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<PianoRoll> (this)] { if (safe != nullptr) safe->layoutVelocity(); });
}

//==============================================================================
// Hum to MIDI
void PianoRoll::openHum()
{
    if (clip == nullptr) return;
    if (hum == nullptr)
    {
        hum = std::make_unique<HumPanel> (view);
        addChildComponent (*hum);
        hum->onChanged = [this] { followHum(); repaint(); };
        hum->onClosed = [this] { humBtn.setOn (false); repaint(); };
        hum->onKeep = [this] (const std::vector<hum::Placed>& notes) { keepHum (notes); };
    }
    hum->open (clip->getStartBeat().inBeats(), clip->getEndBeat().inBeats(), rollGrid);
    humBtn.setOn (true);
    layoutHum();
    hum->toFront (false);
    repaint();
}

void PianoRoll::closeHum()
{
    if (hum != nullptr) hum->close();
    humBtn.setOn (false);
    repaint();
}

void PianoRoll::followHum()
{
    // keep the take in sight while you hum: the rows of its notes, and where it's at (left of the panel)
    if (hum == nullptr || ! hum->isVisible() || hum->take.empty()) return;
    const auto g = gridArea();
    const int rows = juce::jmax (1, g.getHeight() / rowH);
    int lo = 127, hi = 0;
    for (auto& n : hum->take) { lo = juce::jmin (lo, n.midi); hi = juce::jmax (hi, n.midi); }
    const int newest = hum->isRecording() ? hum->take.back().midi : (lo + hi) / 2;
    const bool allIn = hi <= topNote && lo >= topNote - rows + 1;
    if (! allIn)
    {
        // all of it if it fits, else around the newest note
        const int centre = hi - lo < rows - 1 ? (lo + hi + 1) / 2 : newest;
        if (newest > topNote || newest < topNote - rows + 1 || hi - lo < rows - 1)
            topNote = juce::jlimit (juce::jlimit (0, 127, rows - 1), 127, centre + rows / 2);
    }
    const double cs = contentStart();
    const int limit = hum->getX() - 24;           // the panel covers the right of the grid
    if (hum->isRecording() && hum->headBeat >= 0)
    {
        const int hx = beatToX (hum->headBeat - cs);
        if (hx > limit && limit - g.getX() > 80)
            scroll += (hx - (g.getX() + (limit - g.getX()) / 3)) / zoom;     // the head goes back to a third of the way
    }
    else if (const int sx = beatToX (hum->take.front().beat - cs); sx < g.getX() || sx > limit)
        scroll = juce::jmax (-4.0, hum->take.front().beat - cs - 0.5);
}

void PianoRoll::layoutHum()
{
    if (hum == nullptr) return;
    // over the top right of the grid, out of the way of the notes on the left where the take starts
    const auto g = gridArea();
    const int h = hum->preferredHeight(), w = HumPanel::panelW;
    const int x = juce::jmax (keyW + 8, g.getRight() - w - 12);
    const int y = juce::jlimit (barH + 4, juce::jmax (barH + 4, getHeight() - h - 8), g.getY() + 10);
    hum->setBounds (x, y, w, h);
}

void PianoRoll::paintHumTake (juce::Graphics& g, juce::Rectangle<int> grid, double cs)
{
    const bool live = hum->isRecording();
    // the notes: blue while they're still being heard, red like the part's notes once the take is done
    for (auto& n : hum->take)
    {
        auto r = juce::Rectangle<float> ((float) beatToX (n.beat - cs), (float) noteToY (n.midi) + 1.0f,
                                         (float) juce::jmax (4.0, n.length * zoom - 1.0), (float) rowH - 2.0f);
        if (! r.intersects (grid.toFloat())) continue;
        if (live)
        {
            g.setColour (juce::Colour (0x339fd0ff));
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (Theme::blue);
            g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
        }
        else
        {
            g.setColour (juce::Colours::black.withAlpha (0.5f));
            g.fillRoundedRectangle (r.translated (0.0f, 1.0f), 3.0f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffea5257), 0, r.getY(), Theme::rec, 0, r.getBottom(), false));
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (juce::Colours::white);
            g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
        }
        if (namesOnNotes && rowH >= 14 && r.getWidth() >= 26.0f)
        {
            g.setColour (live ? Theme::blue : juce::Colours::white.withAlpha (0.92f));
            g.setFont (Theme::font (10.0f, 600));
            g.drawText (noteName (n.midi), r.reduced (5.0f, 0.0f), juce::Justification::centredLeft, false);
        }
    }
    if (! live) return;
    // the pitch you're singing, as a line through the rows (a row's middle is the note in tune)
    g.setColour (Theme::blue.withAlpha (0.9f));
    for (auto& seg : hum->trace)
    {
        juce::Path p;
        bool first = true;
        for (auto& pt : seg)
        {
            const float x = (float) beatToX (pt.x - cs);
            const float y = (float) noteToY (0) - (pt.y - 0.5f) * (float) rowH;
            if (first) p.startNewSubPath (x, y); else p.lineTo (x, y);
            first = false;
        }
        g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    // where the take is now
    if (hum->headBeat >= 0)
    {
        const int hx = beatToX (hum->headBeat - cs);
        g.setColour (Theme::rec);
        g.fillRect (hx, grid.getY(), 1, grid.getHeight());
    }
}

void PianoRoll::quantize()
{
    if (clip == nullptr) return;
    auto list = selectedNotes();
    if (list.isEmpty()) for (auto* n : clip->getSequence().getNotes()) list.add (n);
    if (list.isEmpty()) return;
    view.session.mark ("Quantize");
    auto g = rollGrid;
    for (auto* n : list)
        n->setStartAndLength (te::BeatPosition::fromBeats (std::round (n->getStartBeat().inBeats() / g) * g), n->getLengthBeats(), um());
}

int PianoRoll::keyAt (juce::Point<int> p) const
{
    // black keys reach 60% across; past them the white key below or above wins
    int n = yToNote (p.y);
    if (isBlack (n) && p.x > namesW && p.x - namesW > pianoW() * 0.6)
    {
        const int y = noteToY (n);
        n += (p.y - y < rowH / 2) ? 1 : -1;
    }
    return juce::jlimit (0, 127, n);
}

void PianoRoll::paintKeys (juce::Graphics& g)
{
    // .kb: white keys reach halfway into the black rows next to them; black keys are 60% wide, on top
    auto grid = gridArea();
    std::set<int> lit;
    if (litKey >= 0) lit.insert (litKey);
    if (view.session.transport().isPlaying() && clip != nullptr)
    {
        auto now = view.toBeat (view.session.transport().getPosition()) - contentStart();
        auto cs = clip->getStartBeat().inBeats() - contentStart(), ce = clip->getEndBeat().inBeats() - contentStart();
        if (now >= cs && now < ce)
            for (auto* n : clip->getSequence().getNotes())
                if (n->getStartBeat().inBeats() <= now && now < n->getEndBeat().inBeats()) lit.insert (n->getNoteNumber());
    }

    g.setColour (juce::Colour (0xff0b0c0d));
    g.fillRect (0, grid.getY(), keyW, grid.getHeight());
    const int lowest = juce::jmax (0, yToNote (grid.getBottom()) - 1);
    const float ox = (float) namesW, pw = (float) pianoW();
    if (namesW > 0)
    {
        // what each key plays, level with its key: a tag per sound (a stripe in the colour of its kind: kick, snare,
        // hi-hat, toms, cymbals, other), the octave lines carried across like the grid's, the playing ones lit
        g.setColour (juce::Colour (0xff131417));
        g.fillRect (0, grid.getY(), namesW, grid.getHeight());
        const float fontH = juce::jlimit (9.0f, big ? 12.5f : 11.5f, rowH * 0.62f);
        g.setFont (Theme::font (fontH, 500));
        for (int n = juce::jmin (127, topNote + 1); n >= lowest; --n)
        {
            const auto row = juce::Rectangle<int> (0, noteToY (n), namesW - 1, rowH);
            const auto& name = drumNames[(size_t) n];
            const bool on = lit.count (n) > 0;
            if (isBlack (n))
            {
                g.setColour (juce::Colour (0xff101114));                       // the black keys' rows a shade darker, as in the grid
                g.fillRect (row);
            }
            g.setColour (n % 12 == 0 ? juce::Colour (0xff2c2f34) : juce::Colour (0xff1b1d20));
            g.fillRect (row.getX(), row.getBottom() - 1, row.getWidth(), 1);   // (under each C: the octave line)
            if (name.isEmpty() || rowH < 7)
                continue;
            auto tag = row.toFloat().reduced (4.0f, rowH >= 14 ? 2.0f : 1.0f).withTrimmedBottom (1.0f);
            g.setColour (on ? juce::Colour (0xff6b2328) : juce::Colour (0xff23262a));
            g.fillRoundedRectangle (tag, 3.0f);
            g.setColour (on ? juce::Colour (0xffe5484d) : juce::Colour (0xff2e3136));
            g.drawRoundedRectangle (tag.reduced (0.5f), 3.0f, 1.0f);
            g.setColour (drumFamily (name).withAlpha (on ? 1.0f : 0.9f));
            g.fillRoundedRectangle (tag.withWidth (3.0f).reduced (0.0f, 1.0f), 1.5f);
            if (rowH >= 9)
            {
                g.setColour (on ? juce::Colours::white : juce::Colour (0xffd4d7db));
                g.drawText (name, tag.withTrimmedLeft (10.0f).withTrimmedRight (5.0f), juce::Justification::centredLeft, true);
            }
        }
        g.setColour (juce::Colour (0xff08090a));
        g.fillRect (namesW - 1, grid.getY(), 1, grid.getHeight());
    }
    // Every key is one row of the grid and level with it, at any row height: the lines between the keys are the
    // grid's own lines carried across. (White keys used to reach half-way into the black keys' rows, as on a real
    // piano, so their edges fell in the middle of the grid's rows.)
    const float blackW = std::floor (pw * 0.62f);
    for (int n = juce::jmin (127, topNote + 1); n >= lowest; --n)
    {
        const auto row = juce::Rectangle<float> (ox, (float) noteToY (n), pw, (float) rowH);
        const bool on = lit.count (n) > 0, black = isBlack (n);
        // the white of the row: a white key's own; beside a black key a shade darker, like the grid's rows
        juce::ColourGradient grad (juce::Colour (0xffb9bcc0), row.getX(), 0, juce::Colour (0xffcfd2d5), row.getRight(), 0, false);
        if (on && ! black) { grad = juce::ColourGradient (juce::Colour (0xffb8333a), row.getX(), 0, juce::Colour (0xffdf4247), row.getRight(), 0, false);
                             grad.addColour (0.22, Theme::rec); grad.addColour (0.70, juce::Colour (0xffea5459)); }
        else if (black)    { grad.addColour (0.16, juce::Colour (0xffc4c7cb)); grad.addColour (0.62, juce::Colour (0xffd3d6d9)); grad.addColour (0.93, juce::Colour (0xffcbced2)); }
        else               { grad.addColour (0.16, juce::Colour (0xffe4e6e8)); grad.addColour (0.62, juce::Colour (0xfff6f7f8)); grad.addColour (0.93, juce::Colour (0xffeceef0)); }
        g.setGradientFill (grad);
        g.fillRect (row);
        g.setColour (n % 12 == 0 ? juce::Colour (0xff5d6066) : juce::Colour (0xff8b8e93));     // (under each C: the octave line, stronger)
        g.fillRect (row.withTop (row.getBottom() - 1.0f));
        if (black)
        {
            const auto r = row.withWidth (blackW).withTrimmedBottom (1.0f);
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.fillRect (r.getRight(), r.getY(), 1.0f, r.getHeight());                          // its shadow on the white
            juce::ColourGradient dark (on ? juce::Colour (0xff7e1a1f) : juce::Colour (0xff0b0c0d), r.getX(), 0, on ? juce::Colour (0xffa82a2f) : juce::Colour (0xff1a1b1d), r.getRight(), 0, false);
            if (on)  { dark.addColour (0.55, juce::Colour (0xffc9353a)); dark.addColour (0.88, Theme::rec); }
            else     { dark.addColour (0.52, juce::Colour (0xff232528)); dark.addColour (0.86, juce::Colour (0xff3a3d42)); }
            juce::Path shape;
            const float rad = juce::jmin (3.0f, r.getHeight() * 0.25f);
            shape.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), rad, rad, false, true, false, true);
            g.setGradientFill (dark);
            g.fillPath (shape);
            g.setColour (juce::Colours::white.withAlpha (0.07f));
            g.fillRect (r.withHeight (1.0f).withTrimmedRight (3.0f));
            if (rowH >= 10 && namesOnKeys)
            {
                g.setColour (on ? juce::Colours::white : juce::Colour (0xff9a9da3));
                g.setFont (Theme::font (big ? 10.0f : 8.5f, 600));
                g.drawText (noteName (n), r.withTrimmedRight (5.0f), juce::Justification::centredRight, false);
            }
        }
        else if (rowH >= 10 && (namesOnKeys || n % 12 == 0))     // its name (C3 = middle C) at the right; with names off, the Cs stay
        {
            g.setColour (on ? juce::Colour (0xffffe1e2) : n % 12 == 0 ? juce::Colour (0xff3d4045) : juce::Colour (0xff7d8086));
            g.setFont (Theme::font (big ? 10.5f : 9.0f, n % 12 == 0 ? 700 : 600));
            g.drawText (noteName (n), row.withTrimmedRight (6.0f), juce::Justification::centredRight, false);
        }
    }
    if (namesW > 0)
    {
        // the names column casts a soft shadow onto the keys: the keys sit a step lower
        juce::ColourGradient shade (juce::Colours::black.withAlpha (0.32f), (float) namesW, 0.0f, juce::Colours::transparentBlack, (float) namesW + 7.0f, 0.0f, false);
        g.setGradientFill (shade);
        g.fillRect (namesW, grid.getY(), 7, grid.getHeight());
    }
    // the keys' edge and their shadow on the grid
    g.setColour (juce::Colour (0xff0b0c0d));
    g.fillRect (keyW - 1, grid.getY(), 1, grid.getHeight());
    for (int i = 0; i < 6; ++i)
    {
        g.setColour (juce::Colours::black.withAlpha (0.35f * (1.0f - i / 6.0f) * 0.5f));
        g.fillRect (keyW + i, grid.getY(), 1, grid.getHeight());
    }
}

void PianoRoll::paint (juce::Graphics& g)
{
    if (clip != nullptr && ! drumCheckQueued)
        if (auto* t = dynamic_cast<te::AudioTrack*> (clip->getTrack()))
            if (auto* inst = view.session.instrumentOf (*t); (inst != nullptr ? inst->itemID : te::EditItemID()) != drumsFor
                                                                              || t->getName() != drumsTrackName)
            {
                drumCheckQueued = true;            // once: not a new message for every repaint until it's done
                juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<PianoRoll> (this)] { if (safe != nullptr) safe->updateDrums(); });
            }
    g.fillAll (Theme::panel);

    // toolbar (.cbar)
    g.setColour (juce::Colour (0xff2a2b2e));
    g.fillRect (0, 0, getWidth(), barH);
    g.setColour (Theme::edge);
    g.fillRect (0, barH - 1, getWidth(), 1);
    paintGroup (g, toolGrp, 6.0f);
    paintGroup (g, snapGrp, 6.0f);
    paintSep (g, { sepX, 0, 1, barH });
    g.setColour (Theme::dim);
    g.setFont (Theme::font (12.0f));
    g.drawText ("Note length", lenLabel, juce::Justification::centredLeft, false);
    if (clip != nullptr && titleArea.getWidth() > 40)
        if (auto* t = clip->getTrack())
        {
            // the track it's for: its colour, its name, and the part's name when that's different
            auto r = titleArea;
            const auto c = Theme::hasColour (*t) ? t->getColour() : juce::Colour (0xff8a8e94);
            g.setColour (c);
            g.fillRoundedRectangle (r.removeFromLeft (10).withSizeKeepingCentre (10, 10).toFloat(), 3.0f);
            r.removeFromLeft (7);
            g.setColour (Theme::white);
            g.setFont (Theme::font (12.5f, 700));
            const auto name = t->getName();
            const int nw = juce::jmin (r.getWidth(), juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), name) + 2);
            g.drawText (name, r.removeFromLeft (nw), juce::Justification::centredLeft, true);
            if (clip->getName().isNotEmpty() && clip->getName() != name && r.getWidth() > 30)
            {
                g.setColour (Theme::dim);
                g.setFont (Theme::font (12.0f));
                g.drawText (juce::String::fromUTF8 ("  \xc2\xb7  ") + clip->getName(), r, juce::Justification::centredLeft, true);
            }
        }

    // nothing open: the same grid and keys, empty (no text)
    auto grid = gridArea();
    const double cs = contentStart();

    // ---- lanes (.rlanes): white-key rows #26272a, black-key rows #202123, a brighter line under each C
    g.saveState();
    g.reduceClipRegion (grid);
    for (int n = topNote; noteToY (n) < grid.getBottom() && n >= 0; --n)
    {
        auto y = noteToY (n);
        g.setColour (isBlack (n) ? juce::Colour (0xff202123) : juce::Colour (0xff26272a));
        g.fillRect (grid.getX(), y, grid.getWidth(), rowH);
        g.setColour (n % 12 == 0 ? juce::Colour (0xff46494e) : juce::Colour (0xff2a2c2f));
        g.fillRect (grid.getX(), y + rowH - 1, grid.getWidth(), 1);
    }

    // ---- grid lines (.vl): bars #5b5f65, beats #393c41, the grid #2e3034 (sixteenths when snap is off)
    const double first = xToBeat (grid.getX()), last = xToBeat (grid.getRight());
    const double sub = rollSnap ? step() : 0.25;
    if (sub * zoom >= 3.0)
        for (double b = std::floor (first / sub) * sub; b <= last; b += sub)
        {
            g.setColour (juce::Colour (0xff2e3034));
            g.fillRect (beatToX (b), grid.getY(), 1, grid.getHeight());
        }
    for (double b = std::floor (first); b <= last; b += 1.0)
    {
        auto editBeat = cs + b;
        const bool bar = std::abs (editBeat - view.barStart (editBeat + 1e-6)) < 1e-6;
        g.setColour (bar ? juce::Colour (0xff5b5f65) : juce::Colour (0xff393c41));
        g.fillRect (beatToX (b), grid.getY(), 1, grid.getHeight());
    }

    // outside the part (.rout)
    if (clip != nullptr)
    {
        auto cStart = clip->getStartBeat().inBeats() - cs, cEnd = clip->getEndBeat().inBeats() - cs;
        g.setColour (juce::Colour (0x8008090a));
        g.fillRect (juce::Rectangle<int>::leftTopRightBottom (grid.getX(), grid.getY(), juce::jlimit (grid.getX(), grid.getRight(), beatToX (cStart)), grid.getBottom()));
        g.fillRect (juce::Rectangle<int>::leftTopRightBottom (juce::jlimit (grid.getX(), grid.getRight(), beatToX (cEnd)), grid.getY(), grid.getRight(), grid.getBottom()));
    }

    // ---- notes (.note): red, a lighter top, a dark red edge; selected: white edge; softer when quieter
    FastSelection fast (*this);
    static const juce::Array<te::MidiNote*> none;
    for (auto* n : clip != nullptr ? clip->getSequence().getNotes() : none)
    {
        auto r = noteRect (*n).toFloat();
        if (! r.intersects (grid.toFloat())) continue;
        const bool sel = isSel (*n);
        const float op = 0.4f + 0.6f * n->getVelocity() / 127.0f;
        if (drumMode)
        {
            // .dnote: a diamond on the hit, like the Obsidian gem turned on its point
            juce::Path d;
            const auto c = r.getCentre();
            const float hw = r.getWidth() * 0.5f, hh = r.getHeight() * 0.5f + 0.5f;
            d.startNewSubPath (c.x, c.y - hh);
            d.lineTo (c.x + hw, c.y);
            d.lineTo (c.x, c.y + hh);
            d.lineTo (c.x - hw, c.y);
            d.closeSubPath();
            g.setColour (juce::Colours::black.withAlpha (0.5f * op));
            g.fillPath (d, juce::AffineTransform::translation (0.0f, 1.0f));
            juce::ColourGradient grad (sel ? juce::Colour (0xfff2666a) : juce::Colour (0xffea5257), 0, r.getY(),
                                       sel ? juce::Colour (0xffe8494e) : Theme::rec, 0, r.getBottom(), false);
            grad.multiplyOpacity (op);
            g.setGradientFill (grad);
            g.fillPath (d);
            g.setColour ((sel ? juce::Colours::white : juce::Colour (0xff8f2226)).withMultipliedAlpha (op));
            g.strokePath (d, juce::PathStrokeType (1.0f));
            continue;
        }
        g.setColour (juce::Colours::black.withAlpha (0.5f * op));
        g.fillRoundedRectangle (r.translated (0.0f, 1.0f), 3.0f);
        juce::ColourGradient grad (sel ? juce::Colour (0xfff2666a) : juce::Colour (0xffea5257), 0, r.getY(),
                                   sel ? juce::Colour (0xffe8494e) : Theme::rec, 0, r.getBottom(), false);
        grad.multiplyOpacity (op);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (juce::Colours::white.withAlpha (0.25f * op));
        g.fillRect (r.reduced (2.0f, 0.0f).withY (r.getY() + 1.0f).withHeight (1.0f));
        g.setColour ((sel ? juce::Colours::white : juce::Colour (0xff8f2226)).withMultipliedAlpha (op));
        g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
        if (namesOnNotes && rowH >= 14 && r.getWidth() >= 26.0f)
        {
            g.setColour (juce::Colours::white.withAlpha (0.92f));
            g.setFont (Theme::font (10.0f, 600));
            g.drawText (noteName (n->getNoteNumber() + (sel && mode == Mode::move ? dPitch : 0)), r.reduced (5.0f, 0.0f), juce::Justification::centredLeft, false);
        }
    }
    if (hum != nullptr && hum->isVisible())
        paintHumTake (g, grid, cs);
    if (mode == Mode::box || mode == Mode::erase)
    {
        // .band
        g.setColour (juce::Colour (0x1f9fd0ff));
        g.fillRect (band);
        g.setColour (Theme::blue);
        g.drawRect (band, 1);
    }
    g.restoreState();

    // ---- ruler (.rruler): bar numbers, a line at each bar
    auto ruler = juce::Rectangle<int> (grid.getX(), barH, grid.getWidth(), rulerH);
    g.setColour (Theme::ruler);
    g.fillRect (ruler.withX (0).withWidth (getWidth()));
    g.setColour (Theme::rulerLine);
    g.fillRect (0, ruler.getBottom() - 1, getWidth(), 1);
    g.saveState();
    g.reduceClipRegion (ruler.withTrimmedBottom (1));
    int lastLabel = -100000;
    for (double b = std::floor (first); b <= last; b += 1.0)
    {
        auto editBeat = cs + b;
        if (std::abs (editBeat - view.barStart (editBeat + 1e-6)) > 1e-6) continue;
        const int x = beatToX (b);
        g.setColour (juce::Colour (0xff8d9197));
        g.fillRect (x, ruler.getY(), 1, ruler.getHeight() - 1);
        if (x - lastLabel >= 30)
        {
            auto barNo = view.tempo().toBarsAndBeats (view.toTime (editBeat)).bars + 1;
            g.setColour (Theme::white);
            g.setFont (Theme::font (11.0f, 700));
            g.drawText (juce::String (barNo), x + 6, ruler.getY(), 60, ruler.getHeight() - 1, juce::Justification::centredLeft, false);
            lastLabel = x;
        }
    }
    g.restoreState();

    // the keys, and the empty corner above them (.rcap)
    g.saveState();
    g.reduceClipRegion (juce::Rectangle<int> (0, grid.getY(), keyW + 6, grid.getHeight()));
    paintKeys (g);
    g.restoreState();
    g.setColour (Theme::ruler);
    g.fillRect (0, barH, keyW, rulerH - 1);
    g.setColour (juce::Colour (0xff0b0c0d));
    g.fillRect (keyW - 1, barH, 1, rulerH - 1);

    // playhead (.rhead)
    auto hx = beatToX (view.toBeat (view.session.transport().getPosition()) - cs);
    if (hx >= grid.getX() && hx < grid.getRight())
    {
        g.setColour (Theme::white);
        g.fillRect (hx, grid.getY() - rulerH, 1, grid.getHeight() + rulerH);
    }

    // the tab bar along the bottom of its own window (none now)
    if (big && tabsH > 0)
    {
        auto tabs = getLocalBounds().removeFromBottom (tabsH);
        g.setColour (Theme::bar);
        g.fillRect (tabs);
        g.setColour (Theme::edge);
        g.fillRect (tabs.removeFromTop (1));
    }
    if (velH <= 0)
        return;

    // ---- the velocity lane: "VELOCITY", quarter lines, a red stalk with a cap per note
    auto row = velRow();
    g.setColour (juce::Colour (0xff1d1e21));
    g.fillRect (row);
    g.setColour (Theme::edge);
    g.fillRect (row.removeFromTop (1));
    auto cap = row.removeFromLeft (keyW);
    g.setColour (juce::Colour (0xff0b0c0d));
    g.fillRect (cap.removeFromRight (1));
    g.setColour (Theme::mute);
    g.setFont (Theme::font (9.5f, 700).withExtraKerningFactor (0.05f));
    g.drawText ("VELOCITY", cap.reduced (8, 6), juce::Justification::topLeft, false);
    auto va = velArea();
    for (int q = 1; q <= 4; ++q)
    {
        g.setColour (juce::Colour (0xff2a2c2f));
        g.fillRect (va.getX(), va.getBottom() - (int) std::round (va.getHeight() * q / 4.0), va.getWidth(), 1);
    }
    g.saveState();
    g.reduceClipRegion (va.withTop (va.getY() - 3));
    if (clip != nullptr)
    for (auto* n : clip->getSequence().getNotes())
    {
        auto x = (float) (drumMode ? noteRect (*n).getCentreX() : noteRect (*n).getX());
        auto h = (float) va.getHeight() * n->getVelocity() / 127.0f;
        g.setColour (isSel (*n) ? juce::Colour (0xffff9497) : Theme::rec);
        g.fillRoundedRectangle (juce::Rectangle<float> (x - 1.0f, va.getBottom() - h, 3.0f, h), 1.0f);
        g.fillRoundedRectangle (juce::Rectangle<float> (x - 3.0f, va.getBottom() - h - 2.0f, 7.0f, 3.0f), 1.5f);
    }
    g.restoreState();
}

void PianoRoll::mouseMove (const juce::MouseEvent& e)
{
    bool edge = false;
    auto* n = gridArea().contains (e.getPosition()) ? noteAt (e.getPosition(), edge) : nullptr;
    using MC = juce::MouseCursor;
    if (inRuler (e.getPosition()))             setMouseCursor (MC::NormalCursor);       // the ruler moves the playhead, whatever the tool
    else if (velH > 0 && std::abs (e.y - velRow().getY()) <= 3) setMouseCursor (MC::UpDownResizeCursor);
    else if (velH > 0 && velArea().contains (e.getPosition()))  setMouseCursor (MC::UpDownResizeCursor);
    else if (tool == Tool::draw)               setMouseCursor (n != nullptr && edge ? MC::LeftRightResizeCursor : MC::CrosshairCursor);
    else if (tool == Tool::erase)              setMouseCursor (MC::PointingHandCursor);
    else                                       setMouseCursor (n == nullptr ? MC::NormalCursor : edge ? MC::LeftRightResizeCursor : MC::DraggingHandCursor);
}

void PianoRoll::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    mode = Mode::none;
    dragged = false;
    dBeat = dLen = 0; dPitch = 0;
    lastHeard = -1;
    if (clip == nullptr) return;
    downPos = e.getPosition();
    downBeat = xToBeat (e.x);
    auto& seq = clip->getSequence();

    if (inRuler (downPos) && ! e.mods.isPopupMenu())                             // the ruler: drag the playhead, with any tool
    {
        mode = Mode::scrub;
        view.session.transport().setUserDragging (true);
        seekTo (e.x);
        return;
    }
    if (velH > 0 && std::abs (e.y - velRow().getY()) <= 3)                       // the velocity lane's top edge: its height
    {
        mode = Mode::laneSize;
        return;
    }
    if (velH > 0 && velRow().withTrimmedLeft (keyW).contains (downPos))
    {
        view.session.mark ("Velocity");
        mode = Mode::velocity;
        mouseDrag (e);
        return;
    }
    if (e.x < keyW && e.y >= gridArea().getY() && e.y < gridArea().getBottom())   // click a key to hear it (louder further right)
    {
        mode = Mode::keys;
        litKey = keyAt (e.getPosition());
        play (litKey, velocityAtKey (e.x));
        repaint (0, gridArea().getY(), keyW, gridArea().getHeight());
        return;
    }
    if (! gridArea().contains (downPos)) return;

    bool edge = false;
    auto* n = noteAt (downPos, edge);

    if (tool == Tool::erase || e.mods.isPopupMenu())
    {
        view.session.mark ("Delete notes");
        mode = Mode::erase;
        band = { downPos, downPos };
        if (n != nullptr) { selected.removeFirstMatchingValue (n->state); seq.removeNote (*n, um()); }
        return;
    }

    if (n != nullptr && tool == Tool::draw && drumMode)
    {
        // drum mode: the pencil toggles hits, like a drumstick
        view.session.mark ("Delete notes");
        selected.removeFirstMatchingValue (n->state);
        seq.removeNote (*n, um());
        return;
    }
    if (n == nullptr && tool == Tool::draw)
    {
        view.session.mark ("Add note");
        auto start = juce::jmax (0.0, rollSnap ? std::floor (downBeat / step()) * step() : downBeat);
        auto pitch = juce::jlimit (0, 127, yToNote (e.y));
        if (auto* added = seq.addNote (pitch, te::BeatPosition::fromBeats (start), te::BeatDuration::fromBeats (newNoteLength()), 100, 0, um()))
        {
            selected = { added->state };
            grabbed = added->state;
            grabStart = start; grabLen = newNoteLength(); grabPitch = pitch;
            mode = drumMode ? Mode::none : Mode::resize;                  // (a drum hit has no length to drag)
            play (pitch);
        }
        return;
    }

    if (n == nullptr)
    {
        mode = Mode::box;
        band = { downPos, downPos };
        if (! e.mods.isShiftDown()) selected.clear();
        repaint();
        return;
    }

    if (! isSel (*n))
    {
        if (! e.mods.isShiftDown()) selected.clear();
        selected.add (n->state);
    }
    else if (e.mods.isShiftDown())
    {
        selected.removeFirstMatchingValue (n->state);
        repaint();
        return;
    }
    grabbed = n->state;
    grabStart = n->getStartBeat().inBeats();
    grabLen = n->getLengthBeats().inBeats();
    grabPitch = n->getNoteNumber();
    mode = edge ? Mode::resize : Mode::move;
    if (mode == Mode::move && e.mods.isAltDown())          // Alt-drag copies
    {
        view.session.mark ("Copy notes");
        juce::Array<juce::ValueTree> copies;
        for (auto* s : selectedNotes())
            if (auto* c = seq.addNote (s->getNoteNumber(), s->getStartBeat(), s->getLengthBeats(), s->getVelocity(), 0, um()))
                copies.add (c->state);
        juce::ignoreUnused (copies);     // the originals move; the copies stay behind
    }
    else
        view.session.mark (mode == Mode::move ? "Move notes" : "Resize notes");
    play (grabPitch, n->getVelocity());
    repaint();
}

void PianoRoll::mouseDrag (const juce::MouseEvent& e)
{
    if (mode == Mode::laneSize)
    {
        laneH = juce::jlimit (60, juce::jmax (60, getHeight() - barH - rulerH - tabsH - 120), velRow().getBottom() - e.y);
        layoutVelocity();
        return;
    }
    if (clip == nullptr) return;
    if (mode == Mode::scrub)
    {
        seekTo (e.x);
        return;
    }
    if (mode == Mode::keys)
    {
        // run along the keys: each one sounds as you reach it
        auto g = gridArea();
        auto k = keyAt ({ juce::jlimit (0, keyW - 1, e.x), juce::jlimit (g.getY(), g.getBottom() - 1, e.y) });
        if (k != litKey)
        {
            litKey = k;
            play (k, velocityAtKey (e.x));
            repaint (0, g.getY(), keyW, g.getHeight());
        }
        return;
    }
    if (mode == Mode::velocity)
    {
        auto va = velArea();
        auto vel = juce::jlimit (1, 127, (int) std::round ((va.getBottom() - e.y) / (double) va.getHeight() * 127.0));
        // with notes selected, only those change; otherwise the notes under the mouse
        auto list = selectedNotes();
        if (list.isEmpty())
            for (auto* n : clip->getSequence().getNotes())
            {
                auto r = noteRect (*n);
                if (e.x >= r.getX() - 2 && e.x <= r.getX() + juce::jmax (8, r.getWidth())) list.add (n);
            }
        for (auto* n : list) n->setVelocity (vel, um());
        return;
    }
    if (! dragged && e.getDistanceFromDragStart() < 4) return;
    dragged = true;
    auto beat = xToBeat (e.x);

    switch (mode)
    {
        case Mode::move:
        {
            dBeat = snap (grabStart + (beat - downBeat)) - grabStart;
            auto minStart = 1e9;
            int lowest = grabPitch, highest = grabPitch;
            for (auto* n : selectedNotes())
            {
                minStart = juce::jmin (minStart, n->getStartBeat().inBeats());
                lowest = juce::jmin (lowest, n->getNoteNumber());
                highest = juce::jmax (highest, n->getNoteNumber());
            }
            if (minStart + dBeat < 0) dBeat = -minStart;
            // the notes move together and stop together at the lowest and highest key (a chord keeps its shape)
            dPitch = juce::jlimit (-lowest, 127 - highest, yToNote (e.y) - yToNote (downPos.y));
            play (grabPitch + dPitch);
            break;
        }
        case Mode::resize:
        {
            auto end = rollSnap ? std::max (grabStart + step(), snap (beat)) : juce::jmax (grabStart + 1.0 / 64.0, beat);
            dLen = end - (grabStart + grabLen);
            break;
        }
        case Mode::box:
        {
            band = juce::Rectangle<int> (downPos, e.getPosition());
            juce::Array<juce::ValueTree> sel;
            for (auto* n : clip->getSequence().getNotes())
                if (noteRect (*n).intersects (band)) sel.add (n->state);
            selected = sel;
            break;
        }
        case Mode::erase:
        {
            band = juce::Rectangle<int> (downPos, e.getPosition());
            juce::Array<te::MidiNote*> gone;
            for (auto* n : clip->getSequence().getNotes())
                if (noteRect (*n).intersects (band)) gone.add (n);
            for (auto* n : gone) clip->getSequence().removeNote (*n, um());
            break;
        }
        default: break;
    }
    repaint();
}

void PianoRoll::seekTo (int x)
{
    if (clip == nullptr) return;
    view.session.setPlayhead (view.clampedTime (contentStart() + juce::jmax (0.0, xToBeat (x))));
}

void PianoRoll::mouseUp (const juce::MouseEvent&)
{
    if (mode == Mode::scrub)
    {
        view.session.transport().setUserDragging (false);
        mode = Mode::none;
        return;
    }
    stopNotes();                                  // the note you were holding stops with the mouse
    if (mode == Mode::laneSize)
        view.session.settings.setValue ("rollVelocityHeight", laneH);
    if (litKey >= 0) { litKey = -1; repaint (0, gridArea().getY(), keyW, gridArea().getHeight()); }
    if (clip != nullptr && dragged)
    {
        if (mode == Mode::move && (dBeat != 0.0 || dPitch != 0))
            for (auto* n : selectedNotes())
            {
                n->setStartAndLength (te::BeatPosition::fromBeats (n->getStartBeat().inBeats() + dBeat), n->getLengthBeats(), um());
                n->setNoteNumber (juce::jlimit (0, 127, n->getNoteNumber() + dPitch), um());
            }
        if (mode == Mode::resize && dLen != 0.0)
            for (auto* n : selectedNotes())
            {
                auto len = juce::jmax (1.0 / 64.0, n->getLengthBeats().inBeats() + dLen);
                n->setStartAndLength (n->getStartBeat(), te::BeatDuration::fromBeats (len), um());
                if (n->state == grabbed) lastLen = len;
            }
    }
    else if (clip != nullptr && mode == Mode::resize && ! dragged)
    {
        if (auto* n = find (grabbed)) lastLen = n->getLengthBeats().inBeats();
    }
    if (mode == Mode::move && ! dragged && clip != nullptr)
        if (auto* n = find (grabbed)) lastLen = n->getLengthBeats().inBeats();
    mode = Mode::none;
    dBeat = dLen = 0; dPitch = 0;
    band = {};
    lastHeard = -1;
    repaint();
}

void PianoRoll::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (clip == nullptr || tool != Tool::select || ! gridArea().contains (e.getPosition())) return;
    bool edge = false;
    auto& seq = clip->getSequence();
    if (auto* n = noteAt (e.getPosition(), edge))           // double-click a note: remove it
    {
        view.session.mark ("Delete note");
        selected.removeFirstMatchingValue (n->state);
        seq.removeNote (*n, um());
        return;
    }
    view.session.mark ("Add note");
    auto start = juce::jmax (0.0, std::floor (xToBeat (e.x) / step()) * step());      // notes never start before the clip
    if (auto* added = seq.addNote (juce::jlimit (0, 127, yToNote (e.y)), te::BeatPosition::fromBeats (start), te::BeatDuration::fromBeats (newNoteLength()), 100, 0, um()))
        selected = { added->state };
}

void PianoRoll::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    auto delta = std::abs (w.deltaY) >= std::abs (w.deltaX) ? w.deltaY : w.deltaX;
    if (e.mods.isCommandDown())
    {
        auto anchor = xToBeat (e.x);
        zoom = juce::jlimit (8.0, 600.0, zoom * std::exp (delta * 1.4));
        scroll = anchor - (e.x - gridArea().getX()) / zoom;
    }
    else if (e.mods.isAltDown())
    {
        // Alt + wheel: taller or shorter rows, the note under the mouse stays where it is
        const int anchor = yToNote (e.y), offset = e.y - gridArea().getY();
        rowH = juce::jlimit (8, 48, rowH + (delta > 0 ? 2 : -2));
        topNote = juce::jlimit (0, 127, anchor + offset / rowH);
    }
    else if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
        scroll -= delta * 240.0 / zoom;
    else
    {
        const int rows = gridArea().getHeight() / rowH;
        topNote = juce::jlimit (juce::jlimit (0, 127, rows - 1), 127, topNote + (int) std::round (delta * 24.0));
    }
    scroll = juce::jmax (-4.0, scroll);                 // a little room before the clip, never endlessly far
    repaint();
}

bool PianoRoll::deleteSelected()
{
    auto list = selectedNotes();
    if (clip == nullptr || list.isEmpty()) return false;
    view.session.mark ("Delete notes");
    for (auto* n : list) clip->getSequence().removeNote (*n, um());
    selected.clear();
    return true;
}

void PianoRoll::setToolIndex (int i)
{
    tool = (Tool) juce::jlimit (0, 2, i);
    for (int k = 0; k < 3; ++k) tools[k].setPressed (k == (int) tool);
}

namespace
{
    struct NoteCopy { int pitch; double start, length; int velocity; };   // start: beats after the first copied note
    std::vector<NoteCopy> noteClipboard;
}

bool PianoRoll::hasCopiedNotes()               { return ! noteClipboard.empty(); }

bool PianoRoll::copyNotes (bool cut)
{
    if (clip == nullptr || clip->getTrack() == nullptr) return false;     // (a part just deleted: nothing to copy from)
    auto list = selectedNotes();
    if (list.isEmpty()) return true;                  // (nothing selected: nothing happens, not even a copy of parts)
    double first = 1e18;
    for (auto* n : list) first = juce::jmin (first, n->getStartBeat().inBeats());
    noteClipboard.clear();
    for (auto* n : list)
        noteClipboard.push_back ({ n->getNoteNumber(), n->getStartBeat().inBeats() - first, n->getLengthBeats().inBeats(), n->getVelocity() });
    std::sort (noteClipboard.begin(), noteClipboard.end(), [] (auto& a, auto& b) { return a.start != b.start ? a.start < b.start : a.pitch < b.pitch; });
    if (cut)
    {
        view.session.mark ("Cut notes");
        auto& seq = clip->getSequence();
        for (auto* n : list) seq.removeNote (*n, um());
        selected.clear();
        repaint();
    }
    return true;
}

namespace
{
    // the notes go in at `at` (beats into the part), `shift` semitones up; the part grows to hold them; they're selected
    juce::Array<juce::ValueTree> putNotes (te::MidiClip& clip, const std::vector<NoteCopy>& notes, double at, int shift, juce::UndoManager* um,
                                           te::TimePosition songEnd)
    {
        juce::Array<juce::ValueTree> added;
        auto& seq = clip.getSequence();
        double end = 0;
        for (auto& c : notes)
            if (auto* n = seq.addNote (juce::jlimit (0, 127, c.pitch + shift), te::BeatPosition::fromBeats (at + c.start),
                                       te::BeatDuration::fromBeats (c.length), c.velocity, 0, um))
            {
                added.add (n->state);
                end = juce::jmax (end, at + c.start + c.length);
            }
        // past the end of the part: the part gets longer (notes outside it wouldn't play)
        const double content = clip.getContentStartBeat().inBeats();          // (note beats count from here)
        if (content + end > clip.getEndBeat().inBeats() + 1.0e-6)
            if (const auto to = juce::jmin (songEnd, clip.edit.tempoSequence.toTime (te::BeatPosition::fromBeats (content + end))); to > clip.getPosition().getEnd())
                clip.setEnd (to, true);                                           // (never past the song's end)
        return added;
    }
}

bool PianoRoll::pasteNotes()
{
    if (clip == nullptr || clip->getTrack() == nullptr || noteClipboard.empty()) return false;
    double at;
    int shift = 0;
    const auto mouse = getMouseXYRelative();
    if (gridArea().contains (mouse) && isShowing())
    {
        // where the mouse is: its place on the grid, and (not for a drum kit) its key for the first note
        at = juce::jmax (0.0, rollSnap ? std::floor (xToBeat (mouse.x) / step()) * step() : xToBeat (mouse.x));
        if (! drumMode)
        {
            int lo = 127, hi = 0;
            for (auto& c : noteClipboard) { lo = juce::jmin (lo, c.pitch); hi = juce::jmax (hi, c.pitch); }
            shift = juce::jlimit (-lo, 127 - hi, yToNote (mouse.y) - noteClipboard.front().pitch);
        }
    }
    else
    {
        // the mouse is somewhere else: at the playhead (if it's in the part), else at the part's start
        at = juce::jmax (0.0, view.toBeat (view.session.transport().getPosition()) - contentStart());
        if (rollSnap) at = std::floor (at / step() + 1.0e-6) * step();
    }
    view.session.mark ("Paste notes");
    selected = putNotes (*clip, noteClipboard, at, shift, um(), view.endTime());
    lastHeard = -1;
    repaint();
    return true;
}

bool PianoRoll::duplicateNotes()
{
    if (clip == nullptr || clip->getTrack() == nullptr) return false;
    auto list = selectedNotes();
    if (list.isEmpty()) return true;
    double first = 1e18, last = 0;
    for (auto* n : list) { first = juce::jmin (first, n->getStartBeat().inBeats()); last = juce::jmax (last, n->getEndBeat().inBeats()); }
    // right after the notes: from the next grid line on (a pattern one bar long lands on the next bar)
    double at = last;
    if (rollSnap) at = first + std::ceil ((last - first) / step() - 1.0e-6) * step();
    std::vector<NoteCopy> copies;
    for (auto* n : list) copies.push_back ({ n->getNoteNumber(), n->getStartBeat().inBeats() - first, n->getLengthBeats().inBeats(), n->getVelocity() });
    view.session.mark ("Duplicate notes");
    selected = putNotes (*clip, copies, at, 0, um(), view.endTime());
    repaint();
    return true;
}

// The selected notes up or down together: they stop together at the lowest and highest key (a chord keeps its shape).
void PianoRoll::transposeSelected (int semitones)
{
    auto list = selectedNotes();
    if (list.isEmpty()) return;
    int lowest = 127, highest = 0;
    for (auto* n : list) { lowest = juce::jmin (lowest, n->getNoteNumber()); highest = juce::jmax (highest, n->getNoteNumber()); }
    const int d = juce::jlimit (-lowest, 127 - highest, semitones);
    if (d == 0) return;
    view.session.mark ("Transpose");
    for (auto* n : list) n->setNoteNumber (n->getNoteNumber() + d, um());
    lastHeard = -1;
    play (list.getLast()->getNoteNumber(), 100, false);
}

bool PianoRoll::keyPressed (const juce::KeyPress& k)
{
    // Hum to MIDI open: Escape closes it (a take not kept is dropped), Enter keeps the take
    if (hum != nullptr && hum->isVisible())
    {
        if (k == juce::KeyPress::escapeKey) { closeHum(); return true; }
        if (k == juce::KeyPress::returnKey && hum->hasTake() && ! hum->isRecording()) { hum->keepTake(); return true; }
    }
    // 1, 2, 3: the roll's own tools while the roll is the active area (4, the arrangement's split, does nothing here)
    const bool numberPad = k.getKeyCode() >= juce::KeyPress::numberPad0 && k.getKeyCode() <= juce::KeyPress::numberPad9;
    if (! k.getModifiers().isAnyModifierKeyDown() && ! numberPad)          // (the number pad jumps to markers)
    {
        const auto c = k.getTextCharacter();
        if (c >= '1' && c <= '3') { setToolIndex (c - '1'); return true; }
        if (c == '4') return true;
    }
    if (clip == nullptr) return onOtherKey && onOtherKey (k);
    if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
    {
        deleteSelected();
        return true;                  // with the roll in focus, Delete never removes clips in the arrangement
    }
    if (juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) k.getKeyCode()) == 'Q' && ! k.getModifiers().isAnyModifierKeyDown()) { quantize(); return true; }
    if (k == juce::KeyPress::escapeKey) { selected.clear(); repaint(); return true; }
    if (k.getModifiers().isCommandDown() && ! k.getModifiers().isShiftDown())
    {
        const auto code = juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) k.getKeyCode());
        if (code == 'C') return copyNotes (false);
        if (code == 'X') return copyNotes (true);
        if (code == 'V') return pasteNotes() || true;
        if (code == 'D') return duplicateNotes();
    }
    if (k.getModifiers().isCommandDown() && juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) k.getKeyCode()) == 'A')
    {
        selected.clear();
        for (auto* n : clip->getSequence().getNotes()) selected.add (n->state);
        repaint();
        return true;
    }
    // arrows: left / right move the selected notes by the grid (Shift: a bar), up / down transpose (Shift: an octave)
    if ((k.isKeyCode (juce::KeyPress::leftKey) || k.isKeyCode (juce::KeyPress::rightKey)) && ! selected.isEmpty())
    {
        auto list = selectedNotes();
        double first = 1e18;
        for (auto* n : list) first = juce::jmin (first, n->getStartBeat().inBeats());
        auto delta = (k.isKeyCode (juce::KeyPress::rightKey) ? 1.0 : -1.0) * (k.getModifiers().isShiftDown() ? view.barLength (0) : step());
        if (first + delta < 0) delta = -first;
        if (delta != 0.0)
        {
            view.session.mark ("Move notes");
            for (auto* n : list) n->setStartAndLength (te::BeatPosition::fromBeats (n->getStartBeat().inBeats() + delta), n->getLengthBeats(), um());
        }
        return true;
    }
    if ((k.isKeyCode (juce::KeyPress::upKey) || k.isKeyCode (juce::KeyPress::downKey)) && ! selected.isEmpty())
    {
        transposeSelected ((k.isKeyCode (juce::KeyPress::upKey) ? 1 : -1) * (k.getModifiers().isShiftDown() ? 12 : 1));
        return true;
    }
    if ((k == juce::KeyPress::homeKey || k == juce::KeyPress::endKey) && ! selected.isEmpty())
    {
        transposeSelected (k == juce::KeyPress::homeKey ? 1 : -1);   // Home: a half step up, End: a half step down
        return true;
    }
    if (getParentComponent() != nullptr && dynamic_cast<juce::DocumentWindow*> (getTopLevelComponent()) != nullptr
        && getTopLevelComponent()->getName().startsWith ("Piano roll"))
        return onOtherKey && onOtherKey (k);          // popped out: pass the rest on (the main window can't see these keys)
    return false;
}

void PianoRoll::keepHum (const std::vector<hum::Placed>& notes)
{
    if (clip == nullptr || notes.empty()) return;
    const double cs = contentStart();
    std::vector<NoteCopy> copies;
    const double at = notes.front().beat - cs;
    for (auto& n : notes) copies.push_back ({ n.midi, n.beat - notes.front().beat, n.length, 100 });
    if (at < 0) return;                        // (the bar is never before the part)
    view.session.mark ("Hum to MIDI");
    selected = putNotes (*clip, copies, at, 0, um(), view.endTime());
    lastHeard = -1;
    // bring the notes into view if they're off the top or bottom
    int lo = 127, hi = 0;
    for (auto& n : notes) { lo = juce::jmin (lo, n.midi); hi = juce::jmax (hi, n.midi); }
    const int rows = juce::jmax (1, gridArea().getHeight() / rowH);
    if (hi > topNote || lo < topNote - rows + 1)
        topNote = juce::jlimit (juce::jlimit (0, 127, rows - 1), 127, (lo + hi) / 2 + rows / 2);
    repaint();
}
