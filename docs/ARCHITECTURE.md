# Architecture

`ProjectDocument` is the authoritative editable model; JUCE UI components never own project state. UI commands mutate the document on the message thread. A non-real-time compiler transforms that document plus prepared assets into an immutable `EngineSnapshot`. The audio callback reads only the currently published snapshot.

Modules are `core` (JUCE-free model and time math), `engine` (device, transport, WAV preparation, snapshot compile/publish, rendering), `app` (JUCE UI), and `tests` (deterministic verification). `plugins` and `scanner` remain future modules.

## Persistent vs runtime state

Persistent/editor state (`essekstudio_core::ProjectDocument`):

- project identity and name
- audio assets (stable IDs, source path, original filename, source metadata, missing flag)
- audio tracks and clips (stable IDs, asset ID, timeline start, source offset, duration)

That document round-trips through `essekstudio_engine::ProjectIo` as schema 1 `project.json` inside a `.essekstudio` directory. JSON parsing uses already-pinned `juce::JSON` at the engine boundary; `ProjectDocument` stays JUCE-free. `missing` is runtime-only and is recomputed from the filesystem on load.

Runtime/prepared state (`essekstudio_engine`):

- decoded in-memory PCM (`PreparedAsset`)
- waveform min/max envelopes
- `EngineSnapshot` buffers and clip descriptors at the current render sample rate
- snapshot mailbox publish/reclaim
- device, transport, meters, test tone, CPU/xrun diagnostics

JUCE audio-device objects and decoded buffers are not project state. The UI never mutates a snapshot the callback is rendering.

## Timeline unit

Absolute timeline time is integer ticks at `28,224,000` ticks per second. That rate is an integer multiple of 44.1/88.2/176.4 kHz and 48/96/192 kHz, so conversions at those device rates are exact with 64-bit integer rounding:

`samplesToTicks(samples, rate) = (samples * ticksPerSecond + rate/2) / rate`

Clip positions are stored in ticks, never as the current device sample index. There is no tempo map in Phase 2A.

## Asset and clip model

`AudioAsset`: `id`, `sourcePath`, `originalFileName`, `sourceSampleRate`, `sourceChannelCount`, `sourceFrameCount`, `missing`.

`AudioClip`: `id`, `assetId`, `trackId`, `timelineStartTicks`, `sourceOffsetTicks`, `durationTicks`.

IDs are `EntityId` strings from `makeEntityId()` (two 16-hex `uint64` values). Vector indexes are not identity.

## WAV preparation

Phase 2A accepts PCM WAV only, via `juce::WavAudioFormat`. Supported: 1–2 channels, 8–192 kHz, at most `120 * 192000` source frames. Decode, resample, and waveform-envelope generation run on a dedicated worker plus the message thread. The audio callback never opens files.

Decoded assets stay fully in memory. Files above the limit are rejected rather than streamed.

Source/device rate mismatch is handled by pre-resampling the whole asset to the current engine rate on a non-RT thread (`juce::LagrangeInterpolator` when rates differ; memcpy when they match). Duration is preserved through tick conversion. A device rate change triggers async recompile; the callback skips clip mix until the published snapshot rate matches.

## Snapshot compile and ownership

`compileSnapshot` is pure and does not modify `ProjectDocument`. Unknown asset IDs fail the compile and the previous snapshot remains published. Known but missing/unprepared assets omit those clips, set a warning, and still succeed so playback can continue with silence for those clips. Invalid source ranges are clamped. Overlapping clips are summed in float with no limiter.

`SnapshotMailbox` publishes `unique_ptr<EngineSnapshot>` by atomic pointer plus an epoch. The callback `loadForAudio()` seqlock-retries until the epoch and pointer loads agree, then records that epoch. `peekPublished()` is for the message thread and does not claim the epoch. Retired snapshots are deleted only on a non-RT thread after the audio thread has observed the matching epoch. The callback never destroys a snapshot and never uses `shared_ptr`. The retry loop loads atomics only; it does not allocate, lock, or free.

Opening a project (`AudioEngine::openProject`) clears prepared assets, assigns the loaded document, publishes a fresh snapshot immediately so the previous project cannot keep sounding, then prepares existing WAV files on the worker. `setProject` remains the in-session edit path and keeps prepared assets whose IDs still match.

## Callback path

JUCE callback → transport command drain → clip mix from the published snapshot (if playing and rates match) → transport advance → additive test-tone mix → atomic peak store.

Clips render only while transport is playing. Test tone remains independently toggleable. Both may sound together by additive mix.

## UI

The Phase 2B shell can import a WAV, save/open a `.essekstudio` project directory, show one track lane with a prepared waveform envelope, numeric clip start/offset, transport playhead derived from the engine clock, and compile/prepare status. It is an engineering slice, not the final DAW UI.

## Not in Phase 2B

Autosave, crash recovery, asset relink UI, clip gain/pan, looping, offline WAV export, mixer, MIDI, plugins, undo.
