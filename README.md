# essekstudio

`essekstudio` is a Windows 11 x64 desktop DAW written in C++20 with JUCE, CMake, and MSVC.

This repository currently contains **Phase 5G: VST3 audio-effect insert hosting**. Schema is **9**. It can import a short PCM WAV, place clips on an absolute tick timeline, apply static gain and stereo balance, loop a source region sample-accurately, save/reopen a schema 9 `.essekstudio` project with an ordered Pattern collection, playlist Pattern clips, an ordered Piano Roll sequence collection, playlist Piano Roll clips, a persistent mixer (Master plus regular inserts), ordered insert FX chains (Utility Gain, Hard Clip, and hosted VST3 audio effects), live MIDI audition, and a left Browser for project assets, local WAV/MIDI files, and scanned VST3 effects. Samples can be dragged from Browser into Channel Rack (PatternChannel) or Arrangement (audio clip) through the existing asset pipeline. Project edits share one bounded undo history (Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y). Export a frozen project to a 24-bit stereo PCM WAV, trigger one-shot sampler playback from prepared assets, manage multiple Patterns and Piano Roll sequences, loop the selected Pattern in Pattern mode, play arranged Pattern clips and Piano Roll clips in Song mode, and play the selected persistent pitched-note sequence in Piano Roll mode. Audio clips, Pattern channels, and Piano Roll sequences route through mixer inserts and their insert FX into Master. PlaybackMode, Browser UI state, undo history, and live MIDI device selection are not saved. Schema 1–8 projects load with the documented migrations and are not rewritten until an explicit save. VST3 instrument hosting is not started.

## Current status

Phase 5G (VST3 audio-effect insert hosting) on top of Phase 5F–5A/4D–0:

- `essekstudio_core` — JUCE-free `ProjectDocument` owning Tempo, Swing, Patterns, Pattern clips, Piano Roll sequences, Piano Roll clips, and `MixerContents` (Master + ordered `MixerChannel`s with EntityId, milli-dB volume, milli-pan, mute, solo, and 0..8 `MixerFxSlot`s including `externalPlugin` descriptor + state); source `mixerChannelId` on audio clips, Pattern channels, and Piano Roll sequences; schema 9 validation; session-only `ProjectHistory` of compact `ProjectContents` snapshots (bound 256) and `ShortcutRouter`
- `essekstudio_engine` — `PreparedMixer` compiled outside the callback; `MixerEngine` shared by `AudioEngine` and `OfflineRenderer`; `PluginCatalog` / `PluginRuntimeHost` / `Vst3HostedProcessor`; mock hosted processors for tests. PlaybackMode Pattern / Song / Piano Roll is session-only.
- `essekstudio_app` — persistent left Browser across Arrangement / Piano Roll / Mixer including Plugins scan; Undo/Redo; Mixer FX rack VST3 chooser/editor/missing recovery
- `essekstudio_tests` — Catch2/CTest coverage including hosted mock lifecycle/state/render plus prior Phase 0–5F regressions

Device preferences remain per-machine at the JUCE user-application-data path, typically `C:\Users\<user>\AppData\Roaming\essekstudio\audio-device.xml`. The scanned VST3 catalog may persist at `plugin-catalog.xml` beside it. Those files are not project documents. Projects are `.essekstudio` directories containing `project.json`.

Transport still owns the playhead. Clips, scheduled sampler voices, pattern events, arrangement events, and Piano Roll notes render only while playing and then pass through the prepared mixer graph, including insert FX and hosted VST3 effects. Pattern, Song, and Piano Roll playback use compiled snapshot data and do not use the live Trigger Sample queue. Test tone is independent and mixes additively; it is excluded from project WAV export. ASIO is not enabled. VST3 **instruments**, MIDI into plugins, and sample audition belong to later phases.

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
