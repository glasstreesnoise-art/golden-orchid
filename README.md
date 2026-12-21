# Golden Orchid

Minimal native **Windows 64-bit VST3 instrument** (`Instrument|Synth`), built automatically via GitHub Actions for use in **Cubase 12** and **Cubase 15**.

## Milestone 1 Scope

This repository currently implements the first milestone:

- Native C++ VST3 processor ([`GoldenOrchid::Processor`](source/goldenorchidprocessor.h)) and controller ([`GoldenOrchid::Controller`](source/goldenorchidcontroller.h))
- Registered product name: **Golden Orchid**
- Category: `Instrument|Synth` (loadable as a VST instrument)
- Audio/Event I/O:
  - Event input: `Event In` (MIDI Note On / Note Off)
  - Audio output: `Stereo Out` (stereo 32-bit float)
- Parameter: `Gain` (`0%`–`100%`, default `70%`, automatable, saved/restored with project state)
- Minimal sound generator: a single-voice sine tone with a short attack/release envelope (5 ms / 15 ms) so MIDI-to-audio output and automation can be verified immediately inside a DAW
- Uses the host's built-in generic editor (no custom GUI yet)
- No licensing/activation/account features, no external VST plugins, no GPL frameworks

## Dependencies & License

- **Golden Orchid** source code: [MIT License](LICENSE)
- **Steinberg VST3 SDK** (`https://github.com/steinbergmedia/vst3sdk`): **MIT License**, pinned strictly in CI to:
  - `vst3sdk`: tag `v3.8.1_build_84` (`3cdf9ca5d1f5b1b21e0a86832aa4abe55607bd96`)
  - Submodules (all MIT-licensed):
    - `base`: `fcf9da0bd27a16f7f03773a3a39822f28f5c8477`
    - `cmake`: `054c9143cbb8d47fc4694e473f2ee3b4d951a8f5`
    - `pluginterfaces`: `4f547e8e102b47de4a8b8aaf343c73b700786372`
    - `public.sdk`: `586dc5e6c8012c3e4b01c79389375cbe96bdb1da`
- No JUCE, VSTGUI, or GPL-dependent libraries are used.
- MSVC C/C++ runtime is statically linked (`/MT`) so no separate Visual C++ Redistributable DLL is required on the target PC.

## Building (Cloud CI — No Local Tools Required)

Builds run automatically on GitHub Actions via [`.github/workflows/build-windows-vst3.yml`](.github/workflows/build-windows-vst3.yml):

- **Runner:** `windows-2022` (Visual Studio 17 2022, MSVC x64)
- **Triggers:** push to `main`, pull requests, or manual `workflow_dispatch`
- **Automated checks:**
  1. Checks out the pinned Steinberg VST3 SDK commit and verifies all submodule SHAs and the MIT license.
  2. Configures with CMake and builds `Release` (`Golden Orchid.vst3`, `moduleinfotool`, and `validator`).
  3. Verifies VST3 bundle structure (`Golden Orchid.vst3/Contents/x86_64-win/Golden Orchid.vst3` and `Contents/Resources/moduleinfo.json`) and validates `moduleinfo.json` metadata.
  4. Inspects PE headers (`machine (x64)`), required exports (`GetPluginFactory`, `InitDll`, `ExitDll`), and runtime dependencies (no dynamic `VCRUNTIME140`/`MSVCP140` imports).
  5. Runs Steinberg's official `validator.exe -e` exhaustive test suite against the bundle.
  6. Uploads the `Golden-Orchid-Windows-x64-VST3` downloadable artifact.

### Optional Local Build (Reference)

If you ever want to build locally on Windows x64 with Visual Studio 2022 and CMake 3.25+:

```powershell
git clone https://github.com/steinbergmedia/vst3sdk.git extern/vst3sdk
git -C extern/vst3sdk checkout 3cdf9ca5d1f5b1b21e0a86832aa4abe55607bd96
git -C extern/vst3sdk submodule update --init --depth 1 base cmake pluginterfaces public.sdk

cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
  -DSMTG_VST3_SDK_DIR="$PWD/extern/vst3sdk" `
  -DSMTG_CREATE_PLUGIN_LINK=OFF `
  -DSMTG_USE_STATIC_CRT=ON

cmake --build build --config Release --parallel
```

The built bundle is written to `build/VST3/Release/Golden Orchid.vst3`.

## Installing in Cubase 12 and Cubase 15 (Windows x64)

1. Go to the repository's **Actions** tab on GitHub and open the latest green **Build Windows x64 VST3** run.
2. Under **Artifacts**, download **`Golden-Orchid-Windows-x64-VST3`** and extract the `.zip`.
3. Copy the entire **`Golden Orchid.vst3`** folder (not just the inner file) to the standard system VST3 directory:

   ```text
   C:\Program Files\Common Files\VST3\Golden Orchid.vst3
   ```

   *(Copying into `C:\Program Files\Common Files\VST3\` requires Windows administrator approval. Confirm that `C:\Program Files\Common Files\VST3\Golden Orchid.vst3\Contents\x86_64-win\Golden Orchid.vst3` exists.)*
4. Launch **Cubase 12** or **Cubase 15** (or open **Studio → VST Plug-in Manager** and click **Rescan All**).
5. Add an **Instrument Track** and select **Golden Orchid** under **Synth** (or **Instrument → Synth**).
6. Play MIDI notes to hear a sine tone and open the plugin window to adjust **Gain** via Cubase's generic editor.

## Class IDs

These FUIDs identify Golden Orchid in Cubase projects and must not be changed in future versions:

- Processor UID: `{CBD33EE8-37F1-49D4-9917-619B31B803EA}`
- Controller UID: `{22DCB757-586C-4A46-835C-C97B80DDEF92}`

## Current Limitations

- **Not code-signed:** Windows SmartScreen or security tools may show an unknown-publisher warning until code signing is configured.
- **No custom UI:** Uses Cubase's generic VST3 parameter editor in Milestone 1.
- **Minimal sound engine:** Single-voice sine oscillator with a single `Gain` parameter (not a full synthesizer yet).
- **32-bit float processing only:** Supports `kSample32` (supported by Cubase 12 and Cubase 15).
- **Runtime DAW testing:** CI verifies the binary format, exports, bundle metadata, and Steinberg `validator.exe -e`, but does not launch Cubase 12 or Cubase 15 directly. Manual verification on Windows inside Cubase is still recommended.
