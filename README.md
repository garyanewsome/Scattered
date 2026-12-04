# Scattered

A drum and percussion loop plugin that makes rhythms you would never think of. Play your own groove
and chords, and put a completely random loop underneath. Every sound is generated in code: no samples.
Inspired by de la Mancha's *Manic*.

VST3, Audio Unit and Standalone for macOS 14 or newer (Intel and Apple Silicon). Built with
[JUCE](https://juce.com) 8.

## Install

Download the `.dmg` from [Releases](https://github.com/garyanewsome/Scattered/releases), open it and
double-click the installer. It is not signed with an Apple developer certificate yet, so macOS asks you to
approve it once; the steps are in *READ ME FIRST.txt* inside the disk image.

## Loop mode

- **Roll All / Beats / Sounds** for a new loop, a new kit, or both. The two seed numbers bring back any loop.
- **Density** sets how busy it is, **Chaos** how strange (odd subdivisions, rolls, flams, reversed and
  pitched hits), **Mutate** how much it changes each time round.
- **Swing**, **Space** (reverb), 1 to 8 bars, host sync or free run, and optional loop selection from MIDI keys.
- Eight lanes, each with level, mute and a choice of any of 128 sounds.
- Factory presets, plus your own (saved in `~/Library/Scattered/Presets`). SAVE starts with the current preset's name and asks before overwriting; factory presets are saved as a copy.

## Destroy mode

Chops and drops someone else's rhythm and plays it on Scattered's kit.

- Play MIDI into it, or load / drag in a `.mid` file (saved with your project).
- **Span** is the time each hit gets to break into re-triggers, **Grid** the note value they snap to, and
  **Drop** the chance that a piece goes silent. **Roll Beats** destroys it differently.
- General MIDI drum notes choose the lane.
- **MIDI Out** sends the destroyed rhythm to another instrument.

## Keeping a beat

**Export MIDI** saves the loop on the grid as a `.mid` file: drag the button onto a DAW track, or click it.
Choose 1, 2, 4 or 8 loops; muted lanes are left out. For live playing in Destroy mode, record MIDI Out.

## Build

```bash
cmake -S . -B cmake-build -DCMAKE_BUILD_TYPE=Release
cmake --build cmake-build -j
cmake --build cmake-build --target ScatteredTests && cmake-build/ScatteredTests_artefacts/Release/ScatteredTests
installer/build_installer.sh   # optional: dist/Scattered-<version>-macOS.dmg
```

Release steps are in [docs/RELEASE_PROTOCOL.md](docs/RELEASE_PROTOCOL.md).

## License

[GPL-3.0](LICENSE).
