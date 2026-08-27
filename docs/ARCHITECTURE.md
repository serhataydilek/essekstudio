# Architecture

`ProjectDocument` is the authoritative editable **project** model; JUCE UI components never own project state. UI commands mutate the document on the message thread. A non-real-time compiler transforms that document plus prepared assets into an immutable `EngineSnapshot`. The audio callback reads only the currently published snapshot. Phase 4A adds a session-only `PianoRollSequence` owned by the app control layer (`PianoRollEditor`), not by `ProjectDocument` and not by note widgets. It is not compiled into the snapshot.

Modules are `core` (JUCE-free model and time math), `engine` (device, transport, WAV preparation, snapshot compile/publish, rendering), `app` (JUCE UI), and `tests` (deterministic verification). `plugins` and `scanner` remain future modules.

## Persistent vs runtime state

Session Piano Roll state (`essekstudio_core::PianoRollSequence`, not on `ProjectDocument`):

- sequence identity, display name, referenced asset `EntityId`
- `PianoRollNote` values: `EntityId`, `startTick`, `lengthTicks`, pitch 0..127, velocity 1..127, insertion order

Persistent/editor state (`essekstudio_core::ProjectDocument`):

- project identity and name
- audio assets (stable IDs, source path, original filename, source metadata, missing flag)
- audio tracks and clips (stable IDs, asset ID, timeline start, source offset, duration, gain dB, balance pan, loop enable, loop length)
- sequencer: Tempo (milli-BPM), Swing (milli-percent), `selectedPatternId`, ordered Pattern collection
- playlist: ordered Pattern clips (`id`, `patternId`, `startStep`, `lengthSteps`)

Pattern collection (`essekstudio_core::Pattern` inside `ProjectDocument`):

- pattern identity (`EntityId`) and display name
- ordered sampler channels (`ChannelId`, `assetId` + `PatternStep { active, velocity }`)
- bounded step count (default 16, max 64)
- per-step velocity 1..127 (default 127)

That document round-trips through `essekstudio_engine::ProjectIo` as schema 4 `project.json` inside a `.essekstudio` directory. Schema 1 files load by existing clip migration then default sequencer state. Schema 2 files load with default sequencer state. Schema 3 files load with an empty Pattern-clip playlist. Opening a legacy file does not rewrite it; an explicit save writes schema 4. JSON parsing uses already-pinned `juce::JSON` at the engine boundary; `ProjectDocument` stays JUCE-free. `missing` is runtime-only and is recomputed from the filesystem on load. Linear gain multipliers and sample loop coordinates are compile-time only. Prepared Pattern sample positions and PlaybackMode are never persisted.

Runtime/prepared state (`essekstudio_engine`):

- decoded in-memory PCM (`PreparedAsset`)
- waveform min/max envelopes
- `EngineSnapshot` buffers and clip descriptors at the current render sample rate
- snapshot mailbox publish/reclaim
- device, transport, meters, test tone, CPU/xrun diagnostics
- sampler compile input, `SamplerEngine` voice pool (per-voice gain), live sampler trigger queue, compiled `PreparedPattern` (one cycle, including event gain and milli-percent), compiled `PreparedArrangement` (unique Patterns plus bounded clip descriptors), and session PlaybackMode

JUCE audio-device objects and decoded buffers are not project state. The UI never mutates a snapshot the callback is rendering. Sampler triggers, live one-shots, compiled `PreparedPattern` event sample positions, `PreparedArrangement` sample positions, PlaybackMode, and the Phase 4A `PianoRollSequence` are runtime state and are not written to `project.json`. Musical sequencer and playlist state is persisted under schema 4. Piano Roll notes remain session-only.

## Musical tick domain (Phase 4A)

Pitched notes use `MusicalTick` at 960 PPQ (`ticksPerQuarter = 960`, `ticksPerSixteenth = 240`). This is not `TimelineTime` (28,224,000 ticks/second) and is not converted to engine samples in Phase 4A. Phase 3 song steps convert with `tickForSongStep(n) = n * 240`. See `docs/PIANO_ROLL.md`.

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

Sampler sources are additional snapshot descriptors that point at the same `PreparedBuffer` PCM. Scheduled sampler triggers are absolute engine sample indices (unity gain unless a future path sets `PreparedSamplerTrigger::gain`). Repeating pattern playback is a one-cycle `PreparedPattern` on the same snapshot. Song-mode arrangement is a `PreparedArrangement`: unique referenced Patterns compiled once, plus bounded clip descriptors. `SamplerEngine` maps absolute song or pattern step ordinals to engine samples with `sampleForPatternStep(..., milliPercent)` and starts one-shots on the shared 32-voice pool at compiled event gain. See `docs/SAMPLER.md` and `docs/PATTERN.md`.

