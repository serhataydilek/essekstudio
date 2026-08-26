# Channel rack, step pattern, and sample-accurate playback

Phase 3B added a **session-only** pattern / channel-rack domain model and a minimal editor. Phase 3C turns that runtime `Pattern` into deterministic, sample-accurate repeating sampler playback.

Schema stays **2**. Pattern, channels, steps, and tempo are not written to `project.json`.

## Pattern (Phase 3B)

`essekstudio_core::Pattern` is the authoritative runtime object. It is JUCE-free.

- Identity: `EntityId` from `makeEntityId()`, independent of container position
- Default name: `Pattern 1`
- Default step count: **16**
- Allowed step count: **1..64** (`minPatternStepCount` / `maxPatternStepCount`)
- Invalid counts (0, negative, > 64) are **rejected**; state is unchanged
- Increase preserves `[0, oldCount)` and appends inactive steps
- Decrease keeps `[0, newCount)` and drops the rest

## Channel

`PatternChannel`:

- `id` — stable `EntityId`
- `assetId` — project `AudioAsset` identity (no PCM, no `PreparedBuffer`)
- `steps` — exactly `pattern.stepCount()` binary `PatternStep` values (`active` true/false)

Channel order is the vector order. `addChannel` appends. `removeChannel` deletes by id. `moveChannel` reorders without changing ids. Duplicate `assetId`s are allowed as separate channels.

Empty `assetId` is rejected.

## Missing assets

A channel always keeps the `assetId` it was created with. If the project has no such asset, or the asset is marked `missing`, the channel stays. It is **not** rebound to another asset. `describeChannelRack` labels this `missing asset` or `filename (missing)` and sets `assetMissing`.

At compile time a missing or unprepared channel produces **no prepared playback event**. The Pattern is not mutated. Valid channels still compile.

## Steps

Phase 3C steps remain binary. There is no velocity, probability, pitch, ratchet, swing, or micro-timing.

## Musical timing (Phase 3C)

- BPM means quarter-note beats per minute
- time signature is conceptually fixed 4/4
- one Pattern step is one **sixteenth note**
- 4 steps per quarter-note beat
- `stepCount` changes **pattern length**, it does not squeeze more steps into one bar
  - 16 steps = 4 beats / 1 bar
  - 32 steps = 8 beats / 2 bars
  - 64 steps = 16 beats / 4 bars

## Tempo

`essekstudio_core::Tempo` is the single runtime tempo object. There is no tempo map.

- representation: integer **milli-BPM** (`120000` = 120.000 BPM)
- default: `120000`
- range: `20000..300000` (20..300 BPM)
- invalid `setBpm` / `setMilliBpm` returns false and leaves state unchanged

Tempo is session-only. It is not serialized.

## Step-to-sample formula

Authoritative mapping from absolute musical step ordinal `n` (n ≥ 0) to engine sample:

```
sampleForPatternStep(n) = (n * sampleRate * 15000 + milliBpm / 2) / milliBpm
```

This is nearest-sample rounding (half rounds away from zero for n ≥ 0) of:

```
n * sampleRate * 15 / BPM
```

where `BPM = milliBpm / 1000`. Equivalently, a sixteenth is `sampleRate * 60 / (BPM * 4)`.

`n = 0` is sample 0. Every boundary is computed from the **absolute** ordinal, never by adding a rounded step duration to a running position. Fractional error stays bounded and does not accumulate from step to step or cycle to cycle.

At 120 BPM / 48000 Hz a sixteenth is exactly 6000 samples: 0, 6000, 12000, …

At 120 BPM / 44100 Hz a sixteenth is 5512.5 samples. Nearest rounding yields 0, 5513, 11025, 16538, 22050, … Repeatedly adding `round(5512.5) = 5513` would drift (`11026` at n=2) and is rejected.

## Prepared playback

Control/message-thread compile (`compileSnapshot` + `compilePreparedPattern`) turns:

`Pattern` + milli-BPM + integer sample rate + prepared assets

into an immutable `EngineSnapshot::preparedPattern`:

- `stepCount`, `milliBpm`, `sampleRate`
- `events`: **one cycle** of `PreparedPatternEvent { stepIndex, sourceIndex, channelOrder }`

