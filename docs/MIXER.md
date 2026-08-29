# Mixer foundation and insert FX (Phase 5A / 5B)

Phase 5A adds a persistent mixer graph: regular insert channels plus one Master bus. Audio clips, Pattern channels, and Piano Roll sequences route by `EntityId` into inserts. Inserts sum into Master. Realtime and offline rendering share `MixerEngine`.

Phase 5B adds ordered insert FX chains on every regular insert and on Master. Two built-in stateless effects exercise the chain: Utility Gain and Hard Clip.

This phase does **not** implement VST3/AU/CLAP, plugin scanning, third-party plugin GUIs or state, sends, aux buses, arbitrary routing, sidechain, automation, latency compensation, recording, input monitoring, EQ, compression, reverb, delay, or schema 9.

## Domain

`essekstudio_core` owns JUCE-independent mixer types:

- `MixerChannel`: stable `EntityId`, name, `volumeMilliDb`, `panMilli`, mute, solo, ordered `fxSlots`
- `MixerMaster`: `volumeMilliDb`, mute, ordered `fxSlots`. Master is not an `EntityId` routing target
- `MixerFxSlot`: stable `EntityId` (unique among all mixer FX slots in the project), `MixerFxType`, bypass, type-specific integer parameters
- `MixerContents`: Master plus an ordered `channels` vector (1..64)

New projects start with Master (unity, unmuted, empty FX) and one insert named `Insert 1` (unity, center, unmuted, unsoloed, empty FX). Further inserts are created on demand (`Insert N` using the smallest unused positive N).

Identity is `EntityId`, not index, name, or fader position. Mixer channel order is the persistent vector order. FX slot order is processing order. Reordering channels does not rewrite source `mixerChannelId` values.

Each regular insert and Master may hold **0..8** FX slots. Deleting a mixer channel (when allowed) discards its slots. There are no globally owned dangling FX objects.

## Volume

Persistent volume is milli-decibels in `[-60000, +12000]` (`-60 dB` .. `+12 dB`). `0` is unity and compiles to exact linear `1.0f`. Conversion `10^(dB/20)` runs at snapshot compile, never per sample. `-60 dB` is a finite gain, not `-inf`.

## Pan

Persistent pan is `[-1000, +1000]` (`full left` .. `full right`). Phase 5A uses the same **stereo balance** law as clip pan so center does not reduce legacy stereo by 3 dB:

- center: `L = 1`, `R = 1`
- pan left (`< 0`): left stays, right `*= 1 + pan`
- pan right (`> 0`): right stays, left `*= 1 - pan`

`mixerBalanceMultipliers` maps milli-pan to `[-1, +1]` then reuses `clipBalanceMultipliers`. Pan is applied **after** per-channel accumulation and channel insert FX, together with channel volume.

## Mute and solo

Mute silences that insert's contribution to Master. It does not stop transport, sequencers, or voices.

If no regular channel is soloed, every non-muted insert contributes. If any insert is soloed, only channels with `solo && !mute` contribute. Mute wins over solo. Master is always downstream.

## Routing

Sources persist `mixerChannelId` pointing at a regular insert. They cannot route to Master.

- audio clip: `AudioClip.mixerChannelId`
- Pattern channel: `PatternChannel.mixerChannelId`
- Piano Roll sequence: `PianoRollSequence` mixer id (all notes of that sequence, including playlist placements and Piano Roll audition)

Default new sources use the first regular insert. Trigger Sample uses prepared mixer index `0` (first insert). An empty in-memory `mixerChannelId` (the pre-mixer `Pattern::addChannel(assetId)` API) compiles and serializes as that default insert. Schema 7+ JSON requires an explicit id; dangling non-empty ids are rejected.

A referenced insert cannot be deleted. The last remaining insert cannot be deleted. Master cannot be deleted. Sources are not silently rerouted.

## Insert FX

Closed `MixerFxType` enum:

