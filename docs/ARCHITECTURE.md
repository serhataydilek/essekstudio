# Architecture

`ProjectDocument` is the authoritative editable **project** model; JUCE UI components never own project state. UI commands mutate the document on the message thread. A non-real-time compiler transforms that document plus prepared assets into an immutable `EngineSnapshot`. The audio callback reads only the currently published snapshot. Phase 4C stores `PianoRollSequence` objects on `ProjectDocument`. Phase 4D stores `PianoRollClip` placements that reference those sequences. `PianoRollEditor` is a bound projection of the selected sequence; note widgets are not musical authority. Compile produces immutable `PreparedPianoRoll` from the selected sequence in Piano Roll mode, and `PreparedPianoRollArrangement` from playlist clips in Song mode; the callback never inspects the mutable collection.

Modules are `core` (JUCE-free model, time math, and session `ProjectHistory`), `engine` (device, transport, WAV preparation, snapshot compile/publish, rendering), `app` (JUCE UI), and `tests` (deterministic verification). `plugins` and `scanner` remain future modules.

## Persistent vs runtime state

Persistent Piano Roll (`essekstudio_core::PianoRollSequence` on `ProjectDocument`):

- `selectedPianoRollSequenceId`
- ordered sequences: identity, display name, referenced asset `EntityId`, root pitch (default 60)
- `PianoRollNote` values: `EntityId`, `startTick`, `lengthTicks`, pitch 0..127, velocity 1..127 (storage order is insertion order)

Session-only (not written to `project.json`):

- PlaybackMode Pattern / Song / Piano Roll (default Pattern)
- selected note, snap, scroll, zoom, drag/hover, workspace tab
- Browser folder, search, selection, width, and collapse
- undo/redo stacks, history cursor, saved-history token, keyboard bindings

Persistent/editor state (`essekstudio_core::ProjectDocument`):

- project identity and name
- audio assets (stable IDs, source path, original filename, source metadata, missing flag)
- audio tracks and clips (stable IDs, asset ID, timeline start, source offset, duration, gain dB, balance pan, loop enable, loop length)
- sequencer: Tempo (milli-BPM), Swing (milli-percent), `selectedPatternId`, ordered Pattern collection
- playlist: ordered Pattern clips (`id`, `patternId`, `startStep`, `lengthSteps`) and ordered Piano Roll clips (`id`, `sequenceId`, `startTick`, `lengthTicks`)
- piano roll: `selectedSequenceId` and ordered `PianoRollSequence` collection (including `mixerChannelId`)
- mixer: Master volume/mute/fxSlots and ordered regular `MixerChannel`s; audio clips, Pattern channels, and sequences persist `mixerChannelId`

Pattern collection (`essekstudio_core::Pattern` inside `ProjectDocument`):

- pattern identity (`EntityId`) and display name
- ordered sampler channels (`ChannelId`, `assetId`, `mixerChannelId`, `PatternStep { active, velocity }`)
- bounded step count (default 16, max 64)
- per-step velocity 1..127 (default 127)

That document round-trips through `essekstudio_engine::ProjectIo` as schema 9 `project.json` inside a `.essekstudio` directory. Schema 1 files load by existing clip migration then default sequencer, empty playlist, default Piano Roll, default mixer routing, and empty FX chains. Schema 2 files load with default sequencer, empty playlist, default Piano Roll, and default mixer. Schema 3 files load with an empty Pattern-clip playlist, default Piano Roll, and default mixer. Schema 4 files load with a default empty Piano Roll sequence and default mixer. Schema 5 files load with an empty Piano Roll clip vector and default mixer. Schema 6 files load with default mixer routing for every source. Schema 7 files load with empty FX chains on existing mixer channels. Schema 8 files load with built-in FX only (no VST slots). Opening a legacy file does not rewrite it; an explicit save writes schema 9. JSON parsing uses already-pinned `juce::JSON` at the engine boundary; `ProjectDocument` stays JUCE-free. `missing` (assets and unavailable VST3 slots) is runtime-only. Linear gain multipliers, mixer linear gains, pan coefficients, FX linear gains/thresholds, and sample loop coordinates are compile-time only. Prepared Pattern/arrangement/Piano Roll sample positions, phase increments, PlaybackMode, and `AudioPluginInstance` pointers are never persisted.

