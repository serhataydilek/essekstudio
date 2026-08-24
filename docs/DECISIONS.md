# Architecture decisions

## ADR-001: Windows C++20 JUCE desktop stack

Use Windows 11 x64, C++20, JUCE, CMake, and MSVC. This optimizes for the personal target platform and JUCE’s native GUI/audio/MIDI facilities. Browser/Electron, Python core, and cross-platform support are out of scope.

## ADR-002: Pinned source dependencies

Use JUCE 8.0.15 and Catch2 3.7.1 as Git submodules. Pins make the bootstrap reproducible without silently installing dependencies. JUCE licence review is required before distribution.

## ADR-003: Authoritative document and immutable render snapshots

Keep the document independent of UI and compile it into immutable engine snapshots. This protects the callback from structural mutation and supports offline rendering.

## ADR-004: Stable IDs and directory project format

Use immutable UUID-like IDs and a schema-versioned `.essekstudio` project directory with JSON manifest and separate opaque plug-in state.

## ADR-005: VST3 helper-process discovery

Scan VST3 plug-ins through a dedicated helper beginning in Phase 6. Normal playback sandboxing and delay compensation are separate later decisions.
