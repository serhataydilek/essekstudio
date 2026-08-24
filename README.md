# essekstudio

`essekstudio` is a Windows 11 x64 desktop DAW written in C++20 with JUCE, CMake, and MSVC.

This repository currently contains **Phase 0A: repository and build foundation**. It builds a static core library, a minimal JUCE window, and Catch2 unit tests. It does not implement audio devices, transport, sequencing, plugins, persistence, or other DAW features.

## Current status

Phase 0A only:

- `essekstudio_core` — JUCE-free static library with a deterministic version identifier
- `essekstudio_app` — minimal GUI that opens a titled window and closes cleanly
- `essekstudio_tests` — Catch2 tests registered with CTest

Audio engine, plugin hosting, scanner, and DAW UI belong to later phases.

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
