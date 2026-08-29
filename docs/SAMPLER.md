# One-shot sampler (Phase 3A)

Phase 3A adds a deterministic sampler playback primitive. It does not add a channel rack, pattern editor, swing, playlist pattern clips, or MIDI.

## Source model

A `SamplerSource` is a prepared project audio asset. Compile maps `SamplerCompileInput::sourceAssetIds` (and any trigger asset ids) onto `EngineSnapshot::samplerSources`. Each source stores a `bufferIndex` into the snapshot’s existing `PreparedBuffer` list. Clip playback and sampler playback share those buffers; the sampler does not decode, resample, or keep a second copy of PCM.

Unknown asset ids fail compile, matching clips. Known but missing/unprepared assets omit that source, set a warning, and skip its triggers.

## Trigger timing

A `SamplerTrigger` is an engine-sample index, not a wall-clock time and not a tick. A trigger scheduled for sample `N` begins at sample `N`: output frame `N` is source frame `0`. The half-open block `[blockStart, blockStart + blockSize)` fires triggers in that range, so a trigger on a callback boundary belongs to the block that starts there.

Live UI triggers (`SamplerEngine::requestLiveTrigger`) use the same 16-slot lock-free SPSC pattern as transport commands. They start at the beginning of the next mixed block. Snapshot-scheduled triggers are the deterministic path used by tests and offline render.

## Voices

`SamplerEngine` holds a fixed pool of **32** voices. An ungated one-shot (`gated = false`, `pitched = false`) reads the source from the chosen frame until the prepared buffer ends, then becomes inactive and reusable. There is no loop or time-stretch on that path. Each voice stores a scalar **gain** captured at start and a **mixerChannelIndex** captured at start. Pattern velocity compiles to that gain (`velocity / 127`, with 127 as exactly `1.0f`). Mixer fader/pan/mute/solo are channel processing and apply to already-running voices from the next snapshot. Source reroutes keep the captured mixer index for that voice. Scheduled `PreparedSamplerTrigger`s and live Trigger Sample default to unity gain; Trigger Sample uses mixer index 0 (first insert). Trigger Sample therefore passes through that insert's FX chain and Master FX. Mixer FX are never bypassed for Pattern, Song, Piano Roll, or Trigger Sample.

Phase 4B Piano Roll notes use the same pool as duration-gated pitched voices: `gated = true`, `pitched = true`, prepared `phaseIncrementQ32`, `sourcePhaseQ32`, and `noteOffSample`. Note-off is a hard gate. Source natural end also stops the voice. Unity increment with zero fraction uses the existing integer mix span. Non-unity uses per-sample linear interpolation and does not read past the last source frame.

Overlapping triggers or notes of the same source occupy distinct voices and **sum**, each at its captured gain. Same-pitch Piano Roll overlaps are independent; note-off does not key by pitch. There is no normalisation by voice count. Changing Pattern velocity, Piano Roll pitch/velocity/length, or root pitch after a voice has started does not change that voice.

When a render block is not contiguous with the previous block, the pool resets except for active live MIDI voices. Triggers, pattern events, arrangement events, Piano Roll mode notes, and Piano Roll arrangement notes whose voices still overlap the new block are reconstructed at the matching source frame or 32.32 phase so a nonzero offline start stays sample-accurate. A new snapshot generation (pattern/tempo/Piano Roll/arrangement republish) does **not** reset voices: already-started voices continue and future events use the new prepared schedule.

## Capacity

If all 32 voices are active, the next start **steals** the voice with the oldest `startSample`, then the lowest pool index. That policy is deterministic. The live queue drops the oldest command if it overflows, matching `TransportClock`.

Compile keeps at most `1024` scheduled `SamplerTriggerSpec`s after sorting by `(startSample, sourceIndex)`. Repeating pattern playback does **not** use that list or that cap as a duration horizon. One pattern cycle is stored as `PreparedPattern` and repeated by absolute step-ordinal math.

## Realtime safety

`SamplerEngine::mix` is the callback path. It does not allocate, take locks, decode, log, or touch the filesystem. PCM must already be in the published snapshot. The live queue is a bounded SPSC of `uint32_t`. UI `Trigger Sample` only pushes that queue.

## Render graph

The shared graph is:

clear → `mixPreparedClips` → `SamplerEngine::mix` → transport advance → test tone (live only)

Offline export uses the same clip mixer and sampler mixer with a private snapshot and a `SamplerEngine` that lives for the job. Test tone stays live-only. Realtime-style block rendering and `renderOfflineToBuffers` match for identical snapshots.

Sampler schedule state is **not** project data. Musical sequencer, playlist, and Piano Roll sequence state (Patterns, Tempo, Swing, selectedPatternId, Pattern clips, Piano Roll clips, selectedPianoRollSequenceId, sequences, notes, per-sequence root) is schema **6**. Prepared event sample positions, phase increments, and PlaybackMode are never persisted.

## Phase 3B / 3C / 3D / 3E / 3F

Phase 3B stores Patterns and steps. Phase 3C compiles `enumerateActiveSteps` plus Tempo into a one-cycle `PreparedPattern` on the snapshot. Phase 3D adds compiled per-event gain from step velocity and milli-percent swing. Phase 3E persists the Pattern collection in the project and compiles **only the selected Pattern** in Pattern mode. Phase 3F adds `PreparedArrangement`: unique referenced Patterns compiled once, bounded playlist clip descriptors, and Song-mode scheduling from absolute song ordinals. Repetitions are not pre-expanded. `SamplerEngine` starts one-shots with the event’s captured gain. Clip end does not mute tails.

The Phase 3A live `requestLiveTrigger` queue is **not** the sequencer path. It remains a development one-shot at the next mixed block start, always at unity gain.

Phase 5F live MIDI uses a **separate** 1024-slot SPSC. Overflow panics live-MIDI voices only; it does not drop-oldest like Trigger Sample. See `docs/LIVE_MIDI.md`.

Phase 4C Piano Roll notes are project-owned sequence state compiled into `PreparedPianoRoll` only in Piano Roll playback mode, from the selected sequence. Phase 4D compiles playlist Piano Roll clips into `PreparedPianoRollArrangement` only in Song mode. Sequence notes are not Pattern events. Piano Roll clip end hard-gates pitched voices; Pattern clip end does not mute one-shot tails. See `docs/PIANO_ROLL.md`.
