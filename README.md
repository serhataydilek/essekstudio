# essekstudio

A free, open source music studio (DAW) for Windows, made for every kind of music maker. Written in C++20 with [JUCE](https://juce.com).

> **Early development.** Unsaved work is now protected (see [Your work](#your-work)), but plugins and native Windows dialogs still need testing on real computers, so keep a copy of anything important. See the [workplan](docs/PRODUCT_WORKPLAN.md) for known problems and what comes next.

## What works today

- **Patterns:** a channel rack with up to 64 steps, per-step velocity and swing
- **Piano Roll:** notes with pitch, length and velocity, played by a sample or a VST3 instrument
- **Arrangement:** audio, Pattern and Piano Roll clips on one timeline
- **Mixer:** volume, pan, mute, solo and up to 8 effects per channel, including VST3 effects
- **MIDI:** play live from a keyboard, record into the Piano Roll, import `.mid` files
- **Projects:** save, open, earlier versions, crash recovery, undo and redo, export to 24-bit WAV

Not there yet: recording from a microphone, automation, zooming and dragging in the arrangement, built-in effects beyond gain and hard clip, and testing with real third-party plugins. Only WAV audio files can be imported.

## Try it

There is no installer yet. Every successful [build](https://github.com/serhataydilek/essekstudio/actions/workflows/build.yml) has an `essekstudio-windows-x64` download at the bottom of its page (you need to be signed in to GitHub). If Windows reports a missing `VCRUNTIME` or `MSVCP` file, install the [Microsoft Visual C++ Redistributable](https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist).

## Build it yourself

You need Windows 11 x64, Git, and Visual Studio 2022 or its Build Tools with the C++ workload. CMake 3.29 or newer is included with Visual Studio.

```powershell
git clone --recurse-submodules https://github.com/serhataydilek/essekstudio.git
Set-Location essekstudio
cmake --preset vs2022-release
cmake --build --preset vs2022-release --parallel
ctest --preset vs2022-release --parallel 4
```

If you already cloned without submodules, run `git submodule update --init --recursive`.

Then start the app:

```powershell
.\build\vs2022-release\apps\essekstudio_app\essekstudio_app_artefacts\Release\essekstudio_app.exe
```

Use `vs2022-debug` instead of `vs2022-release` for a debug build. The Ninja presets need an **x64 Native Tools Command Prompt for VS 2022**. If `cmake` on your `PATH` is an unrelated copy, use the one inside Visual Studio, under `Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin`.

### Linux

Linux is not a supported platform yet, but the code is built and tested there to keep it portable. The packages and commands are in [the build workflow](.github/workflows/build.yml).

## Code layout

| Folder | Contents |
| --- | --- |
| `libs/essekstudio_core` | Project model, music timing, undo. Does not use JUCE. |
| `libs/essekstudio_engine` | Audio engine, mixer, sampler, plugin hosting, file reading and writing |
| `apps/essekstudio_app` | The user interface |
| `tests` | Automated tests (Catch2) |
| `docs` | Design documents. Start with [ARCHITECTURE.md](docs/ARCHITECTURE.md). |

JUCE and Catch2 are pinned Git submodules, so a build downloads nothing else.

### Your work

- A project is a folder ending in `.essekstudio`. Saving copies its samples into the folder, so you can move the whole folder to another computer. Plugins must be installed there separately.
- While you have unsaved changes, essekstudio keeps a recovery copy, updated at most every 30 seconds. After a crash it offers that copy at the next start.
- The last 10 saved versions are under **Project... > Earlier versions**.
- If something goes wrong, **Project... > Show log folder** opens the log and any crash reports. Nothing is sent anywhere. A crash report (`.dmp`) can contain fragments of your project and file names, so look at who you share it with.

Audio device settings, the plugin list, recovery copies and logs are kept per computer in `%APPDATA%\essekstudio`.

## Contributing

Bug reports, ideas, plugin test results and code are all welcome. See [CONTRIBUTING.md](CONTRIBUTING.md).

## Licence

essekstudio is free software under the [GNU Affero General Public License, version 3](LICENSE). You can use, study, change and share it. If you share a changed version, you must share its source code under the same licence. The music you make with it is yours.

Third-party components are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
