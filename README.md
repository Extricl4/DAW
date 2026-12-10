# MyDAW

A light personal DAW for Windows, built on JUCE 8 and Tracktion Engine 3.2. It records audio and MIDI, hosts VST3 effects and instruments, and mixes with sends and automation.

## Build it (Windows 11)

1. Install **Visual Studio 2022 Community** with the workload **"Desktop development with C++"** (it includes CMake), and **Git**.
2. Open **"x64 Native Tools Command Prompt for VS 2022"** in this folder and run:

```
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

The first build downloads the engine, JUCE and Steinberg's ASIO SDK (a few hundred MB) and takes a few minutes.
The first command should print `ASIO: on`. If it says off, you were offline: run it again when you're connected.
Later builds only recompile what changed. The app is `build\MyDAW_artefacts\Release\MyDAW.exe`.

**First run:**
- **Audio:** MyDAW picks your interface's own ASIO driver by itself, at the buffer size set in its control panel.
  The bottom bar shows what's running (for example `ASIO 48 kHz 128 (2.7 ms)`); click it for the driver's control panel or Settings › Audio.
  Most ASIO drivers work with one program at a time: close Cubase first. If the interface is busy, MyDAW tells you,
  plays through Windows audio meanwhile, and **Try again** switches back.
- **Settings › Plugins › Scan for VST3 plugins.** Scanning runs in a separate process, so a broken plugin can't crash the app. Plugins are never scanned at startup, so the app opens in about a second.

`MyDAW.exe --selftest` checks the engine side and prints PASS/FAIL lines. `MyDAW.exe --demo` opens a small project with audio, MIDI and an FX track.
`MyDAW.exe --stress=3000` makes thousands of random edits with the whole app running, to find crashes (add `--seed=N` to repeat a run,
and `--mouse` to also drag, click and scroll in every editor with random tools and modifier keys).
`MyDAW.exe --uitest` drags, crops and splits clips in the real window and checks where they end up.
`MyDAW.exe --crashtest` crashes on purpose after 2.5 seconds, to check the crash report and the backup.

## Sound and recording quality

- Recordings are 24-bit WAV, or 32-bit float (Settings › Recording). They're saved next to the project and lined up for the interface's latency.
- Count-in: off, 1 or 2 bars, or 1 or 2 beats.
- Plugins run on all CPU cores, with latency compensation.
- Panning keeps loudness constant (-3 dB centre law).
- Files whose sample rate differs from the project's are converted with the best-quality sinc resampler.
- Export: WAV (16 / 24 / 32-bit float), FLAC or OGG, at 44.1–96 kHz. Choose the whole song or the loop, one mixed file or one file per track, and optional normalize and tail.

## If something goes wrong

- **Crash:** the project as it was in memory goes to a backup file, and a short report of where it crashed is saved as
  `CrashLog.txt` (in `%APPDATA%\MyDAW`). Next start offers the backup. The last saved version is kept as "before-recovery".
- **A plugin that crashes when a project opens:** next start says so and offers **Open without plugins**. Their settings are kept;
  remove the bad one, save, restart.
- **A plugin that won't load** (moved, uninstalled): a message says so, the rest of the project works.
- **Damaged project file:** it is left untouched, you're told why, and a new project opens instead.
- **Recording:** before starting, MyDAW checks there's an audio device, an armed track, a writable project folder and 500 MB free.
- Saving writes to a temporary file first, so a save can never leave a half-written project.

## Features

- **Projects:** new, open, open recent, save, save as.
  - Each project has its own folder in `Documents\MyDAW\Projects`. Imported audio is copied in.
  - A backup is saved every minute while there are unsaved changes. After a crash, the app offers to open it.
- **Tracks:** audio, instrument and FX tracks.
  - Each track has mute, solo, record-arm and monitor buttons, volume, pan, a meter and an input choice.
  - When a track is armed, its meter shows the input, so you can set your gain before recording (it turns red if the input clips).
  - Freeze a track to save CPU.
  - Resize one track by dragging the line under it.
- **Clips:**
  - Drag in WAV, AIFF, FLAC, OGG, MP3 or MIDI files from Explorer.
  - Select, box-select, move (also between tracks), Alt-drag to copy, copy/cut/paste at the playhead, and duplicate.
  - Crop either edge (audio can't go past the file), split, and add fades from the top corners.
  - Pick the takes from loop recording.
  - **Waveforms:** each channel around its own centre line, the peaks with the average level brighter inside, every sample as
    a line once you zoom in that far (zoom goes down to single samples), and red marks where a take clipped. Worked out once
    per file in the background and kept, so projects open with their waveforms straight away.
  - **Hit markers:** select an audio track and a thin dotted line sits on every hit (each pick attack, each drum hit), so you
    can line the playing up with the bars and grid. Only on the selected track; the audio editor shows them too. Each file
    is analysed once in the background (a fraction of a second per take) and remembered.
  - **Snap to hits** (with snap on): grab an audio clip near a hit and drag it: that hit lands on the grid (a blue line shows
    which). Grabbed away from the hits, the clip's start snaps as usual. Cropping or splitting near a hit cuts 3 ms before it,
    so the attack stays whole (the split tool shows where it will cut).
- **Audio editor tab:** one clip, large.
  - Crop the clip, or slide the audio inside it.
  - Fades in four shapes, clip volume, normalize and reverse.
  - Shows the clip's length, start and peak.
- **Piano roll tab (or its own window):**
  - Pencil, cursor and eraser tools.
  - Move and resize notes, box-select, Alt-drag to copy, double-click to add or remove a note.
  - Velocity lane, quantize (Q), and Home/End to move notes up or down a half step.
  - Notes play as you edit them.
- **Automation lanes:** volume, pan and send levels. Click adds a point, drag moves it, double-click removes it. Faders follow it while playing.
  Each lane's **Shape** button picks Straight, Smooth or Steps; the lane is drawn exactly as it plays.
- **Plugins:**
  - VST3 effects and instruments, plus built-ins: EQ, compressor, reverb, delay, chorus, phaser, filter, pitch shift, synth and sampler.
  - The Chain tab can turn each plugin on or off, open it, reorder it and remove it.
  - Plugin windows show the plugin's name, its latency, an On (bypass) button and Pin (stay on top).
- **Mixer** with faders, pan, send knobs (one per FX track), meters and a master strip.
- **Transport and tempo:**
  - Play, record (with count-in), loop (drag on the top strip of the ruler) and metronome.
  - Right-click the metronome for its volume, accenting the first beat, "only while recording" and the count-in.
  - Tempo and time signature changes in the row under the bar numbers: right-click to add one, click one to change it.
  - Move the playhead by clicking or dragging the ruler, or the playhead line itself.
- **Zoom and scroll:**
  - Ctrl+wheel or pinch zooms in time around the mouse, from the whole song down to single samples.
  - Shift+wheel makes tracks taller or shorter.
  - Wheel scrolls through the tracks; Alt+wheel scrolls in time.
  - **F** shows the whole song.
- **Settings:** Audio, MIDI inputs, Plugins, Recording, General (autosave, open last project, follow the playhead) and Shortcuts.
- **Bottom bar:** the audio device, its rate and buffer, and dropouts (with ASIO drivers that report them). If a take had dropouts, you're told when it ends.
- **Undo / redo** buttons say what they'll undo, and are greyed out when there's nothing to undo.

## Keys

| | |
|---|---|
| Space, R, L, C, Home | play/stop, record, loop, metronome, go to start |
| 1 2 3 4 | select, pencil, eraser, split tools |
| X / Q | split at the playhead / quantize |
| Left / Right (Shift: a bar) | move the selected clips by the grid; with none selected, move the playhead |
| Up / Down | select the track above / below |
| Piano roll: arrows | Left / Right move notes by the grid, Up / Down transpose (Shift: a bar / an octave) |
| Ctrl+C / X / V / D | copy / cut / paste at the playhead / duplicate |
| Delete, Ctrl+A, Esc | delete, select all, deselect |
| Ctrl+Z / Ctrl+Y | undo / redo |
| Ctrl+T, Ctrl+Shift+T | add audio track, add instrument track |
| Ctrl+E | export |
| M, S | mute / solo the selected track |
| + / - / F | zoom in, zoom out, whole song |
| Ctrl+S, Ctrl+Shift+S, Ctrl+O, Ctrl+N, Ctrl+, | save, save as, open, new, settings |

## Licences

JUCE (AGPLv3 or the JUCE licence), Tracktion Engine (GPLv3 or commercial) and the ASIO SDK (GPLv3 or Steinberg's licence) are free for a personal tool like this.
If you ever share or sell builds, their licence terms apply.
