// Developer checks: run "--selftest" to exercise the engine side without the UI
// (tracks, import, split, crop, move, undo, plugins, tempo, save/reopen, render). Prints PASS/FAIL lines.
#include "Session.h"
#include "MonoPlugin.h"
#include "CentrePlugin.h"
#include "PluginGuard.h"
#include "Headroom.h"
#include "../UI/Browser.h"
#include "../UI/Waveform.h"
#include "../Stock/StockPlugins.h"
#include "HitFinder.h"
#include "WavePeaks.h"
#include "HumToMidi.h"
#include "HumTestSignal.h"

namespace
{
    int fails = 0;
    juce::String report;            // also written to ObsidianDAW-selftest.txt in the temp folder: a Windows app has no console

    void say (const juce::String& line)
    {
        std::cout << line << std::endl;
        report << line << "\n";
    }

    void check (bool ok, const juce::String& what)
    {
        if (! ok) ++fails;
        say ((ok ? "PASS  " : "FAIL  ") + what);
    }

    juce::File writeTestWav (const juce::File& f, double seconds, float peak = 0.5f)
    {
        juce::WavAudioFormat wav;
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> out (f.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (out.get(), 48000.0, 1, 24, {}, 0));
        if (w == nullptr) return {};
        out.release();
        juce::AudioBuffer<float> b (1, (int) (seconds * 48000));
        for (int i = 0; i < b.getNumSamples(); ++i)
            b.setSample (0, i, peak * std::sin (juce::MathConstants<float>::twoPi * 220.0f * i / 48000.0f));
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        return f;
    }

    // two channels: a 220 Hz tone at leftPeak on the left, and on the right a tone at rightPeak (330 Hz when
    // otherPitch, so the two sides really differ)
    juce::File writeStereoWav (const juce::File& f, double seconds, float leftPeak, float rightPeak, bool otherPitch)
    {
        juce::WavAudioFormat wav;
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> out (f.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (out.get(), 48000.0, 2, 24, {}, 0));
        if (w == nullptr) return {};
        out.release();
        juce::AudioBuffer<float> b (2, (int) (seconds * 48000));
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            b.setSample (0, i, leftPeak * std::sin (juce::MathConstants<float>::twoPi * 220.0f * i / 48000.0f));
            b.setSample (1, i, rightPeak * std::sin (juce::MathConstants<float>::twoPi * (otherPitch ? 330.0f : 220.0f) * i / 48000.0f));
        }
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        return f;
    }

    juce::File writeTestMidi (const juce::File& f)
    {
        juce::MidiMessageSequence seq;
        for (int i = 0; i < 4; ++i)
        {
            seq.addEvent (juce::MidiMessage::noteOn (1, 60 + i * 2, (juce::uint8) 100), i * 960.0);
            seq.addEvent (juce::MidiMessage::noteOff (1, 60 + i * 2), i * 960.0 + 480.0);
        }
        juce::MidiFile mf;
        mf.setTicksPerQuarterNote (960);
        mf.addTrack (seq);
        f.deleteFile();
        juce::FileOutputStream out (f);
        mf.writeTo (out);
        return f;
    }
}