Events are sorted by `(stepIndex, channelOrder, sourceIndex)`. Simultaneous triggers share an engine sample and keep Pattern channel order.

PCM is not copied. Files are not decoded in the scheduler. Sources reuse existing `PreparedBuffer`s.

The audio callback never reads the mutable `Pattern`, never reads JUCE widgets, and never walks live channel vectors.

## One cycle, unbounded repetition

Realtime playback is conceptually infinite. Phase 3C does **not**:

- expand thousands of `SamplerTriggerSpec`s
- use the Phase 3A 1024 scheduled-trigger compile cap as a duration horizon
- grow an event vector over time
- append future events from a background thread

One cycle is compiled. For render interval `[blockStart, blockEnd)` the mixer computes which cycle occurrences intersect that half-open range:

```
absoluteStepOrdinal = cycleIndex * patternStepCount + patternStepIndex
sample = sampleForPatternStep(absoluteStepOrdinal)
```

Cycle 0 of a 16-step pattern is steps `0..15`. Cycle 1 uses absolute ordinals `16..31`, mapped back to pattern steps `0..15`. Cycle length is derived from the same absolute formula, not from adding a rounded cycle duration.

## Deterministic order

When several events share a sample:

1. engine sample position
2. Pattern channel order
3. step index
4. `sourceIndex` only as a final compile-time tie-break

This order is independent of block size, realtime vs offline, and repeated runs. It matters when the 32-voice pool steals.

## Transport

Pattern musical origin is transport sample 0 = cycle 0, step 0. There is no second pattern clock, no JUCE Timer, and no wall-clock sequencer.

- Stopped transport does not start pattern events (the callback mixes clips/sampler only while playing, matching existing clip behaviour)
- Play from sample 0 starts step 0
- Return-to-start then Play reproduces the same schedule
- Musical position is the transport sample count, not callback count

Existing Play / Stop / Return to Start are the pattern transport. There is no second Play button and no moving step playhead in Phase 3C.

## Block interval

An event at `blockStart` belongs to that block. An event at `blockEnd` belongs to the next block. Events are neither duplicated nor skipped nor shifted by one sample.

## Sampler integration

Pattern events enter `SamplerEngine` through `firePatternEvents` / late reconstruct, the same 32-voice one-shot path as snapshot-scheduled `PreparedSamplerTrigger`s.

They do **not** use the Phase 3A live Trigger Sample SPSC queue. That queue remains a development control that starts at the next mixed block. Pattern playback works with that queue empty. Manual Trigger Sample is unchanged.

Overlapping one-shots sum. A voice that starts on the last step of a cycle continues into the next cycle; cycle wrap does not mute tails. New cycle events may overlap those tails. Voice capacity remains Phase 3A steal behaviour.

## Realtime safety and live edits

`SamplerEngine::mix` does not allocate, decode, take locks, or touch the filesystem. Prepared pattern data is published with the existing snapshot mailbox.

Pattern/tempo edits run on the UI/control thread, rebuild an immutable snapshot, and become audible at the next published snapshot on a normal block boundary:

- already-started voices continue (the voice pool is **not** reset on snapshot generation change)
- future events use the new schedule
- intra-callback sample-exact UI edits are not attempted

A transport position discontinuity (seek / non-contiguous `blockStart`) still resets and reconstructs late-overlapping voices, including pattern voices.

## Realtime / offline

There is one timing function: `sampleForPatternStep`. Offline export/render uses the same `preparedPattern` on a private snapshot and the same `SamplerEngine::mix`. Finite offline duration asks the scheduler for events in that interval; it does not pre-expand an unbounded trigger list.

UI export of a pattern with active steps uses `max(projectEndTicks, 4 pattern cycles)` so a pattern-only session can still export.

## UI

A BPM text field sits on the transport row (default 120, range 20–300). Invalid input is rejected and the displayed value reverts. Channel-rack edits call `AudioEngine::setPattern`, which republishes the prepared snapshot.

## Phase 3D boundaries

Not in Phase 3C: velocity, swing, probability, per-step microtiming, pattern persistence, pattern duplication, playlist pattern clips, multiple arranged patterns, MIDI, automation, tempo automation, time-signature editing, or a moving rack playhead.
