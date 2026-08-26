# One-shot sampler (Phase 3A)

Phase 3A adds a deterministic sampler playback primitive. It does not add a channel rack, pattern editor, swing, playlist pattern clips, or MIDI.

## Source model

A `SamplerSource` is a prepared project audio asset. Compile maps `SamplerCompileInput::sourceAssetIds` (and any trigger asset ids) onto `EngineSnapshot::samplerSources`. Each source stores a `bufferIndex` into the snapshot’s existing `PreparedBuffer` list. Clip playback and sampler playback share those buffers; the sampler does not decode, resample, or keep a second copy of PCM.

Unknown asset ids fail compile, matching clips. Known but missing/unprepared assets omit that source, set a warning, and skip its triggers.

## Trigger timing

A `SamplerTrigger` is an engine-sample index, not a wall-clock time and not a tick. A trigger scheduled for sample `N` begins at sample `N`: output frame `N` is source frame `0`. The half-open block `[blockStart, blockStart + blockSize)` fires triggers in that range, so a trigger on a callback boundary belongs to the block that starts there.

Live UI triggers (`SamplerEngine::requestLiveTrigger`) use the same 16-slot lock-free SPSC pattern as transport commands. They start at the beginning of the next mixed block. Snapshot-scheduled triggers are the deterministic path used by tests and offline render.

## Voices

`SamplerEngine` holds a fixed pool of **32** voices. A voice is a one-shot: it reads the source from the chosen frame (usually 0) until the prepared buffer ends, then becomes inactive and reusable. There is no loop, pitch, speed, or time-stretch.

Overlapping triggers of the same source occupy distinct voices and **sum**. There is no normalisation by voice count.

When a render block is not contiguous with the previous block, the pool resets. Triggers and pattern events whose one-shots still overlap the new block are reconstructed at the matching source frame so a nonzero offline start stays sample-accurate. A new snapshot generation (pattern/tempo republish) does **not** reset voices: already-started one-shots continue and future events use the new prepared schedule.

## Capacity

If all 32 voices are active, the next start **steals** the voice with the oldest `startSample`, then the lowest pool index. That policy is deterministic. The live queue drops the oldest command if it overflows, matching `TransportClock`.

Compile keeps at most `1024` scheduled `SamplerTriggerSpec`s after sorting by `(startSample, sourceIndex)`. Repeating pattern playback does **not** use that list or that cap as a duration horizon. One pattern cycle is stored as `PreparedPattern` and repeated by absolute step-ordinal math.

## Realtime safety

`SamplerEngine::mix` is the callback path. It does not allocate, take locks, decode, log, or touch the filesystem. PCM must already be in the published snapshot. The live queue is a bounded SPSC of `uint32_t`. UI `Trigger Sample` only pushes that queue.

## Render graph

The shared graph is:

clear → `mixPreparedClips` → `SamplerEngine::mix` → transport advance → test tone (live only)

Offline export uses the same clip mixer and sampler mixer with a private snapshot and a `SamplerEngine` that lives for the job. Test tone stays live-only. Realtime-style block rendering and `renderOfflineToBuffers` match for identical snapshots.

Sampler schedule state is **not** project data. Schema remains **2**.

## Phase 3B / 3C

Phase 3B stores session patterns and binary steps. Phase 3C compiles `enumerateActiveSteps` plus session tempo into a one-cycle `PreparedPattern` on the snapshot. `SamplerEngine` schedules repeating cycles from transport sample 0 using `sampleForPatternStep`. Velocity can later become voice gain. Swing is a sample offset. Playlist pattern clips shift the trigger timeline.

The Phase 3A live `requestLiveTrigger` queue is **not** the sequencer path. It remains a development one-shot at the next mixed block start.
