# essekstudio

`essekstudio` is a Windows 11 x64 desktop DAW written in C++20 with JUCE, CMake, and MSVC.

This repository currently contains **Phase 4B: sample-accurate pitched Piano Roll playback**. It can import a short PCM WAV, place clips on an absolute tick timeline, apply static gain and stereo balance, loop a source region sample-accurately, save/reopen a schema 4 `.essekstudio` project with an ordered Pattern collection and playlist Pattern clips, export a frozen project to a 24-bit stereo PCM WAV, trigger one-shot sampler playback from prepared assets, manage multiple Patterns (create, select, rename, duplicate, delete), loop the selected Pattern in Pattern mode, play arranged Pattern clips in Song mode, and play a session-only pitched-note sequence in Piano Roll mode from the existing transport at project Tempo. Piano Roll notes, root pitch, and PlaybackMode are not saved. Schema 1, 2, and 3 projects load with default/empty playlist state and are not rewritten until an explicit save. It does not host plugins or a mixer.

## Current status

Phase 4B (pitched Piano Roll playback) on top of Phase 4A/3F/3E/3D/3C/3B/3A/2D/2C/2B/2A/1:

- `essekstudio_core` — JUCE-free `ProjectDocument` owning Tempo, Swing, `selectedPatternId`, ordered Patterns, and ordered `PatternClip`s; `Pattern` / channel / per-step velocity; milli-BPM `Tempo`; milli-percent `Swing`; absolute `sampleForPatternStep` timing; `TimelineTime` wall-clock ticks; 960-PPQ `MusicalTick` with `sampleForMusicalTick`; session `PianoRollSequence` / `PianoRollNote` with stable ids, half-open tick intervals, pitch 0..127, velocity 1..127, session root pitch (default 60); clip `gainDb`/`pan`/`loopEnabled`/`loopLengthTicks`; schema 4 validation
- `essekstudio_engine` — `PreparedPattern` one-cycle compile, `PreparedArrangement` unique-Pattern clip descriptors, `PreparedPianoRoll` finite note compile, `SamplerEngine` repeating pattern, Song-mode arrangement, and duration-gated pitched Piano Roll voices on the shared 32-voice pool, `OfflineRenderer` reusing `compileSnapshot` / `mixPreparedClips` / sampler mix. PlaybackMode Pattern / Song / Piano Roll is session-only
- `essekstudio_app` — Arrangement / Piano Roll workspace tabs; Piano Roll grid with piano keys, bar/beat ruler, snap, source selector, root pitch, note rectangles, drag move/resize, and selected-note inspector; existing Import WAV, Save/Open, Export WAV, playlist, Channel Rack, transport, BPM, Swing%, Pattern/Song/Piano Roll mode, test tone, and Trigger Sample remain reachable
- `essekstudio_tests` — Catch2/CTest coverage including 960-PPQ constants, song-step conversion, tick-to-sample identity, note domain/editor operations, C4 display, pitched mix/seek/live-edit/mode isolation, schema-4 serialization without Piano Roll fields, Pattern/Song regressions, plus prior schema-4/arrangement/velocity/swing/sampler coverage

Device preferences remain per-machine at the JUCE user-application-data path, typically `C:\Users\<user>\AppData\Roaming\essekstudio\audio-device.xml`. That file is not a project document. Projects are `.essekstudio` directories containing `project.json`.

Transport still owns the playhead. Clips, scheduled sampler voices, pattern events, arrangement events, and Piano Roll notes render only while playing. Pattern, Song, and Piano Roll playback use compiled snapshot data and do not use the live Trigger Sample queue. Test tone is independent and mixes additively; it is excluded from project WAV export. ASIO is not enabled. Persistent Piano Roll clips, MIDI, mixer, plugins, autosave, and asset collection belong to later phases.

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
