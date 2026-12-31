# Obsidian DAW

A light personal DAW for Windows, built on JUCE 8 and Tracktion Engine 3.2. It records audio and MIDI, hosts your VST3 effects and instruments, and mixes with sends and automation. It looks and works like the design it was drawn from: the same bars, track list, mixer, chain, piano roll, editor, browser, menus and settings.

## Get it

Download **ObsidianDAW-windows.zip** from the newest release on this repository's Releases page, unzip it anywhere and run **Obsidian DAW.exe**. Nothing to install, nothing to build: every change here is built and tested on a Windows machine at GitHub automatically.

**First run:**
- **Audio:** the app picks your interface's own ASIO driver by itself, at the buffer size set in its control panel. Settings › Audio changes the driver, the interface, the inputs and outputs, the sample rate and the buffer size, and has the driver's own settings.
  Most ASIO drivers work with one program at a time: close Cubase first. If the interface is busy, the app tells you, plays through Windows audio meanwhile, and **Try again** switches back.
- **Plugins:** the first start looks for your VST3 plugins by itself. **Settings › Plugins › Scan now** (or **Scan for plugins** in the browser) looks again; each plugin is opened by a helper copy of the app, so a broken plugin can't crash it. **Add folder…** adds folders besides the usual VST3 folder.
- **The start window** (like Cubase's Hub) comes up on its own when the app opens (the main window follows once you've picked): your projects, newest first, with when each was last changed; click one to open it, or **New project** / **Open other…**. Hover a project and click × to take it off the list (the file stays). Untick **Show this window at start** to skip it; File › Start window brings it back. Starting the app again while it's open brings the open one to the front (and opens the project, if you started it from one).
- **Each start opens with the Mixer in the bottom panel.**
- **Each start is a new, empty project** (the start window and File › Open have the others; Settings › General can open the last one instead). Click the empty track list (or right-click it) to add an audio, instrument or FX track, or drop an audio file or an instrument there.
- **Updates install themselves:** a few seconds after it starts, the app looks for a newer build here, downloads it and puts it in place, then offers **Restart now** (it asks to save first) or **Later** (the next start is the new version). Settings › Updates can switch this off or update now.
- Settings from the earlier "MyDAW" builds (audio interface, scanned plugins, recent projects) are brought over the first time.

## The screen

