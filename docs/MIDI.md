# MIDI file import (Phase 5E)

Phase 5E adds **Standard MIDI File** import into the existing persistent Piano Roll domain. Imported notes become ordinary `PianoRollSequence` / `PianoRollNote` objects. Schema remains **8**. Live MIDI **device** input is Phase 5F (`docs/LIVE_MIDI.md`). This file documents file import only.

## Formats

Supported Browser extensions:

- `.mid`
- `.midi`

Parser: JUCE `MidiFile` / `MidiMessageSequence` (`juce_audio_basics`). This phase does not hand-write a binary SMF parser.

**PPQ time division only.** A positive ticks-per-quarter-note header is required. SMPTE / timecode division (`MidiFile::getTimeFormat() <= 0`) is rejected before any `ProjectDocument` mutation. There is no guessed conversion.

Type-0 files with notes import as one sequence. Type-1 multi-track files import in **file track order**. MIDI file type 2 is parsed if JUCE accepts it; note-bearing tracks still become sequences in file order.

## Timing

EssekStudio internal musical time remains **960 PPQ**.

For a file with `filePpq > 0`, each absolute MIDI event tick converts independently:

```
internalTick = round_half_up(fileTick * 960 / filePpq)
             = (fileTick * 960 + filePpq / 2) / filePpq
```

Checked integer/rational arithmetic. **Do not** accumulate converted delta times. **Do not** convert a duration (`T_off - T_on`) and add it to a separately rounded on-tick.

Known identities:

| File PPQ | File tick | Internal |
| --- | --- | --- |
| 480 | 0 | 0 |
| 480 | 120 | 240 |
| 480 | 240 | 480 |
| 480 | 480 | 960 |
| 480 | 1920 | 3840 |
| 960 | any | identity |
| 1920 | 480 | 240 |

Fractional PPQ values (96, 100, 192, 384, …) use the same absolute formula, so distant ticks cannot accumulate drift.

### Collapsed positive duration

If the source note has `off > on` in file ticks, but both bounds quantize to the same internal tick (`offTick <= onTick` after conversion), the imported `PianoRollNote` length is **1**. `PianoRollNote` requires `lengthTicks >= 1`. This policy is **not** applied to malformed source notes where file `off <= on`; those notes are skipped.

Notes that convert outside `maxMusicalTick` / `maxNoteEndTick` fail the **entire** import before mutation.

## Events

Imported:

- note-on with velocity `1..127`
- matching note-off
- note-on with velocity `0` (MIDI note-off convention)

Ignored (no project mutation, not turned into notes):

- CC, program change, channel/poly pressure, pitch bend
- SysEx, MIDI clock/realtime
- tempo and time-signature meta events
- text/meta other than a useful **track name**

Pitch maps `0..127` directly. Velocity maps `1..127` directly. No curve, normalisation, octave shift, sustain-pedal hold, or aftertouch.

### Note pairing

Pairing is **per MIDI track**, following JUCE `MidiMessageSequence::updateMatchedPairs` (invoked via `MidiFile::readFrom(..., createMatchingNoteOffs = true)`):

- a note-on (velocity > 0) matches the next note-off (including velocity-0 note-on) of the **same channel and pitch**
- if another same-channel/same-pitch note-on appears first, JUCE inserts a note-off at that later note-on’s timestamp (deterministic overlap truncation)
- channels inside a track are **flattened** into one sequence (not split)

Unmatched note-on (no corresponding off): **skip** that note, record a warning, import the rest. Do not invent an end-of-file duration.

Orphan note-off: **ignore**. Do not create a note.

## Tracks and naming

One MIDI track with one or more valid paired notes → one `PianoRollSequence`. Empty / note-less tracks create nothing.

Names (64 UTF-8 byte limit, truncated on a UTF-8 boundary):

- one imported track: file stem
- several tracks: `<stem> - <track name>` or `<stem> - Track N` (1-based file track index)
- fallback: `MIDI`

Duplicate names remain allowed.

## Project result

Each created sequence:

- new stable `EntityId` (notes also get new IDs)
- imported name
- `assetId` empty (no automatic sample)
- `rootPitch` 60
- default Mixer insert routing (Phase 5A)
- notes from that MIDI track

**Project Tempo is not changed.** MIDI tempo events are ignored. Musical tick positions are preserved; playback seconds follow the current project Tempo via `sampleForMusicalTick`.

**Swing is not changed.** Pattern Swing never applies to Piano Roll notes.

After import the original `.mid` file is **not** required. Note data lives in `project.json`. Deleting the source MIDI file does not invalidate imported notes. Raw MIDI bytes, file PPQ, parser state, and source path are **not** serialized.

Imported sequences are silent until the user assigns Source in the Piano Roll. That is expected.

Playback is the existing pitched Piano Roll engine. File import has no MIDI device path. Live keyboard audition is Phase 5F (`docs/LIVE_MIDI.md`).

## Workflow

**Browser Files** lists `.wav`, `.mid`, and `.midi` with distinct MIDI colour/label. **Project Assets remains audio-only.** MIDI is never added as an audio asset.

Typed drag payload:

- audio sample: `type = essekstudio.sample`
- MIDI file: `type = essekstudio.midi` (`kind = file`, `path`)

Do not infer MIDI from display text.

| Drop target | MIDI | WAV / project asset |
| --- | --- | --- |
| Piano Roll workspace | create sequences, select first, **no** playlist clips | rejected (existing) |
| Arrangement Piano Roll lane | sequences + one `PianoRollClip` per sequence, same start tick | rejected |
| Arrangement audio lane | rejected | existing audio clip |
| Channel Rack | rejected | existing PatternChannel |
| Mixer / Pattern lane | rejected | n/a |

Arrangement start tick uses `musicalTicksFromArrangementX` (same origin/pixels-per-second geometry as playlist clip painting, converted through current Tempo). Clip length is `max(sequence.endTick(), 240)`. Clips do not auto-loop. Multi-track drops place every clip at the **same** start tick (they may overlap).

MIDI import is **one** `ProjectHistory` transaction. Parse/preflight/capacity failure: no mutation, no history entry, dirty state unchanged.

Capacity preflight (atomic):

- `current sequences + imported note-bearing tracks <= 128`
- each imported track `notes <= 65536`
- arrangement also requires clip capacity

## Realtime

Import is message/control-thread work only: file read, JUCE parse, tick conversion, `ProjectDocument` / history mutation. The audio callback never reads MIDI files, parses SMF, or walks importer types.

## Next boundary

Persistent MIDI file import + live MIDI audition (Phase 5F) + VST3 **audio-effect** insert hosting (Phase 5G) + existing pitched Piano Roll engine → **MIDI recording into Piano Roll** or **VST3 instrument hosting**. Phase 5E does not implement recording, output, thru, clock/sync, MIDI export, CC, sustain, pitch bend, aftertouch, program-change instruments, tempo-map import, time-signature import, SMPTE support, per-channel routing, General MIDI, or schema 10. Live MIDI and Piano Roll MIDI are not routed into Mixer VST3 insert effects.
