# Channel rack, step pattern, and sample-accurate playback

Phase 3B added a pattern / channel-rack domain model and a minimal editor. Phase 3C turns that `Pattern` into deterministic, sample-accurate repeating sampler playback. Phase 3D adds per-step velocity and global swing. Phase 3E persists the sequencer in **schema 3** and supports multiple Patterns; only the selected Pattern plays. Phase 3F adds persistent playlist Pattern clips and Song-mode arrangement in **schema 4**.

Schema is **8**. Schema 1, 2, 3, 4, 5, 6, and 7 still load. Opening a legacy file does not rewrite it; an explicit save writes schema 8.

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
- `mixerChannelId` — regular mixer insert this channel's sampler voices route through
- `steps` — exactly `pattern.stepCount()` `PatternStep` values (`active` plus stored `velocity`)

Channel order is the vector order. `addChannel` appends. `removeChannel` deletes by id. `moveChannel` reorders without changing ids. Duplicate `assetId`s are allowed as separate channels.

Empty `assetId` is rejected.

## Missing assets

A channel always keeps the `assetId` it was created with. If the project has no such asset, or the asset is marked `missing`, the channel stays. It is **not** rebound to another asset. `describeChannelRack` labels this `missing asset` or `filename (missing)` and sets `assetMissing`.

At compile time a missing or unprepared channel produces **no prepared playback event**. The Pattern is not mutated. Valid channels still compile.

## Steps and velocity

`PatternStep` is `{ active, velocity }`. `active` is authoritative for whether an event exists. Velocity is a stored integer in **1..127**, default **127**. It is not a second on/off flag.

- `setStepVelocity(channelId, stepIndex, velocity)` updates one step; invalid channel, index, or velocity (`< 1` or `> 127`) fails and leaves state unchanged
- `stepVelocity` returns the stored value, or `0` for invalid channel/index
- toggling `active` does not reset velocity
- resize preserves velocities for retained steps; newly grown steps default to 127
- newly added channels contain inactive steps at velocity 127

Linear gain is `velocity / 127`. Velocity 127 maps to exactly `1.0f` so Phase 3C unity playback is preserved. There is no dB curve, psychoacoustic curve, or normalisation by simultaneous voice count.

Voice gain is captured when the one-shot starts. Changing a step’s velocity republishes prepared state; already-running voices keep the gain they started with. Future triggers use the new gain.

There is no probability, pitch, ratchet, per-step pan, or micro-timing.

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

Tempo is project state (schema 3). It is stored as integer milli-BPM.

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

The four-argument overlay `sampleForPatternStep(n, sampleRate, milliBpm, milliPercent)` is the only swing-aware mapping. At milli-percent `50000` (50%) or for even `n` it calls the three-argument function, so straight timing is bit-identical to Phase 3C.

At 120 BPM / 48000 Hz a sixteenth is exactly 6000 samples: 0, 6000, 12000, …

At 120 BPM / 44100 Hz a sixteenth is 5512.5 samples. Nearest rounding yields 0, 5513, 11025, 16538, 22050, … Repeatedly adding `round(5512.5) = 5513` would drift (`11026` at n=2) and is rejected.

## Swing

`essekstudio_core::Swing` is one global session value. There is no per-pattern or per-channel swing.

- representation: integer **milli-percent** (`50000` = 50.000%, `66667` = 66.667%)
- default: `50000` (straight)
- range: `50000..75000` (50%..75%)
- invalid `setPercent` / `setMilliPercent` returns false and leaves state unchanged

Swing operates on pairs of sixteenth-note steps on the **absolute** musical grid, not on `patternStepIndex % 2` after a cycle wrap.

For pair `k`:

- even ordinal `2k` stays on the straight grid
- odd ordinal `2k+1` is quantized from musical position `2k + 2S` sixteenths, where `S` is the swing ratio
- the next pair start `2k+2` remains the original straight boundary

Examples at 48000 Hz / 120 BPM (sixteenth = 6000 samples, pair = 12000):

- 50%: 0, 6000, 12000
- 60%: 0, 7200, 12000
- 75%: 0, 9000, 12000

Odd Pattern lengths (15, 17, 31, …) are valid. Pattern content repeats at `stepCount`. Swing parity follows `absoluteStepOrdinal = cycleIndex * stepCount + stepIndex`. A 15-step pattern therefore maps local step 0 to ordinals 0, 15, 30, … so swing for that local step is even, odd, even across cycles. Cycle musical length remains exactly `stepCount` sixteenth units. Swing does not accumulate drift; pair starts always equal the straight absolute formula.

Odd-position sample:

```
sample = ((2k * 100000 + 2 * milliPercent) * sampleRate * 15000 + denom/2) / denom
denom  = 100000 * milliBpm
```

Nearest-sample, half-up, checked integer arithmetic. Not `previousRoundedPosition + roundedSwungDuration`.

Swing is project state (schema 3). It is stored as integer milli-percent.

## Prepared playback

Control/message-thread compile (`compileSnapshot` + `compilePreparedPattern`) turns:

`Pattern` + milli-BPM + milli-percent + integer sample rate + prepared assets