`SnapshotMailbox` publishes `unique_ptr<EngineSnapshot>` by atomic pointer plus an epoch. The callback `loadForAudio()` seqlock-retries until the epoch and pointer loads agree, then records that epoch. `peekPublished()` is for the message thread and does not claim the epoch. Retired snapshots are deleted only on a non-RT thread after the audio thread has observed the matching epoch. The callback never destroys a snapshot and never uses `shared_ptr`. The retry loop loads atomics only; it does not allocate, lock, or free.

Opening a project (`AudioEngine::openProject`) clears prepared assets, assigns the loaded document, publishes a fresh snapshot immediately so the previous project cannot keep sounding, then prepares existing WAV files on the worker. `setProject` remains the in-session edit path and keeps prepared assets whose IDs still match.

## Offline WAV export

`OfflineRenderer` is a non-realtime boundary. Export copies `ProjectDocument` at start so later UI edits cannot mutate the job. It prepares source WAVs with `decodeWavFile`, compiles a private `EngineSnapshot` through `compileSnapshot`, and renders finite blocks with the same `mixPreparedClips` and `SamplerEngine::mix` used by the device callback. It does not use `AudioDeviceManager`, the live `SnapshotMailbox`, wall-clock timing, or the diagnostic test tone. Snapshot-scheduled sampler triggers and compiled pattern playback participate; live UI sampler triggers and test tone do not.

The render range is half-open `[startTicks, endTicks)`. Default UI export is `0` to `projectEndTicks`, where `projectEndTicks` is the checked maximum of `clip.timelineStartTicks + clip.durationTicks`. In Pattern mode, if the selected Pattern has active steps, the end is at least 4 pattern cycles. In Song mode the end also covers `arrangementEndTicks` derived from the last Pattern-clip musical end. Empty or overflowing ranges fail instead of writing an ambiguous file. Output frame count is `ticksToSamples(endTicks) - ticksToSamples(startTicks)` at the explicit export sample rate (8 kHz–192 kHz, same band as prepared WAV assets). The first output frame is the sample at `startTicks`; rendering does not start at zero and discard prefix samples.

Internal mixing stays unclipped float. The 24-bit stereo PCM writer saturates to `[-1, +1]` only at that conversion boundary. There is no limiter, normaliser, dither control, or codec choice. Missing or unreadable assets omit those clips (silence) with a warning and still succeed if compilation otherwise succeeds, matching live snapshot behaviour. Corrupt files are treated the same way. Invalid loops or compile errors fail the export.

Destination writes use `destination.wav.tmp`, then `MoveFileExW` with `MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH`. Success is reported only after replacement. Failure deletes the temp file when safe and leaves an existing destination intact. That is a best-effort Windows replace, not a transactional filesystem. Cooperative cancellation is checked between blocks; a cancelled job does not promote the temp file.

Progress is `renderedFrames / totalFrames` and does not affect samples. The app runs export on a worker thread and posts UI updates with `SafePointer` on the message thread. Realtime playback may continue from the live mailbox independently.

## Callback path

JUCE callback → transport command drain → clip mix from the published snapshot (if playing and rates match) → sampler mix (scheduled triggers, prepared pattern events, prepared arrangement events, live Trigger Sample queue) from the same snapshot → transport advance → additive test-tone mix → atomic peak store.

Clips, scheduled sampler voices, pattern events, and arrangement events render only while transport is playing. Test tone remains independently toggleable. Live sampler triggers are consumed on the next playing mix block. All of these may sound together by additive mix. Pattern and arrangement scheduling uses transport sample position and `sampleForPatternStep` (including swing); it does not read `Pattern`, playlist vectors, or JUCE widgets from the callback.

## UI

The Phase 4A shell keeps Phase 3F Arrangement tools and adds a workspace tab switch: **Arrangement** (timeline, Pattern playlist, Channel Rack) and **Piano Roll** (full remaining editor area). Shared chrome still has Import WAV, Save/Open, Export WAV, clip gain/pan/loop, transport, BPM, Swing%, Pattern/Song mode, test tone, Trigger Sample, and device diagnostics. The Piano Roll is a dark DAW-style grid with a piano-key strip, bar/beat ruler, snap, source selector, and note rectangles. Widgets are not musical authority; `PianoRollEditor` on `AudioFoundationComponent` owns the session sequence. Notes produce no audio. It is not the final DAW UI.

## Not in Phase 4A

Note playback, pitched sampler voices, note-on/note-off scheduling, root-note mapping, Piano Roll persistence, playlist note clips, MIDI devices, MIDI file import/export, pitch bend, MIDI CC, sustain, automation lanes, tempo or swing automation, time-signature changes, Pattern ↔ note conversion, mixer, plugins, undo, MP3/FLAC, stems, or normalisation.