Runtime/prepared state (`essekstudio_engine`):

- decoded in-memory PCM (`PreparedAsset`)
- waveform min/max envelopes
- `EngineSnapshot` buffers and clip descriptors at the current render sample rate
- snapshot mailbox publish/reclaim
- device, transport, meters, test tone, CPU/xrun diagnostics
- sampler compile input, `SamplerEngine` voice pool (per-voice gain, mixer channel index, optional gated/pitched phase state, live-MIDI channel/pitch/token), live sampler trigger queue, live MIDI 1024-slot SPSC, compiled `PreparedPattern` (one cycle, including event gain, milli-percent, and mixer index), compiled `PreparedArrangement` (unique Patterns plus bounded clip descriptors), compiled `PreparedPianoRoll` (finite notes from the selected sequence), compiled `PreparedPianoRollArrangement` (unique referenced sequences plus bounded clip descriptors), compiled `PreparedLiveMidiInstrument` (selected-sequence source/root/route plus 128 pitch and velocity tables), compiled `PreparedMixer` (linear gains, pan coefficients, mute/solo enabled flags, prepared insert/Master FX chains), and session PlaybackMode

JUCE audio-device objects, MIDI input device selection, and decoded buffers are not project state. The UI never mutates a snapshot the callback is rendering. Sampler triggers, live one-shots, live MIDI audition, compiled Pattern/arrangement/Piano Roll event sample positions, prepared mixer gains, prepared FX parameters, and PlaybackMode are runtime state and are not written to `project.json`. Musical sequencer, playlist Pattern clips, playlist Piano Roll clips, Piano Roll sequence state, mixer channels, source routing, built-in FX slots, and VST3 insert descriptors/state are persisted under schema 9. Editor snap/selection/scroll, Mixer strip selection, Browser folder/search/width, undo/redo history, MIDI input device selection, and the KnownPluginList catalog remain session-only (catalog may also persist under application data, never in project.json).

## Musical tick domain (Phase 4A / 4B)

Pitched notes use `MusicalTick` at 960 PPQ (`ticksPerQuarter = 960`, `ticksPerSixteenth = 240`). This is not `TimelineTime` (28,224,000 ticks/second). Phase 4B maps absolute ticks with `sampleForMusicalTick(tick, rate, milliBpm)` using checked nearest-sample half-up rational arithmetic. Pattern Swing is not applied. Phase 3 song steps convert with `tickForSongStep(n) = n * 240`. See `docs/PIANO_ROLL.md`.

## Timeline unit

Absolute timeline time is integer ticks at `28,224,000` ticks per second. That rate is an integer multiple of 44.1/88.2/176.4 kHz and 48/96/192 kHz, so conversions at those device rates are exact with 64-bit integer rounding:

`samplesToTicks(samples, rate) = (samples * ticksPerSecond + rate/2) / rate`

Clip positions are stored in ticks, never as the current device sample index. There is no tempo map in Phase 2D.

## Asset and clip model

`AudioAsset`: `id`, `sourcePath`, `originalFileName`, `sourceSampleRate`, `sourceChannelCount`, `sourceFrameCount`, `missing`.

`AudioClip`: `id`, `assetId`, `trackId`, `timelineStartTicks`, `sourceOffsetTicks`, `durationTicks`, `gainDb`, `pan`, `loopEnabled`, `loopLengthTicks`.

`durationTicks` is timeline length. `loopLengthTicks` is the repeating source region `[sourceOffsetTicks, sourceOffsetTicks + loopLengthTicks)` when looping is on. Disabled looping ignores `loopLengthTicks` and preserves Phase 2B playback.

`gainDb` is finite and in `[-96, +24]`. `0 dB` compiles to linear gain `1.0`. `pan` is a stereo **balance** in `[-1, +1]`: centre keeps both channels at the clip gain; positive pan attenuates left only; negative pan attenuates right only. There is no equal-power law and no crossfeed. Mono assets are duplicated to L/R before balance.

IDs are `EntityId` strings from `makeEntityId()` (two 16-hex `uint64` values). Vector indexes are not identity.

## WAV preparation

