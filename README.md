# Golden Orchid

Native **Windows 64-bit VST3 instrument** (`Instrument|Synth`), inspired by Love Hultén's **Golden Orchid** and the **Orchid ORC-1**, built automatically via GitHub Actions for **Cubase 12** and **Cubase 15**.

> Technical architecture, research notes, and module status matrix: [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)

## Features (v0.5.0)

- **Intelligent Harmonic Engine (`HarmonyEngine`)**
  - Chord matrix: `Auto (Key)`, `Dim`, `Min`, `Maj`, `Sus4`, `Aug`, `Power 5`
  - Combinable extensions: `6th`, `m7`, `Maj7`, `9th` (`dim7`, `m7b5`, `m9`, `M9`, `13`, `6/9`, `7sus4`, etc.)
  - **Key Mode** with 10 scales (`Major`, `Natural Minor`, `Dorian`, `Phrygian`, `Lydian`, `Mixolydian`, `Harmonic Minor`, `Melodic Minor`, `Pentatonic Minor`, `Pentatonic Major`)
  - **Voicing Dial** (continuous inversion & octave distribution) + **Voice Spread** (`Closed`, `Open`, `Wide`, `Drop-2`)
  - **Play Tiers:** `Simple`, `Advanced`, `Free`, and `Direct` (raw MIDI chord passthrough)
- **Performance Modes (`PerformanceEngine`)**
  - `Off`, `Strum` (1 & 2 oct), `Slop` (per-keypress humanization), `Arpeggiator` (tempo-synced, optional chord-density scaling), `Pattern` (12 rhythmic patterns), `Harp` (multi-octave flourish)
  - **Latch / Hold** + Swing + Perf Lock
- **4 Polyphonic Sound Engines (16 voices)**
  - **Virtual Analog:** dual PolyBLEP oscillators + sub + analog drift + ZDF SVF filter
  - **4-Op FM:** 4 classic algorithms (DX EP, Brass/Pad, Glass Bells, Complex Feedback)
  - **Reed Piano:** physical-inspired reed harmonics + hammer strike + asymmetric bark + stereo tremolo
  - **Tape Keys:** warm vintage Mellotron/organ formant blend + subtle wow/flutter + tape saturation
- **Independent Monophonic Bass Engine & Synth**
  - Modes: `Off`, `Follow`, `Fifth`, `Walk`, `Solo`
  - 8 rhythmic patterns, octave shift, portamento glide, and **12 bass presets**
- **MIDI Chord Looper (`ChordLooper`)**
  - Stores musical chord events (so live voicing, engine, and tape echo changes affect the loop)
  - `Stop`, `Play`, `Record`, `Overdub`, 8-level `Undo`, `Clear`, 1/2/4/8 bars, optional `1/8` / `1/16` quantize
  - Zero dynamic allocation in audio thread + saved inside plugin state v2
- **Drum Machine (`DrumSequencer` + `DrumSynth`)**
  - 6 synthesized analog/lo-fi percussion voices (`Kick`, `Snare`, `CH`, `OH`, `Clap/Rim`, `Shaker`)
  - 20 musical grooves, variations `A` / `B` / `A+Fill`, swing, tape saturation, room reverb, and Tape Echo send
- **Custom Golden Tape Echo & Stereo Reverb**
  - 3 playback heads with 11 classic Space Echo combinations, tempo sync or free ms
  - Asymmetric magnetic saturation, progressive degradation (LP/HP aging + subtle hiss), dual Wow & Flutter with Hermite interpolation
  - 4 tape modes: `Studio Clean`, `Warm RE-201`, `Aged Cassette`, `Dub Drift` + safe musical feedback limiter
  - Complementary stereo Plate/Spring Reverb
- **24 Factory Presets & State Persistence v2**
  - Full VST3 automation across 80 parameters (`kCanAutomate` on musical controls)
  - Backwards-compatible state loading from Milestone 1 (`v1`)
- **Custom Native Windows GUI (Direct2D / DirectWrite)**
  - Zero JUCE, zero VSTGUI, zero GPL dependencies
  - Walnut & champagne-gold panel, retro amber OLED readout, clickable Chord Matrix, giant Voicing Dial, playable illuminated mini-keyboard, animated spinning dual tape reels, live 16-step drum LED bar, and 24-card preset browser

## Dependencies & License

- **Golden Orchid** source code: [MIT License](LICENSE)
- **Steinberg VST3 SDK** (`v3.8.1_build_84`, MIT License, pinned strictly in CI)
- Windows system libraries only (`d2d1`, `dwrite`, `user32`, `gdi32`)
- Static MSVC runtime (`/MT`)

## Building & CI Verification

Builds run automatically on GitHub Actions via [`.github/workflows/build-windows-vst3.yml`](.github/workflows/build-windows-vst3.yml):
1. Checks out pinned Steinberg VST3 SDK v3.8.1.
2. Builds `Release` x64 (`Golden Orchid.vst3`, `moduleinfotool`, `validator`).
3. Verifies bundle layout, `moduleinfo.json`, PE headers, VST3 exports, and static CRT.
4. Runs Steinberg's exhaustive `validator.exe -e` test suite.
5. Uploads artifact **`Golden-Orchid-Windows-x64-VST3`**.

## Class IDs (Immutable)

- Processor UID: `{CBD33EE8-37F1-49D4-9917-619B31B803EA}`
- Controller UID: `{22DCB757-586C-4A46-835C-C97B80DDEF92}`

## Installing in Cubase 12 / Cubase 15

1. Download **`Golden-Orchid-Windows-x64-VST3`** from the latest green GitHub Actions run.
2. Copy the **`Golden Orchid.vst3`** folder to `C:\Program Files\Common Files\VST3\Golden Orchid.vst3`.
3. Open Cubase 12 or 15, add an **Instrument Track**, and select **Golden Orchid** under **Synth**.
