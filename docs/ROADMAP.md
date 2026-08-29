# Roadmap

0. Bootstrap: build, tests, planning documents, and native shell.
1. Audio foundation: device lifecycle, transport shell, meter, test tone, xrun/error state.
2. Sample playback: WAV assets, clips, waveform, loops, offline WAV export.
3. Patterns: sampler, channel rack, steps, velocity/swing, playlist clips.
4. Piano roll and MIDI: notes, internal instrument, input, basic recording.
5. Mixer: channels, inserts, send, meters, routing validation.
6. VST3: helper scan, cache, approved plug-ins, editor/state/latency.
7. Reliability: recording, automation, save/load, undo, autosave, recovery.
8. Built-in tools: sampler improvements and core effects.
9. Personal workflow tools: analysis, tagging, templates, optional helpers.

Each phase starts only when the previous phase’s automated tests and manual acceptance checklist pass. No later phase is partially started during Phase 0.

Phase 1 (device, tone, transport shell, restart/recovery) is implemented. Phase 2A (WAV import, prepared clips, sample-accurate timeline playback, engineering timeline UI) is implemented. Phase 2B (schema 1 `.essekstudio` save/load and reopen) is implemented. Phase 2C (clip gain, stereo balance, sample-accurate looping, schema 2) is implemented. Phase 2D (deterministic offline 24-bit stereo PCM WAV export) is implemented. Phase 3A (deterministic one-shot sampler engine) is implemented. Phase 3B (session channel-rack / step pattern model and editor) is implemented. Phase 3C (sample-accurate repeating pattern playback from BPM and transport) is implemented. Phase 3D (per-step velocity and global session swing) is implemented. Phase 3E (schema 3 persistent Pattern collection and multiple Pattern management; selected-Pattern playback) is implemented. Phase 3F (schema 4 playlist Pattern clips and Song-mode arrangement) is implemented. Phase 4A (960 PPQ note model and DAW-style Piano Roll editor) is implemented. Phase 4B (sample-accurate pitched sampler playback of the Piano Roll, Pattern/Song/Piano Roll isolation) is implemented. Phase 4C (schema 5 persistent Piano Roll sequence collection; selected-sequence playback) is implemented. Phase 4D (schema 6 playlist Piano Roll clips and Song-mode pitched arrangement) is implemented. Phase 5A (schema 7 persistent mixer channels, Master, source routing, shared realtime/offline mixer graph, Mixer workspace) is implemented. Phase 5B (schema 8 insert FX chains on mixer inserts and Master; Utility Gain and Hard Clip built-ins; Mixer FX rack) is implemented. Phase 5C (persistent left Browser, filesystem/project-asset views, sample drag/drop into Channel Rack and Arrangement) is implemented. Phase 5D (bounded session undo/redo, dirty tracking, global shortcuts, gesture coalescing) is implemented. Phase 5E (Standard MIDI File import into persistent Piano Roll sequences/clips; PPQ-only) is implemented. Phase 5F (session-only live MIDI input/audition through the selected Piano Roll sequence; bounded SPSC queue; no recording) is implemented. MIDI recording, MIDI output, MIDI export, VST3, automation, probability, and microtiming are not started.