Phase 2A accepts PCM WAV only, via `juce::WavAudioFormat`. Supported: 1–2 channels, 8–192 kHz, at most `120 * 192000` source frames. Decode, resample, and waveform-envelope generation run on a dedicated worker plus the message thread. The audio callback never opens files.

Decoded assets stay fully in memory. Files above the limit are rejected rather than streamed.

Source/device rate mismatch is handled by pre-resampling the whole asset to the current engine rate on a non-RT thread (`juce::LagrangeInterpolator` when rates differ; memcpy when they match). Duration is preserved through tick conversion. A device rate change triggers async recompile; the callback skips clip mix until the published snapshot rate matches.

## Snapshot compile and ownership

`compileSnapshot` is pure and does not modify `ProjectDocument`. Unknown asset IDs fail the compile and the previous snapshot remains published. Known but missing/unprepared assets omit those clips, set a warning, and still succeed so playback can continue with silence for those clips. Invalid non-looped source ranges are clamped. Looped clips convert loop end from absolute ticks so repetitions cannot accumulate rounding error. Overlapping clips are summed in float with no limiter; internal peaks may exceed ±1.0. Gain/balance multipliers are computed once at compile time.

The mixer walks contiguous source spans between loop wraps. Source index is `sourceStart + ((timelineSample - clipStart) % loopLength)` when looping; otherwise `sourceStart + timelineOffset`. That is drift-free. The callback does not convert dB, parse JSON, or interpret domain objects.

Sampler sources are additional snapshot descriptors that point at the same `PreparedBuffer` PCM. Scheduled sampler triggers are absolute engine sample indices (unity gain unless a future path sets `PreparedSamplerTrigger::gain`). Repeating pattern playback is a one-cycle `PreparedPattern` on the same snapshot. Song-mode arrangement is a `PreparedArrangement` (unique referenced Patterns compiled once, plus bounded Pattern-clip descriptors) plus a `PreparedPianoRollArrangement` (unique referenced sequences compiled once, plus bounded Piano Roll clip descriptors). Piano Roll mode is a finite `PreparedPianoRoll` of note-on/off samples, prepared 32.32 phase increments, and captured velocity gain. `SamplerEngine` maps Pattern/Song ordinals with `sampleForPatternStep(..., milliPercent)` and Piano Roll ticks with `sampleForMusicalTick` (no swing). Song Piano Roll occurrences use absolute global ticks, not clip-start sample plus local rounded sample. Pattern/Trigger Sample stay ungated one-shots; Piano Roll notes are duration-gated pitched voices on the same 32-voice pool. Piano Roll clip end hard-gates those voices; Pattern clip end does not mute tails. See `docs/SAMPLER.md`, `docs/PATTERN.md`, and `docs/PIANO_ROLL.md`.

`SnapshotMailbox` publishes `unique_ptr<EngineSnapshot>` by atomic pointer plus an epoch. The callback `loadForAudio()` seqlock-retries until the epoch and pointer loads agree, then records that epoch. `peekPublished()` is for the message thread and does not claim the epoch. Retired snapshots are deleted only on a non-RT thread after the audio thread has observed the matching epoch. The callback never destroys a snapshot and never uses `shared_ptr`. The retry loop loads atomics only; it does not allocate, lock, or free.

Opening a project (`AudioEngine::openProject`) clears prepared assets, assigns the loaded document, publishes a fresh snapshot immediately so the previous project cannot keep sounding, then prepares existing WAV files on the worker. `setProject` remains the in-session edit path and keeps prepared assets whose IDs still match.

## Offline WAV export

`OfflineRenderer` is a non-realtime boundary. Export copies `ProjectDocument` at start so later UI edits cannot mutate the job. It prepares source WAVs with `decodeWavFile`, compiles a private `EngineSnapshot` through `compileSnapshot`, and renders finite blocks with the same `MixerEngine::mix` path used by the device callback (clip accumulation, sampler mix, channel FX, pan/fader/mute/solo, Master FX, Master gain/mute). It does not use `AudioDeviceManager`, the live `SnapshotMailbox`, wall-clock timing, or the diagnostic test tone. Snapshot-scheduled sampler triggers, compiled Pattern/Song playback, and compiled Piano Roll notes participate according to the session PlaybackMode; live UI sampler triggers and test tone do not.

