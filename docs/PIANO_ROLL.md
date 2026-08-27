# Piano Roll note model and editor (Phase 4A)

Phase 4A introduces a JUCE-independent pitched-note sequence and a dedicated Piano Roll workspace. It defines **note data and editing only**. Notes produce no audio. Schema remains **4**. The sequence is session-only: it is not written to `project.json`, and opening a project or reconstructing the session clears it.

Phase 4B will compile `PianoRollSequence` plus source/root pitch, Tempo, and sample rate into deterministic pitched sampler voices with exact note-on and note-off. That work is not started.

Pattern steps and Piano Roll notes are separate domains. There is no conversion in either direction.

## Musical tick domain

`essekstudio_core::MusicalTick` is an `int64` PPQ musical-time unit. It is **not** `TimelineTime` wall-clock ticks (`28,224,000` per second used by audio clips).

PPQ is **960** ticks per quarter note:

| Division | Ticks |
| --- | --- |
| quarter | 960 |
| eighth | 480 |
| sixteenth | 240 |
| 32nd | 120 |
| 64th | 60 |
| 4/4 bar | 3840 |

Shared constants live in `MusicalTime.h` (`ticksPerQuarter`, `ticksPerSixteenth`, …). Unrelated code must not scatter literal `960` / `240`.

Phase 3 Pattern clips still persist `startStep` / `lengthSteps` in sixteenth-note song steps. Conversion is exact:

`tickForSongStep(step) = step * 240`

Examples: song step 0 → 0, 1 → 240, 4 → 960, 16 → 3840. Arithmetic is checked; negative steps and overflow fail without writing a tick. Pattern-clip storage is unchanged.

Visual grid in Phase 4A assumes 4/4. There is no time-signature editor.

## Bounds

`isValidNoteSpan(start, length)` requires:

- `startTick >= 0`
- `lengthTicks >= 1`
- neither field exceeds `maxMusicalTick`
- `startTick + lengthTicks` does not overflow `int64`
- `startTick + lengthTicks <= maxNoteEndTick`

`maxMusicalTick` / `maxNoteEndTick` are `3840 * 100000` (100000 bars of 4/4). That is generous for long projects and rejects pathological values. Addition is checked before use.

There is **no** tick-to-engine-sample mapping in Phase 4A.

## Note model

`essekstudio_core::PianoRollNote`:

- `id` — stable `EntityId` from `makeEntityId()`. Not vector index, pitch, start, rectangle, or widget address
- `startTick` — musical start, `>= 0`
- `lengthTicks` — duration, `>= 1`
- `pitch` — integer 0..127
- `velocity` — integer 1..127 (same range as Pattern steps; default 127)
- `insertionOrder` — stable tie-break for equal start/pitch

Interval is half-open: `[startTick, startTick + lengthTicks)`.

Two otherwise identical notes remain separate entities. Same-pitch overlap, different-pitch overlap, identical start, and identical duration are all legal. There is no monophony rule and no deduplication.

Pitch 60 displays as **C4**. Display strings (`midiPitchName`) are derived only. Integer pitch remains authority. Examples: 60 → C4, 61 → C#4, 69 → A4, 0 → C-1, 127 → G9.

## Sequence

`essekstudio_core::PianoRollSequence` is JUCE-free session state:

- stable sequence `id`
- display name (default `Piano Roll`)
- `assetId` — project imported-audio `EntityId`, or empty
- ordered `notes[]` (insertion-order storage, max 16384)

The sequence does not store a filesystem path, `PreparedBuffer`, `sourceIndex`, PCM, or a decoder. A missing/unresolved asset keeps the same `assetId`. It is not silently rebound. Editing still works with an unresolved source.

The sequence is **not** owned by note widgets. `AudioFoundationComponent` owns `PianoRollEditor`; `PianoRollComponent` renders and edits it. Destroying or rebuilding the Piano Roll UI does not itself define musical state.

## Operations

All mutations validate before write. Failure returns empty/false and leaves the entire sequence unchanged.

