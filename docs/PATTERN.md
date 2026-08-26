# Channel rack and step pattern (Phase 3B)

Phase 3B adds a **session-only** pattern / channel-rack domain model and a minimal editor. It does not play the pattern.

## Pattern

`essekstudio_core::Pattern` is the authoritative runtime object. It is JUCE-free.

- Identity: `EntityId` from `makeEntityId()`, independent of container position
- Default name: `Pattern 1`
- Default step count: **16**
- Allowed step count: **1..64** (`minPatternStepCount` / `maxPatternStepCount`)
- Invalid counts (0, negative, > 64) are **rejected**; state is unchanged
- Increase preserves `[0, oldCount)` and appends inactive steps
- Decrease keeps `[0, newCount)` and drops the rest

Schema stays **2**. Patterns are not written to `project.json`.

## Channel

`PatternChannel`:

- `id` — stable `EntityId`
- `assetId` — project `AudioAsset` identity (no PCM, no `PreparedBuffer`)
- `steps` — exactly `pattern.stepCount()` binary `PatternStep` values (`active` true/false)

Channel order is the vector order. `addChannel` appends. `removeChannel` deletes by id. `moveChannel` reorders without changing ids. Duplicate `assetId`s are allowed as separate channels.

Empty `assetId` is rejected.

## Missing assets

A channel always keeps the `assetId` it was created with. If the project has no such asset, or the asset is marked `missing`, the channel stays. It is **not** rebound to another asset. `describeChannelRack` labels this `missing asset` or `filename (missing)` and sets `assetMissing`. The user can remove the channel.

## Steps

Phase 3B steps are binary. There is no velocity, probability, pitch, ratchet, or micro-timing. `PatternStep::active` can later sit beside a velocity field without changing identity/order.

Invalid channel ids or step indexes return `false` and do not mutate.

## UI / ownership

`AudioFoundationComponent` owns the session `Pattern`. `ChannelRackComponent` displays `describeChannelRack(...)` and calls `Pattern` operations. Step buttons are not the store: rebuilding the view reads the model. Asset choice is a combo of `ProjectDocument::assets()` (no second import path).

## Phase 3C compile boundary

Phase 3C must **not** use the Phase 3A live `Trigger Sample` SPSC queue. That queue starts at the next mixed block and is a development control.

Pattern playback should compile:

`enumerateActiveSteps(pattern)` → `(channelId, assetId, stepIndex)` in channel order, then step index  
\+ tempo / musical timing  
\+ transport position  

into `SamplerTriggerSpec` values at exact engine sample positions, then `compileSnapshot(..., SamplerCompileInput)`. That path is snapshot-scheduled, deterministic, and shared with offline render.

Phase 3B does not perform that conversion and does not call `SamplerEngine`.

## Not in Phase 3B

Playback, BPM/step timing, velocity, swing, probability, playlist pattern clips, persistence, duplication, MIDI.