| Type | JSON | Parameter | Range | Default | Prepared |
| --- | --- | --- | --- | --- | --- |
| Utility Gain | `utilityGain` | `gainMilliDb` | `-24000..+24000` (−24..+24 dB) | `0` | linear `10^(dB/20)`, `0` is exact `1.0f` |
| Hard Clip | `hardClip` | `thresholdMilli` | `10..1000` (0.010..1.000 FS) | `1000` | `thresholdMilli / 1000.0f` |

Bypass performs identity. It does not delete the slot or reset parameters.

Unknown types are malformed. Wrong-type parameter edits fail without mutation. Both built-ins are stateless: no delay lines, filters, tails, or seek reconstruction.

## Schema 8

Write schema is **8**. Schemas 1–7 still load. Opening a legacy file does not rewrite disk. Future schema 9 is rejected.

Schemas 1–6 have no mixer object. Load creates Master + `Insert 1` and routes every source to that insert, with empty FX chains.

Schema 7 has mixer channels and routing but no FX chains. Load preserves mixer IDs, settings, and routing and injects empty `fxSlots` on every insert and Master. Existing audio is unchanged. An explicit Save writes schema 8 with `"fxSlots"` arrays.

Malformed mixer/FX JSON, dangling routing, duplicate channel or slot ids, unknown effect types, out-of-range parameters, inconsistent parameter payloads, more than 8 slots per chain, or more than 64 inserts are rejected.

## Prepared render

`compileSnapshot` builds `PreparedMixer`:

- per-channel linear gain, pan left/right coefficients, `enabled` from mute/solo
- per-channel prepared FX chain (kind, bypass, linear gain or threshold)
- Master linear gain, mute, and Master FX chain
- `mixerChannelIndex` on clips, pattern events, sampler triggers, and Piano Roll notes

`MixerEngine` owns preallocated scratch: 64 channels × 2 × 512 frames plus a Master stereo bus of 2 × 512 frames. Effects process those buffers in place. Larger blocks are chunked. The callback does not allocate, look up `EntityId`, call `pow`, parse JSON, or inspect `ProjectDocument`.

Process order:

1. accumulate sources into the assigned insert bus
2. process channel insert FX slots in vector order (pre-pan, pre-fader)
3. apply channel pan
4. apply channel volume
5. apply mute/solo gate
6. sum to Master
7. process Master insert FX slots in vector order
8. apply Master volume
9. apply Master mute

No limiter or normalization. Internal float may exceed `[-1, 1]`. Hard Clip has no makeup gain.

Chain order matters. Gain then Clip is not the same as Clip then Gain.

## Live edits

Mixer fader/pan/mute/solo and FX parameter/bypass/add/remove/reorder are channel processing state. A newly published snapshot applies them to the whole channel bus from the activation boundary, including already-running voices. Voices are not restarted.

Source routing changes capture mixer index on sampler/pitched voices at start. Already-running voices keep that captured insert. Future voices use the new route. Continuously rendered audio clips change route at the snapshot activation boundary. There is no crossfade.

## UI

The Mixer workspace is a third editor tab beside Arrangement and Piano Roll. Compact vertical strips show name, pan, mute, solo, and a dB fader. Master is a distinct strip on the right. Clicking a strip selects it (session-only; not persisted). A compact FX rack under the strips shows the selected insert or Master: slot order, effect name, bypass, parameter, move up/down, remove, and Add (Utility Gain / Hard Clip). Routing selectors live on the clip inspector, Channel Rack row, and Piano Roll toolbar.

## Next boundary

Schema-backed FX slots and prepared channel processing chains remain the foundation for external plugin processor lifecycle / VST3 hosting. Sample audition from Browser is also future work. Neither is implemented in Phase 5F. Undo/redo of mixer and FX edits is session history (see `docs/HISTORY.md`). Imported MIDI sequences and live MIDI audition use the same Mixer/FX path as any other Piano Roll sequence.