int runSelfTest (te::Engine& engine, juce::PropertiesFile& props)
{
    using namespace std::chrono;
    auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mydaw_selftest");
    tmp.deleteRecursively();
    tmp.createDirectory();

    auto keepLast = props.getValue ("lastProject");
    Session s (engine, props);
    auto t0 = steady_clock::now();
    s.newProject();
    say ("new project: " + juce::String ((juce::int64) duration_cast<milliseconds> (steady_clock::now() - t0).count()) + " ms");

    check (s.tracks().isEmpty(), "a new project starts empty");
    auto* audio = s.addTrack (TrackKind::audio);
    check (audio != nullptr && audio->getName() == "Audio 1" && ! s.isStereo (*audio), "add an audio track (mono)");
    auto* inst = s.addTrack (TrackKind::instrument);
    check (inst != nullptr && Session::kindOf (*inst) == TrackKind::instrument && inst->getName() == "Instrument 1", "add an instrument track");

    // ---- mono / stereo: the channels button on audio and instrument tracks
    {
        auto monoOn = [] (te::AudioTrack& t) { for (auto* p : t.pluginList.getPlugins()) if (dynamic_cast<MonoPlugin*> (p)) return true; return false; };
        check (inst != nullptr && s.isStereo (*inst) && ! monoOn (*inst), "instrument tracks start stereo");
        check (audio != nullptr && monoOn (*audio) && Session::userPlugins (*audio).isEmpty(), "a mono audio track sums to mono (hidden from the chain)");
        if (inst != nullptr && audio != nullptr)
        {
            s.setStereo (*inst, false);
            const bool instMono = ! s.isStereo (*inst) && monoOn (*inst);
            auto& pl = inst->pluginList;
            int monoAt = -1;
            for (int i = 0; i < pl.size(); ++i) if (dynamic_cast<MonoPlugin*> (pl[i])) monoAt = i;
            check (instMono && monoAt >= 0 && monoAt < pl.indexOf (inst->getVolumePlugin()), "an instrument track switches to mono (before its volume and pan)");
            s.undo();
            check (s.isStereo (*inst) && ! monoOn (*inst), "undo puts it back to stereo");
            s.redo();
            check (! s.isStereo (*inst) && monoOn (*inst), "redo makes it mono again");
            s.setStereo (*inst, true);
            s.setStereo (*audio, true);
            check (s.isStereo (*inst) && ! monoOn (*inst) && s.isStereo (*audio) && ! monoOn (*audio), "and back to stereo");
            s.setStereo (*audio, false);
            check (! s.isStereo (*audio) && monoOn (*audio), "audio track back to mono");

            // the sum itself: left 1, right 0 -> both 0.5
            if (auto p = s.edit().getPluginCache().createNewPlugin (MonoPlugin::xmlTypeName, {}))
            {
                juce::AudioBuffer<float> b (2, 64);
                auto run = [&] (float left, float right)
                {
                    b.clear();
                    juce::FloatVectorOperations::fill (b.getWritePointer (0), left, 64);
                    juce::FloatVectorOperations::fill (b.getWritePointer (1), right, 64);
                    p->applyToBuffer (te::PluginRenderContext (&b, juce::AudioChannelSet::stereo(), 0, 64, nullptr, 0.0, {}, true, false, false, false));
                };
                run (1.0f, 0.0f);
                check (std::abs (b.getSample (0, 10) - 1.0f) < 1e-6f && std::abs (b.getSample (1, 10) - 1.0f) < 1e-6f, "mono: a single input stays at full level");
                // (a new one: after one-sided sound it changes over 20 ms, so there's no click)
                p = s.edit().getPluginCache().createNewPlugin (MonoPlugin::xmlTypeName, {});
                run (1.0f, 0.5f);
                check (std::abs (b.getSample (0, 10) - 0.75f) < 1e-6f && std::abs (b.getSample (1, 10) - 0.75f) < 1e-6f, "mono: a stereo plugin's left and right become one channel");
                // one side with only a trace of noise on the other (not exactly silent) still counts as one-sided:
                // full level, not half
                p = s.edit().getPluginCache().createNewPlugin (MonoPlugin::xmlTypeName, {});
                run (1.0f, 0.0001f);
                check (std::abs (b.getSample (0, 10) - 1.0f) < 1e-3f && std::abs (b.getSample (1, 10) - 1.0f) < 1e-3f, "mono: one side with a trace of noise on the other stays at full level");
            }
            else
                check (false, "the mono plugin type is registered");

            // keeping one-sided sound in the middle
            juce::ValueTree v (te::IDs::PLUGIN);
            v.setProperty (te::IDs::type, CentrePlugin::xmlTypeName, nullptr);
            v.setProperty ("role", "out", nullptr);
            auto cp = s.edit().getPluginCache().createNewPlugin (v);
            if (auto* c = dynamic_cast<CentrePlugin*> (cp.get()))
            {
                c->initialise ({ te::TimePosition(), 48000.0, 512 });
                juce::AudioBuffer<float> b (2, 512), in (2, 512);
                int k = 0;
                auto block = [&] (float l, float r, float rHz)
                {
                    for (int i = 0; i < 512; ++i, ++k)
                    {
                        in.setSample (0, i, l * std::sin (juce::MathConstants<float>::twoPi * 220.0f * k / 48000.0f));
                        in.setSample (1, i, r * std::sin (juce::MathConstants<float>::twoPi * rHz * k / 48000.0f));
                    }
                    b.makeCopyOf (in);
                    c->applyToBuffer (te::PluginRenderContext (&b, juce::AudioChannelSet::stereo(), 0, 512, nullptr, 0.0, {}, true, false, false, false));
                };
                auto diff = [&]
                {
                    float d = 0;
                    for (int i = 0; i < 512; ++i) d = juce::jmax (d, std::abs (b.getSample (0, i) - b.getSample (1, i)));
                    return d;
                };
                auto same = [&]
                {
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < 512; ++i)
                            if (b.getSample (ch, i) != in.getSample (ch, i)) return false;
                    return true;
                };
                for (int i = 0; i < 40; ++i) block (0.5f, 0.0f, 220.0f);
                check (diff() < 1.0e-6f && b.getMagnitude (1, 0, 512) > 0.45f, "centre: sound on the left only plays in the middle");
                for (int i = 0; i < 40; ++i) block (0.5f, 0.4f, 330.0f);
                check (same(), "centre: real stereo (both sides playing) goes through untouched");
                for (int i = 0; i < 400; ++i) block (0.0f, 0.3f, 220.0f);         // (after real stereo it waits a few seconds)
                check (diff() < 1.0e-6f && b.getMagnitude (0, 0, 512) > 0.25f, "centre: sound on the right only plays in the middle too");
                for (int i = 0; i < 40; ++i) block (0.5f, 0.5f * 0.2f, 330.0f);
                check (same(), "centre: a side 14 dB quieter is left alone (panned, not one-sided)");
                for (int i = 0; i < 40; ++i) block (0.0f, 0.0f, 220.0f);
                check (b.getMagnitude (0, 512) == 0.0f, "centre: silence stays silent");
            }
            else
                check (false, "the centre plugin type is registered");

            // broken numbers from a plugin (NaN, infinite) are cut off at the hidden stage, fine sound goes through
            {
                auto hp = s.edit().getPluginCache().createNewPlugin (HeadroomPlugin::xmlTypeName, {});
                if (auto* h = dynamic_cast<HeadroomPlugin*> (hp.get()))
                {
                    h->initialise ({ te::TimePosition(), 48000.0, 256 });
                    juce::AudioBuffer<float> b (2, 256);
                    auto run = [&] (float bad, int at)
                    {
                        for (int c = 0; c < 2; ++c) for (int i = 0; i < 256; ++i) b.setSample (c, i, 0.25f);
                        if (at >= 0) b.setSample (1, at, bad);
                        h->applyToBuffer (te::PluginRenderContext (&b, juce::AudioChannelSet::stereo(), 0, 256, nullptr, 0.0, {}, true, false, false, false));
                    };
                    run (0.0f, -1);
                    check (std::abs (b.getSample (0, 7) - 0.25f * juce::Decibels::decibelsToGain (Headroom::boostDb)) < 1e-5f
                           && h->brokenBlocks.load() == 0, "broken sound: fine sound goes through the hidden stage");
                    run (std::numeric_limits<float>::quiet_NaN(), 200);
                    check (b.getMagnitude (0, 256) == 0.0f && h->brokenBlocks.load() == 1, "broken sound: a NaN makes the block silent");
                    run (std::numeric_limits<float>::infinity(), 3);
                    check (b.getMagnitude (0, 256) == 0.0f && h->brokenBlocks.load() == 2, "broken sound: an infinite sample makes the block silent");
                    run (-std::numeric_limits<float>::infinity(), 255);
                    check (b.getMagnitude (0, 256) == 0.0f && h->brokenBlocks.load() == 3, "broken sound: so does minus infinity");
                    run (1.0e30f, 0);
                    check (b.getMagnitude (0, 256) > 1.0e29f && h->brokenBlocks.load() == 3, "broken sound: a huge but real number is not cut");
                }
                else
                    check (false, "the headroom plugin type is registered");
            }

            // where the stages sit: "in" first on audio tracks, "out" after the plugins of stereo tracks
            auto stages = [] (te::AudioTrack& t, int& inAt, int& outAt)
            {
                inAt = outAt = -1;
                for (int i = 0; i < t.pluginList.size(); ++i)
                    if (auto* c = dynamic_cast<CentrePlugin*> (t.pluginList[i])) (c->isInput() ? inAt : outAt) = i;
            };
            int inAt, outAt;
            stages (*audio, inAt, outAt);
            check (! s.isStereo (*audio) && inAt == 0 && outAt < 0, "a mono audio track: only the input stage");
            s.setStereo (*audio, true);
            if (auto rev = s.addBuiltIn (*audio, "reverb"))
            {
                stages (*audio, inAt, outAt);
                const int revAt = audio->pluginList.indexOf (rev.get());
                check (inAt == 0 && revAt > inAt && outAt > revAt && outAt < audio->pluginList.indexOf (audio->getVolumePlugin())
                       && s.userPlugins (*audio).size() == 1, "a stereo audio track: input stage, the plugins, then the output stage (both hidden)");
                rev->deleteFromParent();
            }
            s.setStereo (*audio, false);
            stages (*audio, inAt, outAt);
            check (! s.isStereo (*audio) && inAt == 0 && outAt < 0, "back to mono takes the output stage away");
            stages (*inst, inAt, outAt);
            check (s.isStereo (*inst) && inAt < 0 && outAt >= 0, "an instrument track: only the output stage");
        }
    }

    // ---- import audio: copied into the project, right length
    auto wav = writeTestWav (tmp.getChildFile ("tone.wav"), 2.0);
    s.mark ("import");
    auto* clip = dynamic_cast<te::WaveAudioClip*> (s.importFile (wav, *audio, {}));
    check (clip != nullptr && std::abs (clip->getPosition().getLength().inSeconds() - 2.0) < 0.01, "import a 2 s WAV");
    check (clip != nullptr && clip->getOriginalFile().isAChildOf (s.getFile().getParentDirectory()), "imported audio is copied into the project folder");

    // ---- import MIDI: 4 notes on beats 0..3
    auto mid = writeTestMidi (tmp.getChildFile ("notes.mid"));
    auto* mclip = dynamic_cast<te::MidiClip*> (s.importFile (mid, *inst, {}));
    check (mclip != nullptr && mclip->getSequence().getNumNotes() == 4, "import a MIDI file (4 notes)");
    if (mclip != nullptr)
    {
        auto* n = mclip->getSequence().getNote (1);
        check (std::abs (n->getStartBeat().inBeats() - 1.0) < 1e-6 && std::abs (n->getLengthBeats().inBeats() - 0.5) < 1e-6 && n->getNoteNumber() == 62,
               "MIDI note timing and pitch kept");
        check (std::abs (mclip->getLengthInBeats().inBeats() - 4.0) < 1e-6, "MIDI clip is rounded up to whole bars");
    }

    // ---- split, crop, move, undo
    s.mark ("split");
    auto made = s.splitAt ({ clip }, te::TimePosition::fromSeconds (1.0));
    auto clips = audio->getClips();
    check (made.size() == 1 && clips.size() == 2, "split one clip into two");
    auto* right = dynamic_cast<te::WaveAudioClip*> (made.getFirst());
    if (right != nullptr)
    {
        check (std::abs (right->getPosition().getOffset().inSeconds() - 1.0) < 0.001, "the right half starts 1 s into the file");
        s.mark ("crop");
        right->setStart (te::TimePosition::fromSeconds (1.5), true, false);
        check (std::abs (right->getPosition().getStart().inSeconds() - 1.5) < 0.001 && std::abs (right->getPosition().getOffset().inSeconds() - 1.5) < 0.001
               && std::abs (right->getPosition().getEnd().inSeconds() - 2.0) < 0.001, "crop the start: audio stays where it was");
        s.mark ("move");
        right->setStart (te::TimePosition::fromSeconds (4.0), false, true);
        check (std::abs (right->getPosition().getStart().inSeconds() - 4.0) < 0.001 && std::abs (right->getPosition().getLength().inSeconds() - 0.5) < 0.001,
               "move keeps the length");
        s.undo();
        check (std::abs (right->getPosition().getStart().inSeconds() - 1.5) < 0.001, "undo the move");
        s.redo();
    }

    // ---- plugins: built-in effect on audio, built-in synth on the instrument track
    s.mark ("plugins");
    {
        // (in a block: a plugin must not outlive its project, and the project is reopened below)
        auto rev = s.addBuiltIn (*audio, "reverb");
        check (rev != nullptr && Session::userPlugins (*audio).size() == 1, "add an effect");
        check (audio->pluginList.indexOf (rev.get()) < audio->pluginList.indexOf (audio->getVolumePlugin()), "effects sit before the track's volume");
        auto syn = s.addBuiltIn (*inst, "4osc");
        check (syn != nullptr && s.instrumentOf (*inst) == syn.get(), "add an instrument");
        auto syn2 = s.addBuiltIn (*inst, "4osc");
        check (Session::userPlugins (*inst).size() == 1 && s.instrumentOf (*inst) == syn2.get(), "a new instrument replaces the old one");
    }

    // ---- tempo / signature
    s.setBpm (140.0);
    s.setTimeSig ("7/8");
    check (std::abs (s.bpm() - 140.0) < 1e-9 && s.timeSig() == "7/8", "tempo and time signature");
    s.setTimeSig ("4/4");

    // ---- tracks: duplicate and delete
    auto* dup = s.duplicateTrack (*audio);
    check (dup != nullptr && s.tracks().size() == 3 && dup->getClips().size() == 2, "duplicate a track with its clips");
    s.deleteTrack (*dup);
    check (s.tracks().size() == 2, "delete a track");

    // ---- save and reopen (with a marker and a track colour, which must come back too)
    s.addMarker (8.0, "Chorus");
    audio->setColour (juce::Colour (0xff74c45a));
    check (s.save(), "save");
    auto file = s.getFile();
    t0 = steady_clock::now();
    check (s.open (file), "reopen");
    say ("open project: " + juce::String ((juce::int64) duration_cast<milliseconds> (steady_clock::now() - t0).count()) + " ms");
    auto tr = s.tracks();
    check (tr.size() == 2 && Session::kindOf (*tr[1]) == TrackKind::instrument, "tracks and their kinds survive save/open");
    {
        auto ms = s.markers();
        check (ms.size() == 1 && ms[0].name == "Chorus" && std::abs (ms[0].beat - 8.0) < 1e-9, "markers survive save/open");
        check (! tr.isEmpty() && tr[0]->getColour() == juce::Colour (0xff74c45a), "track colours survive save/open");
    }
    check (tr.size() == 2 && tr[0]->getClips().size() == 2 && tr[1]->getClips().size() == 1, "clips survive save/open");
    if (tr.size() == 2)
    {
        auto* mc = dynamic_cast<te::MidiClip*> (tr[1]->getClips().getFirst());
        check (mc != nullptr && mc->getSequence().getNumNotes() == 4, "notes survive save/open");
        check (Session::userPlugins (*tr[0]).size() == 1 && s.instrumentOf (*tr[1]) != nullptr, "plugins survive save/open");
    }
    check (std::abs (s.bpm() - 140.0) < 1e-9, "tempo survives save/open");

    // ---- a damaged file: impossible tempos and time signatures are put back in range as it opens
    {
        const auto good = s.getFile();
        auto xml = juce::parseXML (good);
        auto bad = good.getSiblingFile ("Damaged tempo" + juce::String (te::editFileSuffix));
        if (xml != nullptr)
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            auto seq = tree.getChildWithName (te::IDs::TEMPOSEQUENCE);
            auto tempo = seq.getChildWithName (te::IDs::TEMPO), sig = seq.getChildWithName (te::IDs::TIMESIG);
            tempo.setProperty (te::IDs::bpm, "nan", nullptr);
            sig.setProperty (te::IDs::numerator, -999999999, nullptr);
            sig.setProperty (te::IDs::denominator, 0, nullptr);
            auto late = tempo.createCopy();
            late.setProperty (te::IDs::startBeat, -40.0, nullptr);
            seq.addChild (late, -1, nullptr);
            // a key change that isn't anywhere, with a key that can't be
            auto key = tree.getChildWithName (te::IDs::PITCHSEQUENCE).getChildWithName (te::IDs::PITCH);
            key.setProperty (te::IDs::startBeat, "nan", nullptr);
            key.setProperty (te::IDs::pitch, 999, nullptr);
            // and the first track's hidden stages twice over (two headroom stages would be 6 dB too loud)
            auto track = tree.getChildWithName (te::IDs::TRACK);
            int twins = 0;
            for (int i = track.getNumChildren(); --i >= 0;)
                if (auto p = track.getChild (i); p.hasType (te::IDs::PLUGIN)
                     && (p[te::IDs::type].toString() == CentrePlugin::xmlTypeName || p[te::IDs::type].toString() == HeadroomPlugin::xmlTypeName))
                {
                    auto twin = p.createCopy();
                    twin.removeProperty (te::IDs::id, nullptr);
                    track.addChild (twin, i + 1, nullptr);
                    ++twins;
                }
            check (twins >= 2, "(the damaged copy has doubled stages)");
            bad.replaceWithText (tree.toXmlString());
        }
        const bool opened = s.open (bad);
        check (opened && std::abs (s.bpm() - 120.0) < 1e-9 && s.timeSig() == "4/4" && s.edit().tempoSequence.getNumTempos() == 1
               && s.edit().tempoSequence.toTime (te::BeatPosition::fromBeats (64.0)).inSeconds() > 0.0,
               "a damaged tempo and time signature are repaired on open");
        auto* key = s.edit().pitchSequence.getPitch (0);
        check (key != nullptr && key->getPitch() == 60 && key->getStartBeatNumber().inBeats() == 0.0, "a damaged key change is repaired on open");
        if (auto* t = s.tracks().getFirst())
        {
            int ins = 0, headrooms = 0;
            for (auto* p : t->pluginList.getPlugins())
            {
                if (auto* c = dynamic_cast<CentrePlugin*> (p); c != nullptr && c->isInput()) ++ins;
                if (dynamic_cast<HeadroomPlugin*> (p) != nullptr) ++headrooms;
            }
            check (ins == 1 && headrooms == 1 && dynamic_cast<CentrePlugin*> (t->pluginList[0]) != nullptr,
                   "doubled hidden stages from a damaged file are put back to one each");
        }
        bad.deleteFile();
        check (s.open (good), "reopen after the damaged one");
    }

    // ---- a damaged file: an automation point years away (the engine would work through every moment up to it)
    // and a part at an impossible time are left out, and it opens at once
    {
        auto* first = s.tracks().getFirst();
        auto* vp = first != nullptr ? first->getVolumePlugin() : nullptr;
        if (vp != nullptr) vp->volParam->getCurve().addPoint (te::TimePosition::fromSeconds (2.0), 0.5f, 0.0f);
        const int clips = first != nullptr ? first->getClips().size() : 0;
        s.save();
        const auto good = s.getFile();
        auto bad = good.getSiblingFile ("Damaged times" + juce::String (te::editFileSuffix));
        int damaged = 0;
        if (auto xml = juce::parseXML (good))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            bool point = false, part = false;
            std::function<void (juce::ValueTree)> walk = [&] (juce::ValueTree v)
            {
                for (auto c : v)
                {
                    if (! point && c.hasType (te::IDs::POINT)) { c.setProperty (te::IDs::t, 999999999.0, nullptr); point = true; ++damaged; }
                    else if (! part && te::Clip::isClipState (c)) { c.setProperty (te::IDs::start, 1.0e12, nullptr); part = true; ++damaged; }
                    else walk (c);
                }
            };
            walk (tree.getChildWithName (te::IDs::TRACK));
            bad.replaceWithText (tree.toXmlString());
        }
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const bool opened = s.open (bad);
        const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
        auto* again = s.tracks().getFirst();
        auto* vp2 = again != nullptr ? again->getVolumePlugin() : nullptr;
        check (damaged == 2 && opened && ms < 5000.0 && again != nullptr && again->getClips().size() == clips - 1
               && vp2 != nullptr && vp2->volParam->getCurve().getNumPoints() == 0,
               "a damaged file with an automation point years away and a part at an impossible time opens at once ("
                   + juce::String ((int) ms) + " ms)");
        bad.deleteFile();
        if (s.open (good))
            if (auto* t = s.tracks().getFirst())
                if (auto* v = t->getVolumePlugin()) { v->volParam->getCurve().clear(); s.save(); }
    }

    // ---- a damaged file where two things have the same ID (a plugin on each of two tracks, and a part): each gets
    // an ID of its own as it opens, so nothing that goes by ID can mix the two tracks up
    {
        s.save();
        const auto back = s.getFile();
        s.newProject();
        auto* one = s.addTrack (TrackKind::audio, -1, "One");
        s.addTrack (TrackKind::audio, -1, "Two");
        if (one != nullptr) s.importFile (writeTestWav (tmp.getChildFile ("same-ids.wav"), 0.5, 0.2f), *one, {});
        s.save();
        const auto healthy = s.getFile();
        auto bad = healthy.getSiblingFile ("Same IDs" + juce::String (te::editFileSuffix));
        int made = 0;
        if (auto xml = juce::parseXML (healthy))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            juce::Array<juce::ValueTree> trackNodes;
            for (auto c : tree) if (c.hasType (te::IDs::TRACK)) trackNodes.add (c);
            if (trackNodes.size() == 2)
            {
                const auto id = trackNodes[0].getChildWithName (te::IDs::PLUGIN)[te::IDs::id];
                if (auto p = trackNodes[1].getChildWithName (te::IDs::PLUGIN); p.isValid() && ! id.isVoid())
                {
                    p.setProperty (te::IDs::id, id, nullptr);
                    ++made;
                }
                for (auto c : trackNodes[0])
                    if (te::Clip::isClipState (c) && ! id.isVoid()) { c.setProperty (te::IDs::id, id, nullptr); ++made; break; }
            }
            bad.replaceWithText (tree.toXmlString());
        }
        const bool opened = s.open (bad);
        std::set<juce::uint64> ids;
        bool unique = true;
        auto note = [&] (te::EditItemID id) { if (! ids.insert ((juce::uint64) id.getRawID()).second) unique = false; };
        if (opened)
        {
            for (auto* t : s.tracks())
            {
                note (t->itemID);
                for (auto* p : t->pluginList.getPlugins()) note (p->itemID);
                for (auto* c : t->getClips()) note (c->itemID);
            }
            for (auto* p : s.edit().getMasterPluginList().getPlugins()) note (p->itemID);
        }
        bool separate = opened && s.tracks().size() == 2 && s.tracks()[0]->getClips().size() == 1;
        if (separate)
            for (auto* p : s.tracks()[0]->pluginList.getPlugins())
                for (auto* q : s.tracks()[1]->pluginList.getPlugins())
                    if (p == q) separate = false;
        check (made == 2 && opened && unique && separate,
               "a damaged file where a plugin on each of two tracks and a part have the same ID: each gets its own, the tracks share nothing");
        bad.deleteFile();
        check (s.open (back), "(back to the test project)");
    }

    // ---- a damaged file where things have an ID that can't be (-1, -999999999). The engine counts on from the highest
    // ID for each new thing, and from -1 that wraps round to the start: the things made afterwards got IDs that were
    // already taken (two tracks' plugins the same one, a part with a plugin's ID). Each gets a real ID as the file
    // opens, a folder keeps its tracks, and everything made after that has an ID of its own, also after saving and
    // opening again
    {
        s.save();
        const auto back = s.getFile();
        s.newProject();
        auto* inFolder = s.addTrack (TrackKind::audio, -1, "In folder");
        auto* folder = inFolder != nullptr ? s.newFolderWith ({ inFolder }) : nullptr;
        s.save();
        const auto healthy = s.getFile();
        auto bad = healthy.getSiblingFile ("Wild IDs" + juce::String (te::editFileSuffix));
        constexpr juce::uint64 sane = 1000000000000000ull;
        int made = 0;
        bool wraps = false;
        if (auto xml = juce::parseXML (healthy); xml != nullptr && folder != nullptr)
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            const auto folderID = folder->itemID.toString();
            bool plugDone = false;
            std::function<void (juce::ValueTree)> each = [&] (juce::ValueTree v)
            {
                if (v.hasType (te::IDs::TRACK) && v[te::IDs::id].toString() == folderID)
                    { v.setProperty (te::IDs::id, "-999999999", nullptr); ++made; }
                if (v["obsFolder"].toString() == folderID)
                    { v.setProperty ("obsFolder", "-999999999", nullptr); ++made; }
                if (! plugDone && v.hasType (te::IDs::PLUGIN) && v[te::IDs::type].toString() == "volume")
                    { v.setProperty (te::IDs::id, "-1", nullptr); ++made; plugDone = true; }
                for (auto c : v) each (c);
            };
            each (tree);
            juce::uint64 top = 0;
            for (auto id : te::EditItemID::findAllIDs (tree)) top = juce::jmax (top, (juce::uint64) id.getRawID());
            wraps = top + 1 == 0;                         // (what the engine would count on from)
            bad.replaceWithText (tree.toXmlString());
        }
        const bool opened = s.open (bad);
        std::set<juce::uint64> ids;
        bool unique = true, inRange = true;
        auto all = [&]
        {
            ids.clear();
            auto note = [&] (te::EditItemID id)
            {
                if (! ids.insert ((juce::uint64) id.getRawID()).second) unique = false;
                if (! id.isValid() || (juce::uint64) id.getRawID() >= sane) inRange = false;
            };
            for (auto* t : s.tracks())
            {
                note (t->itemID);
                for (auto* p : t->pluginList.getPlugins()) note (p->itemID);
                for (auto* c : t->getClips()) note (c->itemID);
            }
            for (auto* p : s.edit().getMasterPluginList().getPlugins()) note (p->itemID);
            if (auto v = s.edit().getMasterVolumePlugin()) note (v->itemID);
        };
        bool keptFolder = false;
        auto more = [&] (const juce::String& name)
        {
            auto* t = s.addTrack (TrackKind::audio, -1, name);
            if (t != nullptr) s.importFile (writeTestWav (tmp.getChildFile ("wild-ids.wav"), 0.5, 0.2f), *t, {});
            if (t != nullptr) s.duplicateTrack (*t);
            s.addTrack (TrackKind::instrument, -1, name + " keys");
        };
        if (opened)
        {
            for (auto* t : s.tracks())
                if (t->getName() == "In folder")
                    if (auto* f = s.folderOf (*t)) keptFolder = Session::isFolder (*f);
            all();
            more ("After");
            all();
            s.save();
            const bool again = s.open (s.getFile());
            more ("Later");
            all();
            unique = unique && again;
        }
        check (made == 3 && wraps && opened && inRange && keptFolder && unique && s.tracks().size() == 8,
               "a damaged file where things have IDs that can't be (-1): they get real ones, the folder keeps its track, and everything made afterwards has an ID of its own");
        bad.deleteFile();
        check (s.open (back), "(back to the test project)");
    }

    // ---- recovery after a crash: the backup becomes the project, and saving after that goes to the project file
    {
        const auto proj = s.getFile();
        const double was = s.bpm();
        s.setBpm (151.0);                                  // a change that isn't saved
        Session::emergencySave();                          // what the crash handler does
        const bool backedUp = s.autosaveFile().existsAsFile();
        check (s.open (proj) && std::abs (s.bpm() - was) < 1e-9, "(started again: the saved project, without the change)");
        check (backedUp && s.openRecovered (proj) && std::abs (s.bpm() - 151.0) < 1e-9 && s.getFile() == proj, "the backup is recovered");
        s.setBpm (152.0);
        check (s.save(), "save after recovering");
        check (s.open (proj) && std::abs (s.bpm() - 152.0) < 1e-9, "after recovering, saving goes to the project file");
        s.setBpm (was);
        s.save();
        proj.withFileExtension ("before-recovery" + juce::String (te::editFileSuffix)).deleteFile();
    }

    // ---- a new version of a file (same name, same length, different sound) is imported as itself, not mistaken
    // for the one already in the project
    {
        tmp.getChildFile ("v1").createDirectory();
        tmp.getChildFile ("v2").createDirectory();
        auto v1 = writeTestWav (tmp.getChildFile ("v1").getChildFile ("bounce.wav"), 1.0, 0.1f);
        auto v2 = writeTestWav (tmp.getChildFile ("v2").getChildFile ("bounce.wav"), 1.0, 0.3f);
        auto* t = s.tracks().getFirst();
        auto* c1 = t != nullptr ? dynamic_cast<te::WaveAudioClip*> (s.importFile (v1, *t, te::TimePosition::fromSeconds (40.0))) : nullptr;
        auto* c2 = t != nullptr ? dynamic_cast<te::WaveAudioClip*> (s.importFile (v2, *t, te::TimePosition::fromSeconds (42.0))) : nullptr;
        auto* c3 = t != nullptr ? dynamic_cast<te::WaveAudioClip*> (s.importFile (v1, *t, te::TimePosition::fromSeconds (44.0))) : nullptr;
        check (v1.getSize() == v2.getSize() && c1 != nullptr && c2 != nullptr && c3 != nullptr
               && c1->getOriginalFile() != c2->getOriginalFile() && c2->getOriginalFile().hasIdenticalContentTo (v2)
               && c1->getOriginalFile().hasIdenticalContentTo (v1) && c3->getOriginalFile() == c1->getOriginalFile(),
               "a new version of a file with the same name and length is imported as itself (and the same file again isn't copied twice)");

        // a file that would run past the song's end is cut there, and one placed after the end isn't imported
        const auto end = s.songEnd();
        const int before = t != nullptr ? t->getClips().size() : 0;
        auto* late = t != nullptr ? s.importFile (v1, *t, end - te::TimeDuration::fromSeconds (0.25)) : nullptr;
        check (late != nullptr && std::abs ((late->getEditTimeRange().getEnd() - end).inSeconds()) < 1.0e-6,
               "a file imported just before the song's end is cut at the end");
        check (t != nullptr && s.importFile (v1, *t, end + te::TimeDuration::fromSeconds (1.0)) == nullptr && t->getClips().size() == before + 1,
               "a file placed after the song's end isn't imported");
        if (late != nullptr) late->removeFromParent();
        for (auto* c : { c1, c2, c3 }) if (c != nullptr) c->removeFromParent();
    }

    // ---- Save As: the project is the new file from then on. Saving goes there (the old file stays as it was),
    // and opened from its new folder it still finds its audio.
    {
        const auto oldFile = s.getFile();
        const auto oldText = oldFile.loadFileAsString();
        const double oldBpm = s.bpm();
        auto dir2 = tmp.getChildFile ("Saved as");
        dir2.deleteRecursively();
        dir2.createDirectory();
        const auto newFile = dir2.getChildFile ("Moved" + juce::String (te::editFileSuffix));
        check (s.saveAs (newFile) && newFile.existsAsFile() && s.getFile() == newFile, "Save As writes the new file");
        s.setBpm (133.0);
        check (s.save(), "save after Save As");
        check (oldFile.loadFileAsString() == oldText, "after Save As, saving leaves the old file as it was");
        const bool opened = s.open (newFile);
        check (opened && std::abs (s.bpm() - 133.0) < 1e-9, "after Save As, saving goes to the new file");
        int audio = 0, found = 0;
        for (auto* t : s.tracks())
            for (auto* c : t->getClips())
                if (auto* w = dynamic_cast<te::WaveAudioClip*> (c)) { ++audio; if (w->getOriginalFile().existsAsFile()) ++found; }
        check (audio > 0 && found == audio, "a project saved to another folder still finds its audio (" + juce::String (found) + " of " + juce::String (audio) + ")");
        check (s.open (oldFile) && std::abs (s.bpm() - oldBpm) < 1e-9, "the old project is still there, unchanged");
    }

    // ---- FX track and send
    {
        auto* fx = s.addTrack (TrackKind::fx);
        check (fx != nullptr && Session::kindOf (*fx) == TrackKind::fx && s.busOf (*fx) >= 0, "add an FX track with its own bus");
        auto* send = fx != nullptr ? s.addSend (*s.tracks()[0], *fx) : nullptr;
        check (send != nullptr && s.sendTo (*s.tracks()[0], s.busOf (*fx)) == send && std::abs (send->getGainDb() + 6.0f) < 0.1f, "add a send at -6 dB");
        check (Session::automationParams (*s.tracks()[0]).size() == 3, "automation: volume, pan and the send");
        check (Session::userPlugins (*fx).isEmpty() && Session::userPlugins (*s.tracks()[0]).size() == 1, "sends and returns are not listed as plugins");
    }

    // ---- automation: points on the volume
    {
        auto* vol = Session::automationParams (*s.tracks()[0])[0];
        auto& c = vol->getCurve();
        c.addPoint (te::TimePosition::fromSeconds (0.0), 0.2f, 0.0f);
        c.addPoint (te::TimePosition::fromSeconds (2.0), 0.8f, 0.0f);
        check (c.getNumPoints() == 2 && std::abs (c.getValueAt (te::TimePosition::fromSeconds (1.0)) - 0.5f) < 0.01f, "volume automation: straight line between points");
        c.removePoint (1);
        check (c.getNumPoints() == 1, "remove an automation point");
        c.clear();
    }

    // ---- copy / paste
    {
        auto before = s.tracks()[0]->getClips().size();
        s.copyClips ({ s.tracks()[0]->getClips().getFirst() });
        auto made = s.paste (te::TimePosition::fromSeconds (6.0), s.tracks()[0]);
        check (made.size() == 1 && s.tracks()[0]->getClips().size() == before + 1
               && std::abs (made[0]->getPosition().getStart().inSeconds() - 6.0) < 0.01, "copy and paste a clip at the playhead");
        made[0]->removeFromParent();
    }

    // ---- tempo changes along the song
    {
        s.setTempoMark (32.0, 150.0, 7, 8);
        auto marks = s.tempoMarks();
        check (marks.size() == 2 && std::abs (marks[1].beat - 32.0) < 1e-6 && std::abs (marks[1].bpm - 150.0) < 1e-6 && marks[1].num == 7 && marks[1].den == 8,
               "add a tempo + signature change at bar 9");
        s.removeTempoMark (32.0);
        check (s.tempoMarks().size() == 1, "remove it again");

        // moved to another bar, a change lands on that bar, also when it changes the time signature (which makes
        // the bars after it shorter or longer)
        const auto base = s.tempoMarks()[0];
        const double barLen = base.num * 4.0 / base.den;
        const int otherNum = base.num == 3 ? 5 : 3;
        s.setTempoMark (4.0 * barLen, base.bpm, otherNum, base.den);          // from bar 5 on: another time signature
        auto& seq = s.edit().tempoSequence;
        te::tempo::BarsAndBeats nine;
        nine.bars = 8;
        const double withItInPlace = seq.toBeats (nine).inBeats();            // (where bar 9 seems to be while the change is still at bar 5)
        const double moved = s.moveTempoMark (4.0 * barLen, 9);
        auto after = s.tempoMarks();
        const auto where = seq.toBarsAndBeats (seq.toTime (te::BeatPosition::fromBeats (moved)));
        check (std::abs (withItInPlace - 8.0 * barLen) > 0.5 && after.size() == 2 && std::abs (after[1].beat - moved) < 1e-6 && std::abs (moved - 8.0 * barLen) < 1e-6
               && where.bars == 8 && std::abs (where.beats.inBeats()) < 1e-6 && after[1].num == otherNum,
               "a tempo change moved to bar 9 starts at bar 9, with its time signature (it's at beat " + juce::String (moved, 2)
                   + ", bar " + juce::String (where.bars + 1) + ")");
        s.removeTempoMark (moved);
        check (s.tempoMarks().size() == 1, "(and it's removed again)");
    }

    // ---- export: one mixed FLAC, and one WAV per track
    {
        Session::ExportOptions o;
        o.file = tmp.getChildFile ("mix");
        o.format = "FLAC";
        o.bitDepth = 24;
        auto files = s.exportAudio (o);
        check (files.size() == 1 && juce::File (files[0]).getSize() > 1000, "export a FLAC mix");
        o.format = "WAV";
        o.perTrack = true;
        o.file = tmp.getChildFile ("stems");
        files = s.exportAudio (o);
        check (files.size() == 2, "export one WAV per track (" + juce::String (files.size()) + ")");
        // two tracks with the same name: each still gets its own file
        if (s.tracks().size() >= 2)
        {
            const auto n0 = s.tracks()[0]->getName(), n1 = s.tracks()[1]->getName();
            s.tracks()[1]->setName (n0);
            o.file = tmp.getChildFile ("same names");
            files = s.exportAudio (o);
            check (files.size() == 2 && files[0] != files[1] && juce::File (files[0]).existsAsFile() && juce::File (files[1]).existsAsFile(),
                   "two tracks with the same name are exported to two files (" + files.joinIntoString (", ") + ")");
            s.tracks()[1]->setName (n1);
        }
    }

    // ---- render the song to a file and make sure there is sound in it
    auto out = tmp.getChildFile ("render.wav");
    auto ok = te::Renderer::renderToFile (s.edit(), out, false);
    float peak = 0;
    if (auto reader = std::unique_ptr<juce::AudioFormatReader> (juce::WavAudioFormat().createReaderFor (out.createInputStream().release(), true)))
    {
        juce::AudioBuffer<float> b ((int) reader->numChannels, (int) reader->lengthInSamples);
        reader->read (&b, 0, (int) reader->lengthInSamples, 0, true, true);
        peak = b.getMagnitude (0, b.getNumSamples());
    }
    check (ok && out.existsAsFile() && peak > 0.05f, "render to WAV has sound (peak " + juce::String (peak, 2) + ")");

    // hits: guitar-like plucks at known times (overlapping, some quiet, some 83 ms apart), a slow swell
    // that must NOT count, and a little noise underneath
    {
        const double sr = 48000.0;
        const double times[] = { 0.5, 0.75, 1.0, 1.125, 1.25, 1.5, 2.0, 2.0833, 2.1667, 2.25, 3.0 };
        const float amps[]   = { 0.8f, 0.5f, 0.9f, 0.3f, 0.6f, 0.7f, 0.9f, 0.4f, 0.4f, 0.8f, 0.6f };
        juce::AudioBuffer<float> b (1, (int) (4.2 * sr));
        juce::Random rnd (7);
        for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, (rnd.nextFloat() - 0.5f) * 0.002f);
        for (int n = 0; n < 11; ++n)
        {
            const float f0 = 82.4f * (1.0f + (float) (n % 5) * 0.25f);
            for (int i = 0; i < (int) (0.9 * sr); ++i)
            {
                auto idx = (int) (times[n] * sr) + i;
                if (idx >= b.getNumSamples()) break;
                const float t = (float) (i / sr);
                float v = 0.0f;
                for (int h = 1; h <= 6; ++h) v += std::sin (juce::MathConstants<float>::twoPi * f0 * (float) h * t) / (float) h;
                if (t < 0.004f) v += (rnd.nextFloat() - 0.5f) * 2.0f;                    // the pick
                b.addSample (0, idx, amps[n] * 0.4f * v * std::exp (-t / 0.25f));
            }
        }
        for (int i = 0; i < (int) (0.5 * sr); ++i)                                         // a swell, not a hit
        {
            const float t = (float) (i / sr);
            b.addSample (0, (int) (3.4 * sr) + i, 0.3f * (t / 0.5f) * std::sin (juce::MathConstants<float>::twoPi * 196.0f * t));
        }

        juce::MemoryBlock mb;
        {
            juce::WavAudioFormat wav;
            auto* stream = new juce::MemoryOutputStream (mb, false);
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (stream, sr, 1, 24, {}, 0));
            if (w != nullptr) w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            else delete stream;
        }
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (new juce::MemoryInputStream (mb, false), true));
        HitFinder::Hits found;
        if (reader != nullptr) found = HitFinder::findHits (*reader);
        int matched = 0;
        double worst = 0.0;
        for (auto t : times)
        {
            double best = 1.0;
            for (auto h : found) best = std::min (best, std::abs (h - t));
            if (best < 0.003) ++matched;
            worst = std::max (worst, best);
        }
        { juce::String l ("hits found:"); for (auto h : found) l << " " << juce::String (h, 4); say (l); }
        check (matched == 11, "hits: all 11 plucks found (" + juce::String (matched) + "), worst " + juce::String (worst * 1000.0, 2) + " ms off");
        check (found.size() == 11, "hits: nothing else counted as a hit (" + juce::String ((int) found.size()) + " found)");

        // waveforms: lowest, highest and RMS of every 64 samples, as the samples really are; kept on disk
        std::unique_ptr<juce::AudioFormatReader> r2 (wav.createReaderFor (new juce::MemoryInputStream (mb, false), true));
        WavePeaks::Peaks p;
        if (r2 != nullptr) p = WavePeaks::compute (*r2);
        const int len = b.getNumSamples(), bin = WavePeaks::Peaks::fineBin;
        bool shape = p.length == len && p.channels == 1 && p.bins (false) == (len + bin - 1) / bin
                     && p.bins (true) == (p.bins (false) + 31) / 32;
        float off = 0.0f;
        for (int k = 0; shape && k < p.bins (false); ++k)
        {
            float lo = 1.0f, hi = -1.0f;
            double sq = 0.0;
            for (int i = k * bin; i < std::min (len, (k + 1) * bin); ++i)
            {
                const float v = b.getSample (0, i);
                lo = std::min (lo, v); hi = std::max (hi, v); sq += (double) v * v;
            }
            const float rms = (float) std::sqrt (sq / (std::min (len, (k + 1) * bin) - k * bin));
            const auto* d = &p.fine[(size_t) (k * 3)];
            off = std::max ({ off, std::abs (d[0] / 32767.0f - lo), std::abs (d[1] / 32767.0f - hi), std::abs (d[2] / 32767.0f - rms) });
        }
        check (shape && off < 3.0f / 32767.0f, "waveform: lowest, highest and RMS match the samples (off by "
                                               + juce::String (off * 32767.0f, 2) + "/32767)");
        auto pf = tmp.getChildFile ("test.peaks");
        WavePeaks::Peaks back;
        check (WavePeaks::save (p, "file|1|2", pf) && WavePeaks::load (back, "file|1|2", pf) && back.fine == p.fine
               && back.coarse == p.coarse && back.length == p.length && back.sampleRate == p.sampleRate, "waveform: saved and read back the same");
        check (! WavePeaks::load (back, "file|1|3", pf), "waveform: a file that changed isn't drawn from its old save");

        // drawn in pieces (a playhead strip, a selection redrawn) it looks exactly like drawn whole, at every zoom and
        // on a scaled screen (no seams where the pieces meet)
        {
            auto noisy = tmp.getChildFile ("noisy.wav");
            {
                juce::Random rnd (3);
                juce::AudioBuffer<float> nb (1, 48000 * 4);
                for (int i = 0; i < nb.getNumSamples(); ++i)
                    nb.setSample (0, i, (rnd.nextFloat() * 2.0f - 1.0f) * 0.6f * (0.2f + 0.8f * (float) std::abs (std::sin (i / 9000.0))));
                noisy.deleteFile();
                std::unique_ptr<juce::OutputStream> out (noisy.createOutputStream());
                if (auto w = std::unique_ptr<juce::AudioFormatWriter> (juce::WavAudioFormat().createWriterFor (out.get(), 48000.0, 1, 16, {}, 0)))
                {
                    out.release();
                    w->writeFromAudioSampleBuffer (nb, 0, nb.getNumSamples());
                }
            }
            WavePeaks wp (tmp.getChildFile ("peakcache"));
            bool same = false;
            juce::String where;
            for (int i = 0; i < 500 && ! same; ++i)
            {
                same = wp.peaksFor (noisy) != nullptr;
                if (! same) juce::Thread::sleep (10);
            }
            if (! same) where << " the waveform wasn't worked out";
            for (float scale : { 1.0f, 1.25f, 1.5f })
                for (double secs : { 4.0, 1.0, 0.08 })              // the stored levels (coarse, fine) and straight from the file
                {
                    const int w = 600, h = 80;
                    Waveform::Style st;
                    st.split = false;
                    auto paint = [&] (std::initializer_list<std::pair<int, int>> pieces)
                    {
                        juce::Image img (juce::Image::ARGB, (int) std::ceil (w * scale), (int) std::ceil (h * scale), true, juce::SoftwareImageType());
                        juce::Graphics g (img);
                        g.addTransform (juce::AffineTransform::scale (scale));
                        for (auto [x0, x1] : pieces)
                        {
                            juce::Graphics::ScopedSaveState s (g);
                            g.reduceClipRegion (x0, 0, x1 - x0, h);
                            Waveform::draw (g, { 0, 0, w, h }, wp, noisy, 0.0, secs, 1.0f, st);
                        }
                        return img;
                    };
                    auto whole = paint ({ { 0, w } }), pieces = paint ({ { 0, 173 }, { 173, 401 }, { 401, 600 } });
                    // (the screen pixel a piece's edge cuts through is drawn by both pieces here, so it's left out
                    // on scaled screens; and edges are smoothed, so a level or two either way is the same picture)
                    auto cut = [scale] (int x) { return std::abs (x * scale - std::round (x * scale)) > 0.001f; };
                    int differ = 0;
                    for (int y = 0; y < whole.getHeight(); ++y)
                        for (int x = 0; x < whole.getWidth(); ++x)
                        {
                            bool edge = false;
                            for (int b : { 173, 401 })
                                if (cut (b) && x == (int) std::floor (b * scale)) edge = true;
                            const auto p = whole.getPixelAt (x, y), q = pieces.getPixelAt (x, y);
                            const int d = std::max ({ std::abs (p.getRed() - q.getRed()), std::abs (p.getGreen() - q.getGreen()),
                                                        std::abs (p.getBlue() - q.getBlue()), std::abs (p.getAlpha() - q.getAlpha()) });
                            if (! edge && d > 4 && ++differ <= 3)
                                where << " [" << x << "," << y << "]";
                        }
                    if (differ > 0) { same = false; where << " " << juce::String (scale) << "x/" << juce::String (secs) << "s: " << differ; }
                }
            check (same, "waveform: drawn in pieces it looks exactly like drawn whole" + (where.isEmpty() ? juce::String() : " (pixels off:" + where + ")"));
        }
    }

    // ---- the browser's groups, for plugins people really have
    {
        struct Case { const char* name; const char* maker; const char* category; bool inst; const char* group; };
        const Case cases[] = {
            { "Archetype Gojira", "Neural DSP", "Fx|Distortion", false, "Amp & cab" },
            { "Archetype Nolly X", "Neural DSP", "Fx", false, "Amp & cab" },
            { "AmpliTube 5", "IK Multimedia", "Fx", false, "Amp & cab" },
            { "TONEX", "IK Multimedia", "Fx|Distortion", false, "Amp & cab" },
            { "FabFilter Pro-Q 3", "FabFilter", "Fx|EQ", false, "EQ & filter" },
            { "FabFilter Pro-C 2", "FabFilter", "Fx", false, "Dynamics" },
            { "FabFilter Pro-L 2", "FabFilter", "Fx", false, "Dynamics" },
            { "Linear Phase EQ", "Acme", "Fx", false, "EQ & filter" },
            { "ValhallaVintageVerb", "Valhalla DSP, LLC", "Fx|Reverb", false, "Reverb" },
            { "ValhallaDelay", "Valhalla DSP, LLC", "Fx", false, "Delay" },
            { "ValhallaSpaceModulator", "Valhalla DSP, LLC", "Fx", false, "Modulation" },
            { "ValhallaSupermassive", "Valhalla DSP, LLC", "Fx", false, "Reverb" },
            { "EchoBoy", "Soundtoys", "Fx", false, "Delay" },
            { "Decapitator", "Soundtoys", "Fx", false, "Drive" },
            { "MicroShift", "Soundtoys", "Fx", false, "Stereo" },
            { "Little AlterBoy", "Soundtoys", "Fx", false, "Pitch" },
            { "Sample Delay", "Acme", "Fx", false, "Delay" },
            { "Unique Tool", "Acme", "Fx", false, "Other" },
            { "Ozone 11 Maximizer", "iZotope", "Fx", false, "Mastering" },
            { "Youlean Loudness Meter 2", "Youlean", "Fx|Analyzer", false, "Meters & tools" },
            { "TSE 808", "TSE Audio", "Fx", false, "Drive" },
            { "IRIS", "Obsidian", "Fx|EQ", false, "EQ & filter" },
            { "Vulcan", "Obsidian", "Fx", false, "Amp & cab" },
            { "Sanguis", "Obsidian", "Fx", false, "Pitch" },
            { "Odin II", "Solemn Tones", "Instrument", true, "Guitar & bass" },
            { "Superior Drummer 3", "Toontrack", "Instrument|Drum", true, "Drums" },
            { "Serum", "Xfer Records", "Instrument|Synth", true, "Synths" },
            { "Keyscape", "Spectrasonics", "Instrument", true, "Keys & piano" },
            { "Kontakt 7", "Native Instruments", "Instrument|Sampler", true, "Samplers" },
            { "Phase Plant", "Kilohearts", "Instrument", true, "Synths" },
        };
        juce::StringArray wrong;
        for (auto& c : cases)
            if (auto got = PluginKinds::of (c.name, c.maker, c.category, c.inst).group; got != c.group)
                wrong.add (juce::String (c.name) + " -> " + got + " (should be " + c.group + ")");
        check (wrong.isEmpty(), "browser groups: " + juce::String ((int) std::size (cases)) + " real plugins in the right group" + (wrong.isEmpty() ? juce::String() : ": " + wrong.joinIntoString ("; ")));
        check (PluginKinds::name ("FabFilter Pro-Q 3", "FabFilter") == "Pro-Q 3" && PluginKinds::maker ("Valhalla DSP, LLC") == "Valhalla DSP"
               && PluginKinds::name ("ValhallaDelay", "Valhalla DSP, LLC") == "ValhallaDelay" && PluginKinds::name ("TSE 808", "TSE Audio") == "TSE 808", "browser: names without the maker in front, makers without LLC");
    }

    // ---- the metronome's own sounds are in place (a click, and a higher note on beat 1)
    {
        juce::File acc (engine.getPropertyStorage().getProperty (te::SettingID::clickTrackSampleBig).toString()),
                   clk (engine.getPropertyStorage().getProperty (te::SettingID::clickTrackSampleSmall).toString());
        check (acc.getFileName() == "accent-2.wav" && clk.getFileName() == "click-2.wav" && acc.getSize() > 1000 && clk.getSize() > 1000,
               "metronome: the click and the accent sounds are set");
    }

    // ---- a plugin that froze or crashed the app while loading: named in the note at the next start
    {
        auto dir = tmp.getChildFile ("guard");
        dir.createDirectory();
        juce::PropertiesFile::Options o;
        o.applicationName = "guardtest";
        o.filenameSuffix = ".settings";
        juce::PropertiesFile gp (dir.getChildFile ("guard.settings"), o);
        juce::PluginDescription d;
        d.name = "Stuck Amp";
        d.pluginFormatName = "VST3";
        d.fileOrIdentifier = "C:\\Plugins\\Stuck Amp.vst3";
        d.uniqueId = 1234;
        gp.setValue ("stuckPlugins", "VST3-Old-1-2");
        check (PluginGuard::setup (dir, gp).isEmpty() && ! gp.containsKey ("stuckPlugins"), "plugin guard: nothing at first (and the old ask-first list is gone)");
        {
            PluginGuard::Loading ok (d);
            check (dir.getChildFile ("Loading plugin.txt").existsAsFile(), "plugin guard: a loading plugin is written down");
        }
        check (! dir.getChildFile ("Loading plugin.txt").existsAsFile(), "plugin guard: a load that finished is forgotten");
        auto* hung = new PluginGuard::Loading (d);              // the app stopped during this load: no destructor
        juce::ignoreUnused (hung);
        const auto name = PluginGuard::setup (dir, gp);       // the next start
        check (name == "Stuck Amp" && ! dir.getChildFile ("Loading plugin.txt").existsAsFile() && ! gp.containsKey ("stuckPlugins"),
               "plugin guard: the plugin that was loading when the app stopped is named once, and nothing asks before loading it");
        delete hung;
        PluginGuard::markerFile() = juce::File();
    }

    // ---- recordings named after their track and take: "Left guitar: 32"
    {
        s.getFile().getParentDirectory().deleteRecursively();
        s.newProject();
        auto* t = s.addTrack (TrackKind::audio, -1, "Left guitar");
        auto wav = writeTestWav (tmp.getChildFile ("take.wav"), 0.5);
        if (t != nullptr)
        {
            // a part from before (an older project): its number is where the count goes on from
            if (auto* old = s.importFile (wav, *t, {})) old->setName ("Left guitar Recording 5");
            auto record = [&] (double at)                            // what the engine leaves after a take
            {
                std::set<te::EditItemID> before;
                for (auto* c : t->getClips()) before.insert (c->itemID);
                auto* c = s.importFile (wav, *t, te::TimePosition::fromSeconds (at));
                if (c != nullptr) c->setName ("Left guitar Recording 1");
                s.nameTakes (before);
                return c;
            };
            auto* a = record (2.0);
            auto* b = record (4.0);
            check (a != nullptr && b != nullptr && a->getName() == "Left guitar: 6" && b->getName() == "Left guitar: 7",
                   "recordings: named after the track and take (" + (a != nullptr ? a->getName() : juce::String()) + ")");
            b->removeFromParent();
            auto* c = record (6.0);
            check (c != nullptr && c->getName() == "Left guitar: 8", "recordings: a deleted take's number isn't given again");
            std::set<te::EditItemID> all;
            for (auto* x : t->getClips()) all.insert (x->itemID);
            auto* imported = s.importFile (wav, *t, te::TimePosition::fromSeconds (8.0));
            s.nameTakes (all);
            check (imported != nullptr && ! imported->getName().contains (":"), "recordings: an imported file keeps its name");
            s.renameTrack (*t, "Lead");
            check (c != nullptr && c->getName() == "Lead: 8", "recordings: renaming the track renames its takes");
        }
        else
            check (false, "a track for the takes test");
    }

    // ---- a stereo track: sound on one side only is heard in the middle; real stereo stays stereo
    {
        s.getFile().getParentDirectory().deleteRecursively();
        s.newProject();
        auto* a = s.addTrack (TrackKind::audio);
        auto play = [&] (const juce::File& wav, float& l, float& r, float& diff)
        {
            l = r = diff = 0;
            for (auto* c : a->getClips()) c->removeFromParent();
            s.importFile (wav, *a, {});
            auto f = tmp.getChildFile ("centre.wav");
            f.deleteFile();
            Session::ExportOptions eo;
            eo.file = f;
            eo.tailSeconds = 0.0;
            if (! s.exportAudio (eo).isEmpty())
                if (auto reader = std::unique_ptr<juce::AudioFormatReader> (juce::WavAudioFormat().createReaderFor (f.createInputStream().release(), true)))
                {
                    juce::AudioBuffer<float> b ((int) reader->numChannels, (int) reader->lengthInSamples);
                    reader->read (&b, 0, (int) reader->lengthInSamples, 0, true, true);
                    const int from = juce::jmin (b.getNumSamples(), 4800);    // after its first 0.1 s (it listens for a moment)
                    l = b.getMagnitude (0, from, b.getNumSamples() - from);
                    r = b.getNumChannels() > 1 ? b.getMagnitude (1, from, b.getNumSamples() - from) : 0.0f;
                    if (b.getNumChannels() > 1)
                        for (int i = from; i < b.getNumSamples(); ++i)
                            diff = juce::jmax (diff, std::abs (b.getSample (0, i) - b.getSample (1, i)));
                }
        };
        if (a != nullptr)
        {
            s.setStereo (*a, true);
            float l, r, d;
            play (writeStereoWav (tmp.getChildFile ("left-only.wav"), 1.0, 0.1f, 0.0f, false), l, r, d);
            say ("stereo track, sound on the left only: left " + juce::String (l, 3) + ", right " + juce::String (r, 3));
            check (l > 0.09f && d < 1.0e-4f, "a stereo track: sound on one side only plays in the middle");
            play (writeStereoWav (tmp.getChildFile ("wide.wav"), 1.0, 0.1f, 0.08f, true), l, r, d);
            say ("stereo track, real stereo: left " + juce::String (l, 3) + ", right " + juce::String (r, 3) + ", differ by " + juce::String (d, 3));
            check (std::abs (l - 0.1f) < 0.005f && std::abs (r - 0.08f) < 0.005f && d > 0.05f, "a stereo track: real stereo stays as it is");
        }
        else
            check (false, "a track for the centre test");
    }

    // ---- what you hear: mono, the faders' +12 dB, solo, and projects from before the +12 dB faders
    {
        s.getFile().getParentDirectory().deleteRecursively();
        s.newProject();
        auto tone = writeTestWav (tmp.getChildFile ("mono-tone.wav"), 1.0, 0.1f);      // one channel, peak 0.1 (room for +12 dB)
        auto* a = s.addTrack (TrackKind::audio);
        if (a != nullptr) s.importFile (tone, *a, {});
        struct Levels { float l = 0, r = 0, diff = 0; };     // diff: the biggest difference between left and right
        auto render = [&] (const juce::String& name)
        {
            Levels lv;
            s.edit().updateMuteSoloStatuses();       // (the engine does this a moment after a mute or solo by itself)
            auto f = tmp.getChildFile (name + ".wav");
            f.deleteFile();                          // a silent render may write nothing: never read an old file
            // the way Export renders (the engine's quick render-everything ignores mute)
            Session::ExportOptions eo;
            eo.file = f;
            eo.tailSeconds = 0.0;
            if (! s.exportAudio (eo).isEmpty())
                if (auto reader = std::unique_ptr<juce::AudioFormatReader> (juce::WavAudioFormat().createReaderFor (f.createInputStream().release(), true)))
                {
                    juce::AudioBuffer<float> b ((int) reader->numChannels, (int) reader->lengthInSamples);
                    reader->read (&b, 0, (int) reader->lengthInSamples, 0, true, true);
                    lv.l = b.getMagnitude (0, 0, b.getNumSamples());
                    lv.r = b.getNumChannels() > 1 ? b.getMagnitude (1, 0, b.getNumSamples()) : 0.0f;
                    if (b.getNumChannels() > 1)
                        for (int i = 0; i < b.getNumSamples(); ++i)
                            lv.diff = juce::jmax (lv.diff, std::abs (b.getSample (0, i) - b.getSample (1, i)));
                }
            return lv;
        };
        auto near = [] (float x, float want) { return std::abs (x - want) < want * 0.02f; };
        if (a != nullptr)
        {
            check (! s.isStereo (*a) && std::abs (s.volumeDb (a)) < 0.01f && std::abs (Headroom::posFromDb (0.0f) - 0.75f) < 1e-6f,
                   "a new track: mono, at 0 dB (three quarters up the fader)");
            auto mono = render ("mono");
            say ("mono track, mono file: left " + juce::String (mono.l, 3) + ", right " + juce::String (mono.r, 3));
            check (near (mono.l, mono.r) && near (mono.l, 0.1f), "mono: the one input plays on both sides, at full level");
            s.setStereo (*a, true);
            auto st = render ("stereo");
            say ("stereo track, mono file: left " + juce::String (st.l, 3) + ", right " + juce::String (st.r, 3));
            check (near (st.l, mono.l) && near (st.r, mono.r), "stereo: a mono file sounds the same");

            // a stereo plugin (the built-in reverb) on a mono track: still one channel, like Cubase; on a stereo track: wide
            if (auto rev = s.addBuiltIn (*a, "reverb"))
            {
                auto wide = render ("reverb-stereo");
                s.setStereo (*a, false);
                auto& pl = a->pluginList;
                int monoAt = -1;
                for (int i = 0; i < pl.size(); ++i) if (dynamic_cast<MonoPlugin*> (pl[i])) monoAt = i;
                auto narrow = render ("reverb-mono");
                say ("reverb: stereo track left/right differ by " + juce::String (wide.diff, 4) + ", mono track by " + juce::String (narrow.diff, 6));
                check (pl.indexOf (rev.get()) < monoAt && wide.diff > 0.001f && narrow.diff < 1.0e-6f && narrow.l > 0.05f,
                       "mono is mono all the way: a stereo plugin on a mono track plays one channel");
                rev->deleteFromParent();
            }
            s.setStereo (*a, false);

            s.setVolumeDb (a, 12.0f);
            auto loud = render ("loud");
            check (std::abs (s.volumeDb (a) - 12.0f) < 0.01f && near (loud.l, mono.l * juce::Decibels::decibelsToGain (12.0f)), "the fader goes to +12 dB, and it plays 12 dB louder");
            s.setVolumeDb (a, -100.0f);
            check (render ("silent").l < 1.0e-5f, "the bottom of the fader is silent");
            s.setVolumeDb (a, 0.0f);

            // solo: the soloed track sounds exactly the same, effects it sends to included
            if (auto* fx = s.addTrack (TrackKind::fx))
            {
                s.addBuiltIn (*fx, "reverb");
                s.addSend (*a, *fx);
                auto* other = s.addTrack (TrackKind::audio);
                if (other != nullptr) s.importFile (tone, *other, {});
                if (other != nullptr) other->setMute (true);
                auto open = render ("unsoloed");
                a->setSolo (true);
                auto solo = render ("soloed");
                a->setSolo (false);
                say ("solo: " + juce::String (solo.l, 3) + " / " + juce::String (solo.r, 3) + ", without: " + juce::String (open.l, 3) + " / " + juce::String (open.r, 3));
                check (open.l > mono.l * 1.01f && near (solo.l, open.l) && near (solo.r, open.r), "solo keeps the sound the same (its reverb send too)");
                // mute: the track is silent, its reverb send too (only its own sound goes; nothing else's)
                a->setMute (true);
                auto muted = render ("muted");
                a->setMute (false);
                say ("mute: " + juce::String (muted.l, 6) + " / " + juce::String (muted.r, 6));
                check (muted.l < 1.0e-5f && muted.r < 1.0e-5f, "a muted track is silent, its send to an FX track too");
                // another track soloed: this one is silent, its send too
                if (other != nullptr)
                {
                    other->setMute (false);
                    other->setSolo (true);
                    auto byOther = render ("other soloed");
                    other->setSolo (false);
                    other->setMute (true);
                    auto alone = render ("other alone");
                    say ("other soloed: " + juce::String (byOther.l, 4) + ", that track alone would be about " + juce::String (mono.l, 4));
                    check (byOther.l < mono.l * 1.01f && byOther.l > mono.l * 0.5f && near (alone.l, open.l),
                           "soloing another track silences this one and its send (only the soloed track is heard)");
                }
            }

            // a project saved before the +12 dB faders: its volumes and their automation play the same
            if (auto* vp = a->getVolumePlugin())
            {
                for (auto* p : a->pluginList.getPlugins())
                    if (dynamic_cast<HeadroomPlugin*> (p) != nullptr) { p->deleteFromParent(); break; }
                vp->setVolumeDb (-3.0f);                                          // an old project: -3 dB
                vp->volParam->getCurve().addPoint (te::TimePosition::fromSeconds (0.5), te::decibelsToVolumeFaderPosition (-10.0f), 0.0f);
                s.save();
                const auto f = s.getFile();
                s.open (f);
                auto* back = s.tracks().isEmpty() ? nullptr : s.tracks()[0];
                bool stage = false;
                if (back != nullptr)
                    for (auto* p : back->pluginList.getPlugins())
                        if (dynamic_cast<HeadroomPlugin*> (p) != nullptr) stage = true;
                auto* bv = back != nullptr ? back->getVolumePlugin() : nullptr;
                const float pointDb = bv != nullptr && bv->volParam->getCurve().getNumPoints() > 0
                                        ? Headroom::shownFromEngine (te::volumeFaderPositionToDB (bv->volParam->getCurve().getPointValue (0))) : 0.0f;

                const float setting = bv != nullptr ? Headroom::shownFromEngine (te::volumeFaderPositionToDB (bv->volParam->getCurrentExplicitValue())) : 0.0f;
                check (stage && std::abs (setting + 3.0f) < 0.02f && std::abs (pointDb + 10.0f) < 0.05f,
                       "an older project keeps its volumes (-3 dB) and its automation (-10 dB)");
            }

            // ---- a take a mono track recorded from a stereo pair of inputs holds both inputs: it plays only its own
            // (what nameTakes sets on such a take)
            {
                s.newProject();
                auto* t = s.addTrack (TrackKind::audio);
                auto both = writeStereoWav (tmp.getChildFile ("both-inputs.wav"), 1.0, 0.1f, 0.3f, true);
                auto* w = t != nullptr ? dynamic_cast<te::WaveAudioClip*> (s.importFile (both, *t, {})) : nullptr;
                if (w != nullptr)
                {
                    s.setStereo (*t, false);                 // (the import made the track stereo)
                    auto mixed = render ("both inputs");
                    w->setLeftChannelActive (false);
                    w->setRightChannelActive (true);
                    auto own = render ("own input");
                    say ("a take with both inputs: mixed " + juce::String (mixed.l, 3) + ", its own input only " + juce::String (own.l, 3) + " / " + juce::String (own.r, 3));
                    check (near (own.l, 0.3f) && near (own.r, 0.3f) && mixed.l < 0.25f,
                           "a take holding both inputs of a pair plays only the track's own input, on both sides");
                }
                else
                    check (false, "import for the shared-pair take test");
            }

            // ---- folders: a track in a folder plays through it, so the folder's fader and mute set it; solo still works
            {
                s.newProject();
                auto* t1 = s.addTrack (TrackKind::audio);
                auto* t2 = s.addTrack (TrackKind::audio);
                if (t1 != nullptr && t2 != nullptr)
                {
                    s.importFile (tone, *t1, {});
                    s.importFile (tone, *t2, {});
                    t2->setMute (true);
                    auto base = render ("folder-none");
                    t1->setMute (true);
                    check (render ("folder-both-muted").l < 1.0e-5f, "muted tracks are silent");
                    t1->setMute (false);
                    auto* folder = s.newFolderWith ({ t1 });
                    const auto order = s.tracks();
                    check (folder != nullptr && s.folderOf (*t1) == folder && t1->getOutput().getDestinationTrack() == folder
                           && s.tracksIn (*folder).size() == 1 && order.indexOf (folder) + 1 == order.indexOf (t1),
                           "a track goes into a new folder, right under it");
                    if (folder != nullptr)
                    {
                        auto* other = s.addTrack (TrackKind::folder);
                        check (folder->getColour().getAlpha() == 255 && other != nullptr && other->getColour().getAlpha() == 255
                               && other->getColour() != folder->getColour(), "each new folder gets a colour of its own");
                        if (other != nullptr) s.deleteTrack (*other);
                        auto in = render ("folder-in");
                        check (near (in.l, base.l), "in a folder it sounds the same");
                        {
                            // one file per track: a track in a folder still gets its own sound (not silence)
                            Session::ExportOptions eo;
                            eo.file = tmp.getChildFile ("stems.wav");
                            eo.tailSeconds = 0.0;
                            eo.perTrack = true;
                            auto files = s.exportAudio (eo);
                            float peak = 0.0f;
                            juce::String names;
                            for (auto& path : files)
                            {
                                names << juce::File (path).getFileName() << " ";
                                if (! path.contains (t1->getName())) continue;
                                if (auto reader = std::unique_ptr<juce::AudioFormatReader> (juce::WavAudioFormat().createReaderFor (juce::File (path).createInputStream().release(), true)))
                                {
                                    juce::AudioBuffer<float> b ((int) reader->numChannels, (int) reader->lengthInSamples);
                                    reader->read (&b, 0, (int) reader->lengthInSamples, 0, true, true);
                                    peak = b.getMagnitude (0, b.getNumSamples());
                                }
                            }
                            check (near (peak, base.l), "one file per track: a track in a folder has its sound (" + names.trim() + ", peak " + juce::String (peak, 3) + ")");
                        }
                        s.setVolumeDb (folder, -6.0f);
                        auto down = render ("folder-down");

                        check (near (down.l, base.l * juce::Decibels::decibelsToGain (-6.0f)), "the folder's fader sets the tracks in it");
                        s.setVolumeDb (folder, 0.0f);
                        folder->setMute (true);
                        check (render ("folder-muted").l < 1.0e-5f, "muting the folder mutes the tracks in it");
                        folder->setMute (false);
                        t2->setMute (false);
                        t1->setSolo (true);
                        auto soloIn = render ("folder-solo-in");
                        t1->setSolo (false);
                        folder->setSolo (true);
                        auto soloFolder = render ("folder-solo");
                        folder->setSolo (false);
                        t2->setMute (true);
                        check (near (soloIn.l, base.l) && near (soloFolder.l, base.l), "solo a track in a folder, or the folder: it plays, the rest doesn't");
                        s.setFolded (*folder, true);
                        check (s.isFolded (*folder), "a folder folds");
                        s.takeOutOfFolder (*t1);
                        const bool out = s.folderOf (*t1) == nullptr && t1->getOutput().getDestinationTrack() == nullptr;
                        s.undo();
                        check (out && s.folderOf (*t1) == folder && t1->getOutput().getDestinationTrack() == folder, "take a track out of its folder, and undo it");

                        check (s.save() && s.open (s.getFile()), "save and reopen with a folder");
                        auto tr = s.tracks();
                        te::AudioTrack* f2 = nullptr, *c2 = nullptr;
                        for (auto* t : tr) { if (Session::kindOf (*t) == TrackKind::folder) f2 = t; else if (s.folderOf (*t) != nullptr) c2 = t; }
                        check (f2 != nullptr && c2 != nullptr && s.isFolded (*f2) && c2->getOutput().getDestinationTrack() == f2,
                               "folders, what's in them and folding survive save/open");
                        if (f2 != nullptr && c2 != nullptr)
                        {
                            s.deleteTrack (*f2);
                            check (s.folderOf (*c2) == nullptr && c2->getOutput().getDestinationTrack() == nullptr && s.tracks().contains (c2),
                                   "removing a folder keeps its tracks (they play on their own again)");
                        }
                    }
                }
                {
                    // moving tracks: up, down, into a folder and out, a folder with its tracks; undo
                    s.newProject();
                    auto* a = s.addTrack (TrackKind::audio, -1, "A");
                    auto* b = s.addTrack (TrackKind::audio, -1, "B");
                    auto* c = s.addTrack (TrackKind::audio, -1, "C");
                    auto names = [&] { juce::StringArray n; for (auto* t : s.tracks()) n.add (t->getName()); return n.joinIntoString (","); };
                    if (a != nullptr && b != nullptr && c != nullptr)
                    {
                        s.moveTrack (*c, nullptr, false);
                        check (names() == "C,A,B", "move a track to the top (" + names() + ")");
                        s.moveTrack (*c, b, false);
                        check (names() == "A,B,C", "move it to the bottom (" + names() + ")");
                        auto* f = s.newFolderWith ({ a });
                        if (f != nullptr)
                        {
                            f->setName ("F");
                            s.moveTrack (*c, a, true);
                            s.syncFolderOutputs();
                            check (names() == "F,A,C,B" && s.folderOf (*c) == f && c->getOutput().getDestinationTrack() == f,
                                   "move a track under a folder's track: it goes into the folder (" + names() + ")");
                            s.moveTrack (*b, c, false);
                            check (names() == "F,A,C,B" && s.folderOf (*b) == nullptr, "just below a folder, outside it: it stays out (" + names() + ")");
                            s.moveTrack (*f, b, false);
                            s.syncFolderOutputs();
                            check (names() == "B,F,A,C" && s.folderOf (*a) == f && s.folderOf (*c) == f && a->getOutput().getDestinationTrack() == f,
                                   "move a folder: its tracks go with it (" + names() + ")");
                            s.moveTrack (*c, nullptr, false);
                            s.syncFolderOutputs();
                            check (names() == "C,B,F,A" && s.folderOf (*c) == nullptr && c->getOutput().getDestinationTrack() == nullptr,
                                   "move a track out of its folder (" + names() + ")");
                            s.undo();
                            s.syncFolderOutputs();
                            check (names() == "B,F,A,C" && s.folderOf (*c) == f, "undo puts it back in its folder (" + names() + ")");
                        }
                    }
                }
                {
                    // remove a folder, then undo (with a track added above it, so the track numbers move): its track
                    // plays through it again
                    s.newProject();
                    auto* a1 = s.addTrack (TrackKind::audio);
                    auto* f1 = a1 != nullptr ? s.newFolderWith ({ a1 }) : nullptr;
                    if (f1 != nullptr)
                    {
                        const auto folderId = f1->itemID, trackId = a1->itemID;
                        s.mark ("Add track");
                        s.addTrack (TrackKind::audio, 0);
                        s.syncFolderOutputs();
                        s.mark ("Remove track");
                        s.deleteTrack (*f1);
                        s.undo();
                        s.syncFolderOutputs();                 // (what the app does a moment after)
                        auto* f3 = dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.edit(), folderId));
                        auto* c3 = dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.edit(), trackId));
                        check (f3 != nullptr && c3 != nullptr && s.folderOf (*c3) == f3 && c3->getOutput().getDestinationTrack() == f3,
                               "remove a folder and undo: its track plays through it again");
                        s.undo();                              // the track above goes again: the numbers move back
                        s.syncFolderOutputs();
                        f3 = dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.edit(), folderId));
                        c3 = dynamic_cast<te::AudioTrack*> (te::findTrackForID (s.edit(), trackId));
                        check (f3 != nullptr && c3 != nullptr && c3->getOutput().getDestinationTrack() == f3,
                               "undo a track added above a folder: its track still plays through it");
                    }
                }
            }
        }
    }

    {
        juce::String l ("plugin formats:");
        for (int i = 0; i < engine.getPluginManager().pluginFormatManager.getNumFormats(); ++i)
            l << " " << engine.getPluginManager().pluginFormatManager.getFormat (i)->getName();
        auto& dm = engine.getDeviceManager().deviceManager;
        l << "\naudio device types:";
        for (auto* t : dm.getAvailableDeviceTypes()) l << " " << t->getTypeName();
        say (l);
    }

    // ---- Obsidian's own plugins: listed, grouped in the browser and loaded on a track by the engine
    {
        const auto stock = StockPlugins::descriptions();
        int listed = 0;
        for (auto& d : stock)
            if (engine.getPluginManager().knownPluginList.getTypeForIdentifierString (d.createIdentifierString()) != nullptr) ++listed;
        check (listed == 14, "the 14 stock plugins are in the plugin list (" + juce::String (listed) + ")");
        juce::StringArray groups;
        for (auto& d : stock) groups.add (d.name + "=" + PluginKinds::of (d).group);
        check (groups.contains ("Reverb=Reverb") && groups.contains ("EQ=EQ & filter") && groups.contains ("Compressor=Dynamics")
               && groups.contains ("Saturation=Drive") && groups.contains ("Chorus=Modulation") && groups.contains ("Tuner=Meters & tools"),
               "stock plugins land in the right browser groups (" + groups.joinIntoString (", ") + ")");
        if (auto* t = s.addTrack (TrackKind::audio))
        {
            int loaded = 0;
            for (auto& d : stock)
                if (auto pl = s.addPlugin (*t, d))
                    if (auto* ext = dynamic_cast<te::ExternalPlugin*> (pl.get()); ext != nullptr && ext->getAudioPluginInstance() != nullptr) ++loaded;
            check (loaded == 14, "the engine loads every stock plugin on a track (" + juce::String (loaded) + " of 14)");
            s.deleteTrack (*t);
        }
    }

    // ---- Hum to MIDI: notes found in a hummed melody and a guitar riff, the singer's tuning taken off, and every
    // note's start and end snapped to the nearest line of the chosen grid. Then the takes that go wrong for real:
    // strings ringing over each other, picks that click, low strings with a weak fundamental, one long note that
    // wobbles, a voice that glides, has vibrato and is flat, "da da da", and nobody playing at all.
    {
        using hum::test::Want;
        const auto V = hum::Mode::voice, G = hum::Mode::guitar;
        struct Heard { std::vector<hum::Note> notes; float tuning = 0; };
        auto find = [] (const std::vector<float>& x, double sr, hum::Mode m)
        {
            hum::Analyzer a;
            a.setMode (m);
            a.prepare (sr);
            for (size_t i = 0; i < x.size(); i += 512) a.push (x.data() + i, (int) std::min ((size_t) 512, x.size() - i));
            a.finish();
            return Heard { a.notes, a.tuning() };
        };
        auto pitches = [] (const std::vector<hum::Note>& n)
        {
            juce::StringArray s;
            for (auto& x : n) s.add (juce::String (x.midi));
            return s.joinIntoString (" ");
        };
        auto wanted = [] (const std::vector<Want>& w)
        {
            juce::StringArray s;
            for (auto& x : w) s.add (juce::String ((int) std::lround (x.midi)));
            return s.joinIntoString (" ");
        };
        auto late = [] (const std::vector<hum::Note>& got, const std::vector<Want>& w)           // the worst start, in ms (9999: not the same notes)
        {
            double worst = 0;
            if (got.size() != w.size()) return 9999;
            for (size_t i = 0; i < got.size(); ++i) worst = std::max (worst, std::abs (got[i].start - w[i].start));
            return juce::roundToInt (worst * 1000);
        };
        const std::vector<Want> tune { { 0.30, 0.40, 64 }, { 0.80, 0.40, 67 }, { 1.30, 0.40, 69 }, { 1.80, 0.90, 67 },
                                       { 2.90, 0.30, 64 }, { 3.30, 0.30, 62 }, { 3.70, 0.80, 60 }, { 4.70, 0.25, 64.4 } };
        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            const auto got = find (hum::test::humming (tune, sr, 5.4, 7), sr, V).notes;
            check (pitches (got) == "64 67 69 67 64 62 60 64" && late (got, tune) < 50,
                   "hum to MIDI: a hummed melody at " + juce::String ((int) sr) + " Hz (" + pitches (got) + ", starts within "
                   + juce::String (late (got, tune)) + " ms)");
        }
        {
            const auto x = hum::test::guitar ({ { 0.2, 0.3, 40 }, { 0.5, 0.3, 43 }, { 0.8, 0.3, 45 }, { 1.1, 0.3, 45 }, { 1.4, 0.6, 52 } }, 48000.0, 2.4, 3);
            const auto got = find (x, 48000.0, G).notes, asVoice = find (x, 48000.0, V).notes;
            check (pitches (got) == "40 43 45 45 52", "hum to MIDI: a guitar riff, the same note picked twice (" + pitches (got) + ")");
            // (a voice has no pick: the same pitch going on is one note unless the sound all but stops between)
            check (pitches (asVoice) == "40 43 45 52", "hum to MIDI: Voice and Guitar listen differently: the riff heard as a voice (" + pitches (asVoice) + ")");
        }
        {
            bool quiet = true;
            for (auto m : { V, G }) quiet = quiet && find (hum::test::humming ({}, 48000.0, 2.0, 5), 48000.0, m).notes.empty();
            check (quiet, "hum to MIDI: no notes from a quiet room with mains hum");
        }
        // a riff across strings: each note rings on under the next for a tenth of a second (two notes at once), every
        // pick clicks. Nothing between the frets, nothing far below, no note twice.
        const std::vector<Want> riff { { 0.30, 0.25, 40 }, { 0.55, 0.25, 43 }, { 0.80, 0.25, 45 }, { 1.05, 0.25, 45 }, { 1.30, 0.5, 47 },
                                       { 1.80, 0.25, 52 }, { 2.05, 0.25, 50 }, { 2.30, 0.25, 47 }, { 2.55, 0.9, 45 } };
        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            const auto got = find (hum::test::plucked (riff, sr, 3.9, 2, 0.10), sr, G).notes;
            check (pitches (got) == wanted (riff) && late (got, riff) <= 40,
                   "hum to MIDI: a riff with strings ringing over each other at " + juce::String ((int) sr) + " Hz (" + pitches (got) + ", starts within "
                   + juce::String (late (got, riff)) + " ms)");
        }
        {
            // bass and low tunings, the fundamental all but missing: the note, not an octave above it
            const std::vector<Want> low { { 0.30, 0.5, 28 }, { 0.80, 0.5, 31 }, { 1.30, 0.5, 33 }, { 1.80, 0.25, 33 }, { 2.05, 0.25, 35 }, { 2.30, 0.9, 40 } };
            const auto got = find (hum::test::plucked (low, 48000.0, 3.7, 3, 0.05, true), 48000.0, G).notes;
            check (pitches (got) == wanted (low) && late (got, low) <= 40, "hum to MIDI: low strings with a weak fundamental (" + pitches (got) + ")");
            // one note left to ring for three seconds, its level wobbling: one note
            const std::vector<Want> held { { 0.40, 3.2, 52 } };
            const auto one = find (hum::test::plucked (held, 48000.0, 4.2, 4), 48000.0, G).notes;
            check (one.size() == 1 && one.front().midi == 52 && one.front().end - one.front().start > 2.5,
                   "hum to MIDI: a note left ringing is one note (" + pitches (one) + ")");
            const std::vector<Want> lead { { 0.30, 0.2, 64 }, { 0.50, 0.2, 67 }, { 0.70, 0.2, 69 }, { 0.90, 0.2, 71 }, { 1.10, 0.4, 72 }, { 1.50, 0.2, 76 },
                                           { 1.70, 0.2, 74 }, { 1.90, 0.8, 72 } };
            const auto fast = find (hum::test::plucked (lead, 44100.0, 3.2, 5, 0.03), 44100.0, G).notes;
            check (pitches (fast) == wanted (lead) && late (fast, lead) <= 40, "hum to MIDI: a quick lead line (" + pitches (fast) + ")");
        }
        {
            // through an overdrive before the interface: every note squashed to the same level, and the hum brought
            // up with it; a low riff the same way; and a take recorded far too quiet, the room as loud as ever.
            // (Each of these gave notes that were never played before: the hum as a low note, notes cut in pieces.)
            auto driven = hum::test::plucked (riff, 48000.0, 3.9, 2, 0.04);
            for (auto& v : driven) v = 0.5f * std::tanh (12.0f * v);
            const auto a = find (driven, 48000.0, G).notes;
            const std::vector<Want> chug { { 0.30, 0.25, 33 }, { 0.55, 0.25, 33 }, { 0.80, 0.25, 36 }, { 1.05, 0.25, 33 }, { 1.30, 0.5, 38 }, { 1.80, 0.25, 40 }, { 2.05, 0.9, 33 } };
            auto heavy = hum::test::plucked (chug, 44100.0, 3.4, 3, 0.02, true);
            for (auto& v : heavy) v = 0.5f * std::tanh (10.0f * v);
            const auto b = find (heavy, 44100.0, G).notes;
            const auto c = find (hum::test::plucked (riff, 96000.0, 3.9, 4, 0.04, false, 0.008f), 96000.0, G).notes;
            check (pitches (a) == wanted (riff) && pitches (b) == wanted (chug) && pitches (c) == wanted (riff),
                   "hum to MIDI: an overdriven riff, a low one, and a very quiet take: the notes played and no others (" + pitches (a) + "; " + pitches (b) + "; " + pitches (c) + ")");
        }
        {
            // two phrases with a breath between, sliding up into each, gliding from note to note, vibrato on the held
            // ones: seven notes, whether the singer is in tune, a third of a semitone flat or sharp - and how far off
            // they are is found (so the notes aren't one too low)
            const std::vector<Want> song { { 0.50, 0.45, 57 }, { 0.95, 0.45, 60 }, { 1.40, 0.90, 62 }, { 2.70, 0.45, 60 }, { 3.15, 0.45, 59 },
                                           { 3.60, 0.45, 57 }, { 4.05, 1.10, 55 } };
            bool ok = true;
            juce::StringArray said;
            for (double off : { 0.0, -0.35, 0.3 })
            {
                const auto h = find (hum::test::sung (song, 48000.0, 5.7, 6, off), 48000.0, V);
                ok = ok && pitches (h.notes) == wanted (song) && late (h.notes, song) <= 80 && std::abs (h.tuning - off) < 0.15;
                said.add (pitches (h.notes) + " at " + juce::String (h.tuning, 2));
            }
            check (ok, "hum to MIDI: a sung melody with slides, glides and vibrato, in tune, flat and sharp (" + said.joinIntoString ("; ") + ")");
            // the same note sung again and again: told apart by the consonants
            const std::vector<Want> dada { { 0.50, 0.40, 60 }, { 0.90, 0.40, 60 }, { 1.30, 0.40, 60 }, { 1.70, 0.40, 62 }, { 2.10, 0.40, 62 }, { 2.50, 0.90, 64 } };
            const auto got = find (hum::test::sung (dada, 44100.0, 3.9, 7, 0.1, true), 44100.0, V).notes;
            check (pitches (got) == wanted (dada) && late (got, dada) <= 80, "hum to MIDI: \"da da da\" on one note is three notes (" + pitches (got) + ")");
        }
        {
            // nobody playing: hum, hiss, a hand thumping the strings, clicks
            juce::StringArray heard;
            for (double sr : { 44100.0, 96000.0 })
                for (auto m : { V, G })
                    if (auto n = find (hum::test::nobody (sr, 4.0, 8), sr, m).notes; ! n.empty()) heard.add (pitches (n));
            check (heard.isEmpty(), "hum to MIDI: thumps, clicks and hum with nobody playing give no notes (" + heard.joinIntoString ("; ") + ")");
        }
        {
            // what shows while recording is what Stop gives: worked out again and again as the sound comes in, the
            // notes are the same as when it is all heard at once; and a take can be heard again the other way
            const auto x = hum::test::plucked (riff, 48000.0, 3.9, 2, 0.10);
            hum::Analyzer a;
            a.setMode (G);
            a.prepare (48000.0);
            bool grew = false;
            for (size_t i = 0; i < x.size(); i += 1600)
            {
                a.push (x.data() + i, (int) std::min ((size_t) 1600, x.size() - i));
                a.decode();
                grew = grew || (i < x.size() / 2 && a.notes.size() >= 3 && a.notes.size() < riff.size());
            }
            a.finish();
            const auto live = pitches (a.notes);
            a.setMode (V);
            a.finish();
            const auto other = a.notes.size();
            a.setMode (G);
            a.finish();
            check (grew && live == wanted (riff) && pitches (a.notes) == live && other > 0 && other < riff.size(),
                   "hum to MIDI: the notes build up while recording, end as the same take, and can be heard again as Voice or Guitar");
        }
        // the grid: at 120 BPM an eighth is 0.25 s. A note a bit short reaches the next line, a bit long ends on the
        // line before; starts go to the nearest line; nothing is shorter than one step; the first note is on the bar
        {
            std::vector<hum::Note> n { { 1.00, 1.22, 60, 60.0f },     // 0.22 s: just short of an eighth -> one eighth
                                       { 1.27, 1.80, 62, 62.0f },     // starts 0.02 s late -> on the line; 0.53 s -> two
                                       { 1.98, 2.10, 64, 64.0f },     // starts 0.02 s early; 0.12 s -> one (the shortest)
                                       { 2.25, 2.90, 65, 65.0f } };   // 0.65 s: nearer three eighths than two
            auto p = hum::place (n, 8.0, 120.0, 0.5);
            juce::StringArray at;
            for (auto& x : p) at.add (juce::String (x.beat, 2) + "+" + juce::String (x.length, 2));
            check (at.joinIntoString (" ") == "8.00+0.50 8.50+1.00 10.00+0.50 10.50+1.50",
                   "hum to MIDI: starts and ends snap to the nearest grid line (" + at.joinIntoString (" ") + ")");
            auto q = hum::place (n, 8.0, 120.0, 0.25);
            bool on = true;
            for (size_t i = 0; i < q.size(); ++i)
            {
                on = on && std::abs (q[i].beat / 0.25 - std::round (q[i].beat / 0.25)) < 1e-9 && q[i].length >= 0.25 - 1e-9
                        && std::abs (q[i].length / 0.25 - std::round (q[i].length / 0.25)) < 1e-9;
                if (i > 0) on = on && q[i].beat >= q[i - 1].beat + q[i - 1].length - 1e-9;
            }
            check (on && q.front().beat == 8.0, "hum to MIDI: on a 1/16 grid every note is on the grid, at least a step long, none overlapping");
        }
    }

    s.getFile().getParentDirectory().deleteRecursively();
    tmp.deleteRecursively();
    props.setValue ("lastProject", keepLast);
    say (fails == 0 ? "ALL PASSED" : juce::String (fails) + " FAILED");
    juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ObsidianDAW-selftest.txt").replaceWithText (report);
    return fails == 0 ? 0 : 1;
}