into an immutable `EngineSnapshot::preparedPattern`:

- `stepCount`, `milliBpm`, `milliPercent`, `sampleRate`
- `events`: **one cycle** of `PreparedPatternEvent { stepIndex, sourceIndex, channelOrder, gain }`

Events are sorted by `(stepIndex, channelOrder, sourceIndex)`. Simultaneous triggers share an engine sample and keep Pattern channel order.

PCM is not copied. Files are not decoded in the scheduler. Sources reuse existing `PreparedBuffer`s.

The audio callback never reads the mutable `Pattern`, never reads JUCE widgets, and never walks live channel vectors.

## One cycle, unbounded repetition

Realtime playback is conceptually infinite. Phase 3D still does **not**:

- expand thousands of `SamplerTriggerSpec`s
- use the Phase 3A 1024 scheduled-trigger compile cap as a duration horizon
- grow an event vector over time
- append future events from a background thread

One cycle is compiled. For render interval `[blockStart, blockEnd)` the mixer computes which cycle occurrences intersect that half-open range:

```
absoluteStepOrdinal = cycleIndex * patternStepCount + patternStepIndex
sample = sampleForPatternStep(absoluteStepOrdinal, sampleRate, milliBpm, milliPercent)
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

Existing Play / Stop / Return to Start are the pattern transport. There is no second Play button and no moving step playhead in Phase 3D.

## Block interval

An event at `blockStart` belongs to that block. An event at `blockEnd` belongs to the next block. Events are neither duplicated nor skipped nor shifted by one sample.

## Sampler integration

Pattern events enter `SamplerEngine` through `firePatternEvents` / late reconstruct, the same 32-voice one-shot path as snapshot-scheduled `PreparedSamplerTrigger`s.

They do **not** use the Phase 3A live Trigger Sample SPSC queue. That queue remains a development control that starts at the next mixed block. Pattern playback works with that queue empty. Manual Trigger Sample is unchanged.

Overlapping one-shots sum at the gains they captured when started. A voice that starts on the last step of a cycle continues into the next cycle; cycle wrap does not mute tails or change that voice’s gain. New cycle events may overlap those tails. Voice capacity remains Phase 3A steal behaviour. Manual Trigger Sample remains unity gain.

## Realtime safety and live edits

`SamplerEngine::mix` does not allocate, decode, take locks, or touch the filesystem. Prepared pattern data is published with the existing snapshot mailbox.

Pattern / tempo / velocity / swing edits run on the UI/control thread, rebuild an immutable snapshot, and become audible at the next published snapshot on a normal block boundary:

- already-started voices continue with the gain and start sample they captured (the voice pool is **not** reset on snapshot generation change)
- a velocity edit does not change an already-running one-shot’s amplitude
- a swing edit does not teleport or restart an already-active voice
- future events use the newly prepared gain and swung sample positions
- intra-callback sample-exact UI edits are not attempted

A transport position discontinuity (seek / non-contiguous `blockStart`) still resets and reconstructs late-overlapping voices, including pattern voices.

## Realtime / offline

There is one timing function: `sampleForPatternStep` (three- and four-argument forms). Offline export/render uses the same `preparedPattern` on a private snapshot and the same `SamplerEngine::mix`. Finite offline duration asks the scheduler for events in that interval; it does not pre-expand an unbounded trigger list. There is no separate offline swing implementation.

UI export of a pattern with active steps uses `max(projectEndTicks, 4 pattern cycles)` so a pattern-only session can still export.

## Project sequencer (Phase 3E)

`ProjectDocument` owns the Pattern collection, Tempo, Swing, and `selectedPatternId`. A project always has at least one Pattern. New projects start with Pattern 1, 16 steps, no channels, 120000 milli-BPM, 50000 milli-percent.

Collection limits: 128 Patterns, 64 channels per Pattern. ChannelIds are unique within the project. PatternIds are unique within the project. Identity is EntityId, not the display name. Duplicate names are allowed.

- `createPattern` appends a new empty 16-step Pattern named with the smallest unused `Pattern N`, and selects it
- `renamePattern` trims whitespace; empty names and names longer than 64 UTF-8 bytes are rejected
- `duplicatePattern` copies stepCount, channels, active flags, velocities, and assetIds; it assigns a new PatternId and new ChannelIds; name is `Name Copy`, then `Name Copy 2`, …
- `removePattern` refuses to delete the last Pattern. Deleting a non-selected Pattern leaves selection unchanged. Deleting the selected Pattern selects the Pattern now at the deleted index, or else the previous last Pattern
- `selectPattern` changes `selectedPatternId`; invalid ids fail without changing selection

Schema 2 (and 1 after existing clip migration) loads by creating default sequencer state in memory. The file is not rewritten until an explicit save.

Malformed schema-3 sequencer JSON is rejected. Missing asset files are not malformed: the channel keeps the same assetId and stays unresolved.

Prepared playback still stores musical domain state only. Sample positions are never written to `project.json`.

Dirty/unsaved state is session history (Phase 5D), not a field in `project.json`. Pattern, Tempo, Swing, and selection edits remain `ProjectDocument` data and persist only when the user saves. Pattern *selection* is not an undoable history entry.

## Selected Pattern playback

Only the selected Pattern is compiled into `PreparedPattern`. The callback never walks the Pattern collection or `selectedPatternId`. Selection and edits rebuild an immutable snapshot on the control thread. Already-started voices continue. The newly selected Pattern is authoritative for occurrences at or after the first mix block that observes the new snapshot. Past events from the new Pattern are not reconstructed (that path is only for transport seeks). The live Trigger Sample queue is unused.

## UI

A BPM text field sits on the transport row (default 120, range 20–300). A Swing% field sits beside it (default 50, range 50–75). A Pattern/Song/Piano Roll mode box sits beside Swing. The Channel Rack has a Pattern selector plus New / Duplicate / Rename / Delete. Delete is disabled when only one Pattern exists or when playlist clips still reference the selected Pattern. Clicking a rack step toggles active/inactive and selects that step. A compact Vel editor (1–127) edits the selected step through `Pattern::setStepVelocity`. The playlist lane shows Pattern clips by resolved Pattern name; Add Pattern Clip uses the selected Pattern with default length `stepCount` and an explicit Start Step field. Apply writes start/length; Delete Clip removes only that placement. Widgets remain projections of `ProjectDocument`. Edits call `AudioEngine::setProject`, which compiles according to the current PlaybackMode.

## Playlist Pattern clips (Phase 3F)

`essekstudio_core::PatternClip` is a JUCE-free reference plus placement:

- `id` — stable clip EntityId (not vector index, not PatternId, not a pixel coordinate)
- `patternId` — referenced Pattern; the clip does not copy steps or channels
- `startStep` / `lengthSteps` — absolute song sixteenths; interval `[startStep, startStep + lengthSteps)`

`ProjectDocument` owns the ordered `patternClips` vector (max 2048). `addPatternClip` requires an existing PatternId, validates placement, generates a unique clip id, and appends. `movePatternClip` changes start only. `resizePatternClip` changes length only. `removePatternClip` deletes that placement only.

Pattern content phase is clip-relative: for global song step `G` in the clip, `localStep = (G - startStep) % pattern.stepCount`. Swing phase is **not** clip-relative: `sampleForPatternStep(G, sampleRate, Tempo, Swing)` uses the global ordinal `G`. A clip that starts on an odd song step therefore places local step 0 on the odd (swung) grid. Clip and Pattern-repeat boundaries do not reset swing.

Partial repeats are allowed. The half-open end excludes `startStep + lengthSteps`. Clip end stops future triggers and does not mute already-started sampler tails.

Overlapping clips all fire, including two clips that reference the same PatternId at the same location (two arrangement instances). Same-sample order is:

1. engine sample
2. persistent playlist clip order
3. Pattern channel order
4. local step index
5. `sourceIndex`

When a Piano Roll arrangement note-on shares that sample, Pattern arrangement events fire first, then Piano Roll arrangement note-ons.

Repetitions are **not** pre-expanded into `PreparedPatternEvent` or `SamplerTriggerSpec` lists. `PreparedArrangement` stores unique compiled Patterns once plus bounded clip descriptors. Each mix block derives only the occurrences that intersect that block.

A Pattern referenced by any playlist clip cannot be deleted until those clips are removed. Duplicate Pattern still copies Pattern content only; it does not duplicate playlist clips. Rename/edit of a Pattern is visible to every referencing clip after the next snapshot publish.

## Playback modes

PlaybackMode is session state (default Pattern) and is not written to `project.json`. Opening a project resets to Pattern.

- **Pattern:** selected Pattern loops exactly as Phase 3E. Playlist clips produce no sampler events. Piano Roll notes produce no sampler events. Existing audio clips are unchanged.
- **Song:** selected Pattern does not auto-repeat. Playlist Pattern clips generate arranged Pattern events. Playlist Piano Roll clips generate arranged pitched notes. Existing audio clips remain on their tick/sample path. Manual Trigger Sample is unchanged.
- **Piano Roll:** Pattern auto-loop and playlist Pattern / Piano Roll arrangement are disabled. The selected project `PianoRollSequence` plays once from transport origin. Existing audio clips remain on their established clip-mix path. Manual Trigger Sample is unchanged.

The three modes are never mixed in one snapshot. Mode changes publish a new snapshot at a normal block boundary; already-running voices continue; past events of the newly activated mode are not reconstructed.

Audio-clip timeline coordinates remain ticks/samples. Pattern-clip display x/width is derived from `sampleForPatternStep` plus the current Tempo/Swing and timeline scale. Tempo changes can therefore move Pattern clips relative to sample-anchored audio clips; placement on disk stays musical.

Not in the Pattern/playlist domain: automation lanes, MIDI clips, tempo or swing automation, time-signature changes, per-clip transpose/velocity/swing/probability, clip fades, clip automation, pattern chaining/scene launching, audio warping, microtiming, or ratchets.

Phase 4C persists a Piano Roll sequence collection that is **not** converted to or from Pattern steps. Phase 4D places those sequences as playlist Piano Roll clips in Song; see `docs/PIANO_ROLL.md`.