The render range is half-open `[startTicks, endTicks)`. Default UI export is `0` to `projectEndTicks`, where `projectEndTicks` is the checked maximum of `clip.timelineStartTicks + clip.durationTicks`. In Pattern mode, if the selected Pattern has active steps, the end is at least 4 pattern cycles. In Song mode the end also covers `arrangementEndTicks` derived from the last Pattern-clip musical end and Piano Roll clip ends (`musicalTickToTimelineTicks`). In Piano Roll mode the end also covers the selected sequence `endTick()` converted through `musicalTickToTimelineTicks`. Empty or overflowing ranges fail instead of writing an ambiguous file. Output frame count is `ticksToSamples(endTicks) - ticksToSamples(startTicks)` at the explicit export sample rate (8 kHz–192 kHz, same band as prepared WAV assets). The first output frame is the sample at `startTicks`; rendering does not start at zero and discard prefix samples.

Internal mixing stays unclipped float. The 24-bit stereo PCM writer saturates to `[-1, +1]` only at that conversion boundary. There is no limiter, normaliser, dither control, or codec choice. Missing or unreadable assets omit those clips (silence) with a warning and still succeed if compilation otherwise succeeds, matching live snapshot behaviour. Corrupt files are treated the same way. Invalid loops or compile errors fail the export.

Destination writes use `destination.wav.tmp`, then `MoveFileExW` with `MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH`. Success is reported only after replacement. Failure deletes the temp file when safe and leaves an existing destination intact. That is a best-effort Windows replace, not a transactional filesystem. Cooperative cancellation is checked between blocks; a cancelled job does not promote the temp file.

Progress is `renderedFrames / totalFrames` and does not affect samples. The app runs export on a worker thread and posts UI updates with `SafePointer` on the message thread. Realtime playback may continue from the live mailbox independently.

## Callback path

JUCE callback → transport command drain → hosted `applyPending` → `MixerEngine::mix` (clips and sampler voices into per-insert scratch → channel insert FX including hosted VST3 `processBlock` on that scratch → pan/volume/mute/solo → Master sum → Master FX → Master gain/mute) → transport advance → additive test-tone mix → atomic peak store.

Clips, scheduled sampler voices, pattern events, arrangement events, and Piano Roll notes render only while transport is playing. Test tone remains independently toggleable. Live sampler triggers are consumed on the next playing mix block. Compile emits only one sequencer for the current PlaybackMode, so Pattern looping, Song arrangement, and Piano Roll mode notes are not mixed together. Song arrangement includes Pattern clips and Piano Roll clips in that one Song snapshot. Pattern and arrangement scheduling uses transport sample position and `sampleForPatternStep` (including swing). Piano Roll scheduling uses `sampleForMusicalTick` with no swing. The callback does not read `Pattern`, playlist vectors, `PianoRollSequence`, `selectedPianoRollSequenceId`, `ProjectDocument`, or JUCE widgets.

## UI

The Phase 5G shell keeps a persistent left Browser beside Arrangement / Piano Roll / Mixer workspace tabs. Shared chrome has Import WAV, Save/Open, Undo/Redo, Export WAV, clip gain/pan/loop, transport, BPM, Swing%, **Pattern / Song / Piano Roll** mode, MIDI Input, test tone, Trigger Sample, and device diagnostics. Browser lists Project Assets, local WAV / MIDI files, and a Plugins section (Scan / compatible VST3 effects). Samples drag onto Channel Rack or the Arrangement audio lane; MIDI files drag onto the Piano Roll workspace or Arrangement Piano Roll lane. Mixer strips stay compact; a selected insert or Master shows a compact FX rack including VST3 slots. Mixer strip selection, Browser folder/search/width, and undo history are session-only. Widgets are not musical authority. It is not the final DAW UI.

## Not in Phase 5G

VST3 instruments, MIDI into VST3, AU/CLAP/LV2, sample audition, time stretching, sample slicing, BPM/key detection, waveform editing, send tracks, aux buses, arbitrary routing, sidechain, automation, plugin delay compensation, sandboxing, recording, MIDI output/clock, MIDI file export, tempo-map import, persisted undo history, MP3/FLAC, stems, normalisation, or schema 10.