// "--demo": a small project with real audio and MIDI, for trying the UI.
void makeDemoProject (Session& s)
{
    // (screenshots) recordings from a folder instead: a track for each .wav in it, by name
    if (auto folder = juce::SystemStats::getEnvironmentVariable ("OBSIDIAN_DEMO_AUDIO", {}); folder.isNotEmpty())
    {
        auto files = juce::File (folder).findChildFiles (juce::File::findFiles, false, "*.wav");
        files.sort();
        for (auto& f : files)
            if (auto* t = s.addTrack (TrackKind::audio, -1, f.getFileNameWithoutExtension()))
                s.importFile (f, *t, {});
        // and a MIDI drum part (kick, snare, hi-hats, a crash)
        if (auto* kit = s.addTrack (TrackKind::instrument, -1, "Drum Kit"))
        {
            s.addBuiltIn (*kit, "4osc");
            if (auto* clip = s.createMidiClip (*kit, { {}, te::TimePosition::fromSeconds (8.0) }))
                for (int bar = 0; bar < 4; ++bar)
                {
                    const double b0 = bar * 4.0;
                    for (int e = 0; e < 8; ++e) clip->getSequence().addNote (42, te::BeatPosition::fromBeats (b0 + e * 0.5), te::BeatDuration::fromBeats (0.25), e % 2 ? 70 : 100, 0, nullptr);
                    for (double k : { 0.0, 1.5, 2.5 }) clip->getSequence().addNote (36, te::BeatPosition::fromBeats (b0 + k), te::BeatDuration::fromBeats (0.25), 110, 0, nullptr);
                    for (double k : { 1.0, 3.0 }) clip->getSequence().addNote (38, te::BeatPosition::fromBeats (b0 + k), te::BeatDuration::fromBeats (0.25), 105, 0, nullptr);
                    if (bar == 0) clip->getSequence().addNote (49, te::BeatPosition::fromBeats (0.0), te::BeatDuration::fromBeats (0.25), 110, 0, nullptr);
                }
        }
        s.edit().getUndoManager().clearUndoHistory();
        return;
    }
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mydaw_demo_audio");
    dir.createDirectory();
    auto write = [&] (const juce::String& name, int kind)
    {
        auto f = dir.getChildFile (name + ".wav");
        juce::WavAudioFormat wav;
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> out (f.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (out.get(), 44100.0, 1, 16, {}, 0));
        out.release();
        const double sr = 44100, beat = 0.5;
        juce::AudioBuffer<float> b (1, (int) (16.0 * sr));
        juce::Random rnd (kind + 7);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            double t = i / sr, ph = std::fmod (t, beat);
            float v = 0;
            if (kind == 0)       // drums: kick on beats, hats between
                v = (float) (std::exp (-ph * 25.0) * std::sin (2 * juce::MathConstants<double>::pi * 60.0 * ph) * 0.9
                             + std::exp (-std::fmod (t + beat * 0.5, beat) * 60.0) * (rnd.nextFloat() - 0.5f) * 0.4);
            else if (kind == 1)  // guitar: chugs on 8ths, a ringing chord every bar
            {
                double e8 = std::fmod (t, beat * 0.5), bar = std::fmod (t, beat * 4);
                v = (float) ((std::exp (-e8 * 18.0) * 0.45 + std::exp (-bar * 1.5) * 0.5) * std::sin (2 * juce::MathConstants<double>::pi * 110.0 * t) * (0.8 + 0.2 * rnd.nextFloat()));
            }
            else                 // bass
                v = (float) (std::exp (-std::fmod (t, beat * 0.5) * 6.0) * 0.7 * std::sin (2 * juce::MathConstants<double>::pi * 55.0 * t));
            b.setSample (0, i, v);
        }
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        return f;
    };

    auto* gtr = s.tracks().isEmpty() ? s.addTrack (TrackKind::audio, -1, "Guitar") : s.tracks()[0];
    gtr->setName ("Guitar");
    s.importFile (write ("Guitar", 1), *gtr, {});
    s.addBuiltIn (*gtr, "reverb");
    s.importFile (write ("Bass DI", 2), *s.addTrack (TrackKind::audio, -1, "Bass DI"), {});
    s.importFile (write ("Drums", 0), *s.addTrack (TrackKind::audio, -1, "Drums"), {});
    auto* keys = s.addTrack (TrackKind::instrument, -1, "Synth");
    s.addBuiltIn (*keys, "4osc");
    if (auto* clip = s.createMidiClip (*keys, { {}, te::TimePosition::fromSeconds (8.0) }))
    {
        const int chord[4][3] = { { 57, 60, 64 }, { 53, 57, 60 }, { 55, 59, 62 }, { 52, 55, 59 } };
        for (int bar = 0; bar < 4; ++bar)
            for (int n = 0; n < 3; ++n)
                clip->getSequence().addNote (chord[bar][n], te::BeatPosition::fromBeats (bar * 4.0), te::BeatDuration::fromBeats (3.5), 90 + n * 10, 0, nullptr);
    }
    if (auto* fx = s.addTrack (TrackKind::fx, -1, "Reverb"))
    {
        s.addBuiltIn (*fx, "reverb");
        s.addSend (*gtr, *fx);
        s.addSend (*keys, *fx);
    }
    s.edit().getUndoManager().clearUndoHistory();
    s.save();
}