- `addNote(startTick, lengthTicks, pitch, velocity)`
- `removeNote(noteId)`
- `moveNote(noteId, newStartTick, newPitch)` — atomic; preserves id, duration, velocity
- `resizeNote(noteId, newLengthTicks)` — minimum 1 tick; preserves id, start, pitch, velocity
- `setNoteVelocity(noteId, velocity)`
- `editNote(...)` — atomic inspector commit of start, length, pitch, velocity

Move must not apply start then discover pitch is invalid.

UI-created notes default to length **240** ticks (or the current snap length) and velocity **127**. The domain accepts any valid tick length.

## Ordering

`notesInMusicalOrder()` is a stable sorted view:

1. `startTick`
2. `pitch`
3. `insertionOrder`

EntityId lexical order is not musical order. Equal start/pitch notes remain deterministic.

## Editor helper

`PianoRollEditor` owns one `PianoRollSequence`. Snap and selection are editor state, not musical authority and not persisted.

- default snap: 1/16 = 240 ticks
- snap options: 1/4 = 960, 1/8 = 480, 1/16 = 240, 1/32 = 120
- one selected note, identified by NoteId
- `addNoteAt` snaps start and uses current snap as default length
- `resetSession` replaces the sequence (new id, empty notes, cleared asset and selection). Opening a project calls this. Session notes therefore disappear on project reconstruction in Phase 4A

Snap does not restrict domain notes to snapped positions.

## Piano Roll workspace

The editor is a first-class DAW workspace, not a debug form under the Channel Rack.

Workspace tabs: **Arrangement** | **Piano Roll**. Arrangement keeps the audio timeline, Pattern playlist, and Channel Rack. Piano Roll occupies the remaining editor area. Transport, BPM, Swing, Pattern/Song mode, Trigger Sample, import/save/export remain on the shared chrome. Existing Phase 3 workflows stay reachable.

Layout:

- compact toolbar: Snap, Source (project assets), Delete, selected Pitch / Start / Length / Vel
- bar/beat timeline ruler
- left piano-key pitch reference (natural vs sharp/flat rows, C labels, octave boundaries)
- note grid with bar / quarter / sixteenth hierarchy
- vertical and horizontal scrolling; drawing maps all 128 pitches (row 0 = pitch 127 at the top). Initial view scrolls near C4
- 16 bars of 4/4 editor range. Notes are not limited to on-screen pixels; the domain is independent of view

Visual language is original EssekStudio dark styling (neutral grid, teal notes, gold selection). Interaction density is inspired by a compact desktop DAW / FL Studio-style workspace. Artwork, branding, icons, assets, and proprietary FL layouts are not copied.

## Interactions

- double-click empty grid: create at snapped position and clicked pitch
- click note: select by NoteId
- drag: move start (snapped) and pitch by row; commit through `moveNote`
- right-edge drag: resize length (snapped); start is not mutated
- Delete / Backspace (when the grid has focus) and the Delete button: remove the selected note only
- inspector fields: precision editor; invalid values restore the previous state
- Source combo: `(none)`, imported assets, or `unresolved source` when `assetId` does not resolve

Rectangle coordinates are view-only. They are not stored on the note.

## Audio (none)

Piano Roll notes must not:

- call `SamplerEngine`
- trigger Trigger Sample
- generate Pattern events
- appear in Song arrangement
- alter WAV export
- enter `EngineSnapshot`

The audio callback is unchanged for note scheduling. No note traversal, note queues, callback locks, pitch processing, or tick-to-sample mapping is added.

## Persistence

Schema stays **4**. `serializeProjectJson` does not emit Piano Roll fields. Schema 1/2/3/4 migrations are unchanged.

## Phase 4B boundary (not implemented)

```
NoteSequence + source/root pitch + Tempo + sample rate
  → deterministic pitched voices with exact note-on / note-off
```

Not in Phase 4A: note playback, pitched sampler voices, root-note mapping, Piano Roll persistence, playlist note clips, MIDI devices, MIDI file I/O, pitch bend, CC, aftertouch, sustain, automation, or Pattern ↔ Piano Roll conversion.
