# essekstudio

`essekstudio` is a Windows 11 x64 desktop DAW written in C++20 with JUCE, CMake, and MSVC.

This repository currently contains **Phase 3F: playlist Pattern clips + arrangement**. It can import a short PCM WAV, place clips on an absolute tick timeline, apply static gain and stereo balance, loop a source region sample-accurately, save/reopen a schema 4 `.essekstudio` project with an ordered Pattern collection and playlist Pattern clips, export a frozen project to a 24-bit stereo PCM WAV, trigger one-shot sampler playback from prepared assets, manage multiple Patterns (create, select, rename, duplicate, delete), loop the selected Pattern in Pattern mode, and play arranged Pattern clips in Song mode from the existing transport at project Tempo and Swing. Schema 1, 2, and 3 projects load with default/empty playlist state and are not rewritten until an explicit save. It does not host plugins or a mixer.

## Current status

Phase 3F (playlist Pattern clips) on top of Phase 3E/3D/3C/3B/3A/2D/2C/2B/2A/1:

- `essekstudio_core` — JUCE-free `ProjectDocument` owning Tempo, Swing, `selectedPatternId`, ordered Patterns, and ordered `PatternClip`s; `Pattern` / channel / per-step velocity; milli-BPM `Tempo`; milli-percent `Swing`; absolute `sampleForPatternStep` timing; tick timeline math; clip `gainDb`/`pan`/`loopEnabled`/`loopLengthTicks`; schema 4 validation
- `essekstudio_engine` — `PreparedPattern` one-cycle compile, `PreparedArrangement` unique-Pattern clip descriptors, `SamplerEngine` repeating pattern and Song-mode arrangement scheduling on the shared 32-voice pool, `OfflineRenderer` reusing `compileSnapshot` / `mixPreparedClips` / sampler mix, schema 1→2 clip migration plus schema 2→3 sequencer defaults plus schema 3→4 empty playlist, precomputed clip gains, drift-free loop mixing, WAV prepare, immutable snapshots, seqlock mailbox, and Phase 1 device/transport/tone
- `essekstudio_app` — engineering shell with Import WAV, Save/Open, Export WAV, gain/pan/loop controls, one track lane, waveform, playlist Pattern-clip lane, transport, BPM, Swing%, Pattern/Song mode, test tone, Trigger Sample, a channel rack with Pattern selector / New / Duplicate / Rename / Delete, and device diagnostics
- `essekstudio_tests` — Catch2/CTest coverage including schema-4 round-trip, schema-3 migration without rewrite, Pattern management, Pattern vs Song mode, arrangement timing/swing/overlap/tails, live add/move/resize/remove, seek reconstruction, velocity/swing, odd-length absolute parity, sampler timing/polyphony, realtime/offline mix equivalence, block-size invariance, save/reopen/export, and missing-asset export

Device preferences remain per-machine at the JUCE user-application-data path, typically `C:\Users\<user>\AppData\Roaming\essekstudio\audio-device.xml`. That file is not a project document. Projects are `.essekstudio` directories containing `project.json`.

Transport still owns the playhead. Clips, scheduled sampler voices, pattern events, and arrangement events render only while playing. Pattern and Song playback use compiled snapshot data and do not use the live Trigger Sample queue. Test tone is independent and mixes additively; it is excluded from project WAV export. ASIO is not enabled. Probability, microtiming, MIDI, mixer, plugins, autosave, and asset collection belong to later phases.

## Prerequisites

- Windows 11 x64
- Visual Studio 2022 Build Tools or Visual Studio 2022 with the C++ workload (MSVC v143)
- CMake 3.29 or newer (the VS 2022 bundled CMake is sufficient)
- Git
- Ninja (optional; included with VS 2022 CMake tools). Ninja presets must be run from an **x64 Native Tools Command Prompt for VS 2022** so `cl.exe` is on `PATH`.

If `cmake` on `PATH` is an unrelated copy (for example Strawberry Perl), use the Visual Studio CMake:

`C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`

## Clone with submodules

```powershell
git clone --recurse-submodules https://github.com/serhataydilek/essekstudio.git
Set-Location essekstudio
```

If the clone already exists:

```powershell
git submodule update --init --recursive
```

## Configure

Visual Studio 2022 x64 (does not require a developer prompt):

```powershell
cmake --preset vs2022-debug
```

Release:

```powershell
cmake --preset vs2022-release
```

Equivalent explicit command:

```powershell
cmake -S . -B build/vs2022-debug -G "Visual Studio 17 2022" -A x64
```

Ninja + MSVC, from an x64 Native Tools prompt:

```powershell
cmake --preset ninja-debug
```

Build directories live under `build/` and are not source files.

## Build

```powershell
cmake --build --preset vs2022-debug
```

Or:

```powershell
cmake --build build/vs2022-debug --config Debug --parallel
```

## Test

```powershell
ctest --preset vs2022-debug
```

Or:

```powershell
ctest --test-dir build/vs2022-debug -C Debug --output-on-failure
```

## Run

After a Debug Visual Studio build:

```powershell
.\build\vs2022-debug\apps\essekstudio_app\essekstudio_app_artefacts\Debug\essekstudio_app.exe
```

JUCE may write the GUI executable under `essekstudio_app_artefacts`. If that path changes, search `build/` for `essekstudio_app.exe`.

## Dependency strategy

Dependencies are **pinned Git submodules**. Configure/build does not download packages at runtime.

| Dependency | Location | Pin | Integration |
| --- | --- | --- | --- |
| JUCE | `third_party/JUCE` | tag `8.0.15` (`91ad83ae34a81e0833b1a2b0866f54846370ae53`) | `add_subdirectory` |
| Catch2 | `third_party/Catch2` | tag `v3.7.1` (`fa43b77429ba76c462b1898d6cd2f2d7a9416b14`) | `add_subdirectory` |

Neither JUCE nor Catch2 is required as a global install. Review the JUCE license before distribution.
