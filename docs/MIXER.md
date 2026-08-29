# Mixer foundation (Phase 5A)

Phase 5A adds a persistent mixer graph: regular insert channels plus one Master bus. Audio clips, Pattern channels, and Piano Roll sequences route by `EntityId` into inserts. Inserts sum into Master. Realtime and offline rendering share `MixerEngine`.

This phase does **not** implement insert FX, VST3, sends, aux buses, arbitrary routing, sidechain, automation, recording, input monitoring, EQ, compression, latency compensation, or schema 8.

## Domain

`essekstudio_core` owns JUCE-independent mixer types:

- `MixerChannel`: stable `EntityId`, name, `volumeMilliDb`, `panMilli`, mute, solo
- `MixerMaster`: `volumeMilliDb`, mute. Master is not an `EntityId` routing target
- `MixerContents`: Master plus an ordered `channels` vector (1..64)

New projects start with Master (unity, unmuted) and one insert named `Insert 1` (unity, center, unmuted, unsoloed). Further inserts are created on demand (`Insert N` using the smallest unused positive N).

Identity is `EntityId`, not index, name, or fader position. Order is the persistent vector order. Reordering does not rewrite source `mixerChannelId` values.

## Volume

Persistent volume is milli-decibels in `[-60000, +12000]` (`-60 dB` .. `+12 dB`). `0` is unity and compiles to exact linear `1.0f`. Conversion `10^(dB/20)` runs at snapshot compile, never per sample. `-60 dB` is a finite gain, not `-inf`.

## Pan

Persistent pan is `[-1000, +1000]` (`full left` .. `full right`). Phase 5A uses the same **stereo balance** law as clip pan so center does not reduce legacy stereo by 3 dB:

- center: `L = 1`, `R = 1`
- pan left (`< 0`): left stays, right `*= 1 + pan`
- pan right (`> 0`): right stays, left `*= 1 - pan`

`mixerBalanceMultipliers` maps milli-pan to `[-1, +1]` then reuses `clipBalanceMultipliers`. Pan is applied **after** per-channel accumulation, together with channel volume.

## Mute and solo

Mute silences that insert's contribution to Master. It does not stop transport, sequencers, or voices.

If no regular channel is soloed, every non-muted insert contributes. If any insert is soloed, only channels with `solo && !mute` contribute. Mute wins over solo. Master is always downstream.

## Routing

Sources persist `mixerChannelId` pointing at a regular insert. They cannot route to Master in Phase 5A.

- audio clip: `AudioClip.mixerChannelId`
- Pattern channel: `PatternChannel.mixerChannelId`
- Piano Roll sequence: `PianoRollSequence` mixer id (all notes of that sequence, including playlist placements and Piano Roll audition)

Default new sources use the first regular insert. Trigger Sample uses prepared mixer index `0` (first insert). An empty in-memory `mixerChannelId` (the pre-mixer `Pattern::addChannel(assetId)` API) compiles and serializes as that default insert. Schema 7 JSON requires an explicit id; dangling non-empty ids are rejected.

A referenced insert cannot be deleted. The last remaining insert cannot be deleted. Master cannot be deleted. Sources are not silently rerouted.

## Schema 7

Write schema is **7**. Schemas 1–6 still load. Opening a legacy file does not rewrite disk.

Schemas 1–6 have no mixer object. Load creates Master + `Insert 1` and routes every audio clip, Pattern channel, and Piano Roll sequence to that insert. An explicit Save writes schema 7 with mixer state and `mixerChannelId` fields.

Malformed mixer JSON, dangling routing, duplicate channel ids, out-of-range volume/pan, invalid names, zero inserts, or more than 64 inserts are rejected. Future schema 8 is rejected.

## Prepared render

`compileSnapshot` builds `PreparedMixer`:

- per-channel linear gain, pan left/right coefficients, `enabled` from mute/solo
- Master linear gain and mute
- `mixerChannelIndex` on clips, pattern events, sampler triggers, and Piano Roll notes

`MixerEngine` owns preallocated scratch: 64 channels × 2 × 512 frames. Larger blocks are chunked. The callback does not allocate, look up `EntityId`, call `pow`, parse JSON, or inspect `ProjectDocument`.

Process order:

1. accumulate sources into the assigned insert bus
2. apply channel pan
3. apply channel volume
4. apply mute/solo gate
5. sum to Master
6. apply Master volume
7. apply Master mute

No limiter or normalization. Internal float may exceed `[-1, 1]`.

## Live edits

Mixer fader/pan/mute/solo are channel processing state. A newly published snapshot applies them to the whole channel bus, including already-running voices.

Source routing changes capture mixer index on sampler/pitched voices at start. Already-running voices keep that captured insert. Future voices use the new route. Continuously rendered audio clips change route at the snapshot activation boundary. There is no crossfade.

## UI

The Mixer workspace is a third editor tab beside Arrangement and Piano Roll. Compact vertical strips show name, pan, mute, solo, and a dB fader. Master is a distinct strip on the right. Routing selectors live on the clip inspector, Channel Rack row, and Piano Roll toolbar.

## Phase 5B boundary

Phase 5B is insert FX slots / processing-chain foundation on these mixer channels. It is not implemented here.