- **Top bar:** the Obsidian gem, File, Settings, undo / redo, the tools (select, pencil, eraser, split), snap and the grid (Bar to 1/32, and triplets), loop, zoom, the position (bar, beat, 16th, time), and the buttons that show or hide the track list, the controls and the browser.
- **Track colours:** tracks start without one; click the small box around a track's icon to pick one of ten (or none again). The colour shows everywhere: a band down the track's left side and a tint behind it, its number, its lane, its parts (the waveform and the notes in a light shade of it) and its strip in the mixer.
- **Folders:** Add track › Folder, or right-click a track › Put in folder (a new one or one you have). A folder is a slim row: its arrow (fold / unfold), its colour, its name and how many tracks are in it, and a ⋯ button for its settings (rename, mute or solo all its tracks, add a track to it, remove it). Each folder gets its own colour, and its tracks show it: a bar down their left edge, a tint, the folder's name beside theirs when there's room, and a bar with the folder's name over their strips in the mixer. A track added while a folder's track is selected goes in that folder. Removing a folder keeps its tracks.
- **Markers:** the row under the tempo row. Double-click it to add a marker and name it; drag a marker to move it, click it to go there, double-click it to rename, right-click for Go to / Rename / Delete. Ctrl+M adds one at the playhead, numpad 1–9 goes to marker 1–9, Ctrl+← / → to the one before / after.
- **Track list:** hold a track in the middle and drag it up or down to move it (a white line shows where it goes; indented: into the folder above it, and a folder takes its tracks along). Held near the top or bottom edge, the list scrolls. Drag the line between two tracks (here or in the timeline) to make a track taller or shorter; it goes in steps (34, 48, 64, 80 ... 160 px), so tracks line up. Click empty space (or press Esc) and no track is selected. Each track has its number and kind, M / S / automation, its name (double-click to rename; its recordings take the new name too), a volume bar, record-arm, monitor, mono / stereo, its chain (opens the Chain tab for it) and a pan bar. Audio tracks start mono and instrument tracks stereo; the channels button switches either way. Mono works like Cubase: the track is mono all the way. An audio track records one input, and whatever its plugins do (a doubler, a stereo delay), it plays one channel, which its pan places. Stereo keeps the plugins' stereo and records a pair (Input 1 + 2). On a stereo track, sound on one side only (a guitar on Input 1 with nothing on Input 2, or a plugin set to mono that plays on the left) is put in the middle; it only goes wide when it really is stereo (a doubler, a widener, a stereo delay or reverb). A stereo file put on a mono track makes it stereo.
- **Faders:** from silence to **+12 dB**, with 0 dB three quarters of the way up, like a mixing desk (double-click: 0 dB). Projects from earlier builds sound the same.
- **Solo** plays only the soloed tracks, exactly as they sound: FX tracks they send to (a reverb) keep playing.
- **Monitor is each track's own:** two tracks on the same input can have it on or off separately, and only the ones with it on are heard through their plugins. A mono track on an input that a stereo track uses as half of a pair still hears and records only its own input (also after an export or a freeze).
- **Every track is its own:** a copy of a track shares nothing with the original (its plugins, its automation, its sends; a copied FX track gets its own bus; a copy doesn't monitor until you switch it on). Removing an FX track takes the sends to it away too.
- **Recording:** the take draws on the track, waveform and all, while you record (a MIDI take grows along with the playhead; its notes appear when you stop). An audio take is named after its track and number ("Left guitar: 32" for the 32nd take on that track); numbers are never given twice. Right-click a track for Rename, Duplicate, Remove track; right-click below the tracks to add an audio, instrument or FX track.
- **Timeline:** bar numbers, the loop strip and a tempo row (click a tempo to change it, right-click to add, edit or remove one). Waveforms are drawn as sharp as the screen allows: the peaks in a lighter shade, the body of the sound solid. Parts are see-through, so the grid shows under the waveform or notes (a selected part even more), and show a dotted line on every hit (pick or pluck) when the part or its track is selected. Right-click a part to edit, duplicate, split at the playhead or delete it. A file dropped near the song's end is cut at the end, like copies and pastes are.
- **Controls (the tabs at the bottom):**
  - **Mixer:** a strip per track and the master: name, pan, M / S / sends, arm / monitor / channels, the fader with its scale and meters, and the volume. While automation plays, the fader and pan show it; the track's own setting stays what you set.
  - **Chain:** input → instrument → your plugins → output. Each card turns on and off (its power button is blue while it's on), opens and closes; drag cards to reorder them, drop plugins between them. **Bypass all**. Pick the master from the list at the top.
  - **Piano roll:** cursor, pencil and eraser, its own snap and grid, monitor, note length, quantize and **Note names** (on the notes and/or on the keys; middle C is C3, like Cubase). Notes play through the track's instrument when you click a key (louder further right; run along the keys to play them in turn), draw a note or move one. Alt + wheel makes the rows taller or shorter; every key is one row of the grid and level with it, whatever the height. Several notes moved or transposed together stop together at the lowest and highest key, so a chord keeps its shape. Click or drag in its ruler to move the playhead, whatever the tool. **Drums and other sounds that aren't pitched:** a column left of the keys says what each key plays, as tidy tags coloured by kind (kick, snare, hi-hat, toms, cymbals, other): the plugin's own names when it gives them, else the General MIDI drum map. It shows for a plugin that names its keys, a drum plugin, or a track called Drums, Kit, Perc…; never for a piano or a synth. **Drum mode** (the diamond button) turns it on or off for the track, and shows each hit as a diamond; the pencil adds a hit on a click and takes it away on the next. **Copy, cut and paste notes** with Ctrl + C, X and V: the paste lands where the mouse is (its place on the grid, and its key for the first note; drum parts keep their keys), or at the playhead when the mouse is elsewhere, and the part grows if it has to; Ctrl + D repeats the selected notes right after themselves. Keys 1, 2, 3 pick its tools when you clicked in it last (otherwise they're the timeline's). The piano roll in the bottom panel shows the part of the selected instrument track, and says which track in its bar. **Pop out** opens a bigger piano roll in a real window for that part (as many as you like, each keeping its part and staying above the main window; drag it anywhere, resize it, maximise it); the panel button next to it shows or hides the velocity lane (hidden until you want it; drag its top edge to resize it). The one in the bottom panel stays.
  - **Editor:** one audio clip, large: volume, normalize, reverse, fade shapes (Smooth, Straight, Slow start, Fast start); crop the ends, slide the audio inside, drag the fades.
- **Browser:** Effects and Instruments, searchable, **By type** (Amp & cab, Drive, Dynamics, EQ & filter, Delay, Reverb, Modulation, Pitch, Stereo, Mastering, Meters & tools; Guitar & bass, Drums, Keys & piano, Samplers, Synths) or **By maker**. Each group is a box of its own; each plugin has a square in its maker's colour (Neural DSP lavender, every other maker its own colour) and just its name ("Pro-Q 3"), each plugin once. Click the star next to a plugin (shown under the mouse) to make it a favourite: favourites are also in a group at the top. Only your scanned VST3 plugins: click one to add it to the selected track, or drag it onto a track or into the chain. A new instrument opens its window straight away (to pick a Kontakt library or a kit).
- **Numpad 0** takes the playhead back to where you last started playing or recording (it stops first if it's running); press it twice quickly for bar 1.
- **Bottom bar:** play, record, metronome (a click, with a higher, louder note on beat 1), tempo and time signature, and how busy the CPU is. If no sound is flowing (no interface open, or it is held by another program), a red **No audio** sign shows there instead: click it to try again or to open Settings › Audio. Pressing Play without sound tells you why instead of doing nothing.
- **Plugin windows:** the plugin's name, its CPU and latency, on / off, keep on top and close. Space, Ctrl+Z / Ctrl+Y and Ctrl+S still work while one is in front (unless the plugin's own screen uses the key). The plugin's own screen keeps the keyboard once you click in it, so its menus (preset lists), text boxes and file dialogs work as in any other host. A window last seen on a screen that's no longer connected opens on your main screen.

## Mix Map

A map of where every track sits in the mix. Open it with the **Mix Map** button on the Stereo Out strip in the mixer, or **Ctrl+Shift+M** (again to close it). It opens in its own window (resize it, move it to another screen; the pin keeps it on top).

- **Every track is its own orb**, named, in its own colour (a track without one takes its folder's colour). The list on the left is your track list: the same order, numbers, folders and colours, and it follows every change (renaming, colouring, moving a track into or out of a folder, adding, deleting, undo). Folding a folder in the track list folds it here too. Muted tracks are faded with an **M**.
- A track that hasn't played yet is a dashed ring on the middle line (where it sits up / down is only known once it plays). Closing the map keeps what it heard.
- **2D** (the main view): left / right is where it sounds (its pan, moved by its sound if that is lopsided), up / down is its frequency (where most of its sound is, from sub to air). Across the top, how the whole mix fills left to right; on the right, how full each octave is (an orange dot where too many tracks pile up).
- **3D:** the same, plus front / back: more reverb or delay (on the track or through its sends) and quieter tracks sit further back. **Angled** or **Top**; drag to turn it, mouse wheel to zoom, double-click to straighten it.
- **Size:** the louder a track, the bigger its orb. Moving a fader resizes it straight away, and while playing it pumps with the sound, rings on each hit and turns hollow when the track goes quiet.
- **Clashes:** two tracks in the same place, filling the same octaves, get an orange outline and a dashed line between them; the bar at the bottom says which.
- **S** shows only that folder or track (several at once: drums and guitars), the **eye** hides it. Click an orb or a track to select it (in the DAW too): its sound's shape is drawn around it, and the bar at the bottom shows its level, pan, volume, reverb, depth and frequency.
- Play / stop and the position are in the map's top bar; Space works too.

## Hum to MIDI

Hum, sing or play a melody and get it as notes. The **Hum** button in the piano roll's bar opens it, for the part you have open.

- **Input:** the interface channel to listen to (a mic, or a guitar or bass plugged straight in). It needs no track, no arming and no plugin.
- **Listen for: Voice or Guitar.** They are heard differently, so pick the one it is (it is remembered):
  - **Voice** (humming or singing): a voice slides into notes, wobbles and is rarely in tune with a piano. How flat or sharp you are is worked out and taken off first, a slide or vibrato is not a run of notes, and the same note sung again ("da da da") is told by the gap between the syllables.
  - **Guitar** (guitar or bass, one note at a time): notes can be short and low (down to a low D on an eight-string or a five-string bass), a new pick on the same note is a new note, a hammer-on changes note without one, and a string still ringing under the next note isn't a note of its own.
- **Start at bar** and **Snap to grid:** the first note lands on that bar, the rest where they came after it at the project's tempo, every start and end on the nearest line of that grid. Both can still be changed after Stop, and so can Voice / Guitar: the same take is heard again the other way.
- **Record**, then hum or play. The notes show in the roll as you go, with a line for the pitch it hears, and the note name and how many cents off you are in the panel. **Stop**, then **Keep** (the notes go in the part as one undo step; Enter does it too) or **Again**. Escape, or opening another part, drops the take.
- It listens to the whole take, not split seconds: a note has to last to count, a wobble in level or a breath isn't one, the room's hum isn't one, and much quieter sounds than the notes you played (a string buzzing along, a finger lifting off) are left out. So let a note sound for a moment, and play or sing one note at a time: chords and two strings held together on purpose are not for this.
- Works best: a clean signal (the guitar's own, before any amp plugin), the level meter moving well clear of the left end and not into the red.

## Stock plugins

Obsidian's own effects, in the browser with the other plugins (their square is the gem's colour) and in their usual groups. They load instantly, never need scanning, and their settings, automation and windows work like any plugin's.

- **EQ:** 9 bands you drag on the curve (mouse wheel: Q), shaped like analog filters right up to the top of the range (low / high cut at 12, 24 or 48 dB, shelves, bells, notch), with a spectrum behind it.
- **Compressor:** threshold, ratio, attack, release, makeup or auto gain; knee, mix and a side-chain low cut under More.
- **Limiter:** look-ahead (1.5 ms), true peak, so nothing passes the ceiling.
- **Gate:** threshold, range, attack, hold, release; it closes 4 dB below where it opens, so it doesn't chatter.
- **Reverb:** Room, Hall and Plate (shown as a room from above that fills with sound as you play); size, decay, pre-delay, damping, mix; depth, rate, diffusion, early reflections, width, low and high cut and Freeze under More.
- **Delay:** time or note length (Sync), feedback, tone, ping-pong; low cut, width, wobble and duck under More.
- **Chorus, Flanger, Phaser, Tremolo**, **Saturation** (Tape, Tube, Clip; 4x oversampled), **Filter** (LP, HP, BP, Notch with an LFO), **Utility** (gain, pan, width, mono, swap, phase) and a **Tuner** (chromatic, guitar, bass, with a strobe).

## Settings

- **Audio:** driver type, audio interface (TEST plays a short sound, the dots show the input level), inputs, outputs, sample rate, buffer size and the delay it gives.
- **MIDI:** which keyboards and controllers to use, and whether your MIDI keyboard plays the selected track.
- **Plugins:** the plugin folder, more folders, scan, and safe start (if the app closes while opening a project, it offers to open it with plugins off).
- **Recording:** file type (WAV, AIFF, FLAC), quality (24-bit, 32-bit float, 16-bit), count-in, keeping every loop take.
- **General:** autosave, interface size, language (English for now), waveforms (Fuller or True level), tips.
- **Shortcuts** and **Updates** (checks for a newer build here on GitHub).

## If something goes wrong

- **Crash:** the project as it was in memory goes to a backup file, and a short report of where it crashed is saved as `CrashLog.txt` (in `%APPDATA%\Obsidian DAW`). Next start offers the backup, and so does opening that project any other way (File › Open, the start window, double-clicking it). The last saved version is kept as "before-recovery"; after recovering, Save goes to the project itself.
- **A plugin that crashes when a project opens:** next start offers **Open without plugins**. Their settings are kept; remove the bad one, save, restart.
- **The window** always opens fully on the screen (a saved size bigger than the screen is made to fit).
- **A plugin that won't load** (moved, uninstalled): a message says so, the rest of the project works.
- **A plugin that sends out broken audio** (NaN or infinite numbers): that track is silenced instead of the bang or dead silence spreading to the master, and a message names the track.
- **Damaged project file:** if it can't be read at all, it is left untouched, you're told why, and a new project opens instead. If it can be read, what's broken in it is put right as it opens (impossible tempos, time signatures or keys, automation points or parts at impossible times, doubled hidden stages, two things given the same ID, an ID that can't be), so it can't hang or crash the app, and nothing gets mixed up between two tracks, now or in what you add afterwards.
- Saving writes to a temporary file first, so a save can never leave a half-written project. If a save can't be written (the drive is full or gone), a message says so.
- **Save as** makes the new file the project: later saves go there, and saved to another folder it takes its recordings along (as copies, so the old project still works).
- **Opening or starting another project in the middle of a take** stops the take, keeps it, and asks about saving first. A project double-clicked in Windows while an export is running opens when the export is done.

## Building it yourself (optional, for developers)

1. Install **Visual Studio 2022 Community** with the workload **"Desktop development with C++"** (it includes CMake), and **Git**.
2. Open **"x64 Native Tools Command Prompt for VS 2022"** in this folder and run:

```
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

The first build downloads the engine, JUCE and Steinberg's ASIO SDK (a few hundred MB) and takes a few minutes.
The first command should print `ASIO: on`. If it says off, you were offline: run it again when you're connected.
The app is `build\ObsidianDAW_artefacts\Release\Obsidian DAW.exe`.

`--selftest` checks the engine side and prints PASS/FAIL lines. `--demo` opens a small project with audio, MIDI and an FX track.
`--stress=3000` makes thousands of random edits with the whole app running, to find crashes (add `--seed=N` to repeat a run, `--mouse` to also click, drag and scroll everywhere, and `--damage` to keep opening damaged copies of the project).
`--uitest` drags, crops and splits clips in the real window and checks where they end up.
`--crashtest` crashes on purpose after 2.5 seconds, to check the crash report and the backup.

## Licences

JUCE (AGPLv3 or the JUCE licence), Tracktion Engine (GPLv3 or commercial) and the ASIO SDK (GPLv3 or Steinberg's licence) are free for a personal tool like this. The Inter and Roboto Mono fonts are under the SIL Open Font Licence and the Apache Licence.
If you ever share or sell builds, their licence terms apply.
