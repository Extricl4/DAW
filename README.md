# Obsidian DAW

A light personal DAW for Windows, built on JUCE 8 and Tracktion Engine 3.2. It records audio and MIDI, hosts your VST3 effects and instruments, and mixes with sends and automation. It looks and works like the design it was drawn from: the same bars, track list, mixer, chain, piano roll, editor, browser, menus and settings.

## Get it

Download **ObsidianDAW-windows.zip** from the newest release on this repository's Releases page, unzip it anywhere and run **Obsidian DAW.exe**. Nothing to install, nothing to build: every change here is built and tested on a Windows machine at GitHub automatically.

**First run:**
- **Audio:** the app picks your interface's own ASIO driver by itself, at the buffer size set in its control panel. Settings › Audio changes the driver, the interface, the inputs and outputs, the sample rate and the buffer size, and has the driver's own settings.
  Most ASIO drivers work with one program at a time: close Cubase first. If the interface is busy, the app tells you, plays through Windows audio meanwhile, and **Try again** switches back.
- **Plugins:** the first start looks for your VST3 plugins by itself. **Settings › Plugins › Scan now** (or **Scan for plugins** in the browser) looks again; each plugin is opened by a helper copy of the app, so a broken plugin can't crash it. **Add folder…** adds folders besides the usual VST3 folder.
- **A new project starts empty:** click the empty track list (or right-click it) to add an audio, instrument or FX track, or drop an audio file or an instrument there.
- Settings from the earlier "MyDAW" builds (audio interface, scanned plugins, recent projects) are brought over the first time.

## The screen

- **Top bar:** the Obsidian gem, File, Settings, undo / redo, the tools (select, pencil, eraser, split), snap and the grid (Bar to 1/32, and triplets), loop, zoom, the position (bar, beat, 16th, time), and the buttons that show or hide the track list, the controls and the browser.
- **Track list:** each track has its number and kind, M / S / automation, its name (double-click to rename), a volume bar, record-arm, monitor, mono / stereo and a pan bar. Audio tracks start mono (one input, like a guitar or a mic) and instrument tracks stereo; the channels button switches either way. On an audio track it also decides whether it records one input or a pair (Input 1 + 2); a stereo file put on a mono track makes it stereo. Right-click a track for Rename, Duplicate, Remove track; right-click below the tracks to add an audio, instrument or FX track.
- **Timeline:** bar numbers, the loop strip and a tempo row (click a tempo to change it, right-click to add, edit or remove one). Parts show their waveform or notes; the selected audio track shows a dotted line on every hit. Right-click a part to edit, duplicate, split at the playhead or delete it.
- **Controls (the tabs at the bottom):**
  - **Mixer:** a strip per track and the master: name, pan, M / S / sends, arm / monitor / channels, the fader with its scale and meters, and the volume.
  - **Chain:** input → instrument → your plugins → output. Each card turns on and off, opens and closes; drag cards to reorder them, drop plugins between them. **Bypass all**. Pick the master from the list at the top.
  - **Piano roll:** cursor, pencil and eraser, its own snap and grid, monitor, note length and quantize; a real keyboard (click a key to hear it), red notes and a velocity row. It opens in its own window too.
  - **Editor:** one audio clip, large: volume, normalize, reverse, fade shapes (Smooth, Straight, Slow start, Fast start); crop the ends, slide the audio inside, drag the fades.
- **Browser:** Effects and Instruments, searchable, grouped (Amp & cab, Drive, Dynamics, EQ & filter, Delay, Reverb, Modulation, Pitch, Stereo, Utility; Keys & samplers, Synths, Drums, Guitar). Only your scanned VST3 plugins: click one to add it to the selected track, or drag it onto a track or into the chain.
- **Bottom bar:** play, record, metronome, tempo and time signature, and how busy the CPU is. If no sound is flowing (no interface open, or it is held by another program), a red **No audio** sign shows there instead: click it to try again or to open Settings › Audio. Pressing Play without sound tells you why instead of doing nothing.
- **Plugin windows:** the plugin's name, its CPU and latency, on / off, keep on top and close.

## Settings

- **Audio:** driver type, audio interface (TEST plays a short sound, the dots show the input level), inputs, outputs, sample rate, buffer size and the delay it gives.
- **MIDI:** which keyboards and controllers to use, and whether your MIDI keyboard plays the selected track.
- **Plugins:** the plugin folder, more folders, scan, and safe start (if the app closes while opening a project, it offers to open it with plugins off).
- **Recording:** file type (WAV, AIFF, FLAC), quality (24-bit, 32-bit float, 16-bit), count-in, keeping every loop take.
- **General:** autosave, interface size, language (English for now), waveforms (Fuller or True level), tips.
- **Shortcuts** and **Updates** (checks for a newer build here on GitHub).

## If something goes wrong

- **Crash:** the project as it was in memory goes to a backup file, and a short report of where it crashed is saved as `CrashLog.txt` (in `%APPDATA%\Obsidian DAW`). Next start offers the backup. The last saved version is kept as "before-recovery".
- **A plugin that crashes when a project opens:** next start offers **Open without plugins**. Their settings are kept; remove the bad one, save, restart.
- **A plugin that won't load** (moved, uninstalled): a message says so, the rest of the project works.
- **Damaged project file:** it is left untouched, you're told why, and a new project opens instead.
- Saving writes to a temporary file first, so a save can never leave a half-written project.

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
`--stress=3000` makes thousands of random edits with the whole app running, to find crashes (add `--seed=N` to repeat a run, and `--mouse` to also click, drag and scroll everywhere).
`--uitest` drags, crops and splits clips in the real window and checks where they end up.
`--crashtest` crashes on purpose after 2.5 seconds, to check the crash report and the backup.

## Licences

JUCE (AGPLv3 or the JUCE licence), Tracktion Engine (GPLv3 or commercial) and the ASIO SDK (GPLv3 or Steinberg's licence) are free for a personal tool like this. The Inter and Roboto Mono fonts are under the SIL Open Font Licence and the Apache Licence.
If you ever share or sell builds, their licence terms apply.
