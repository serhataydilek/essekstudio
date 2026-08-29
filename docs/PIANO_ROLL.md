# Piano Roll note model, pitched playback, persistence, and Song clips (Phase 4A / 4B / 4C / 4D)

Phase 4A introduced a JUCE-independent pitched-note sequence and a dedicated Piano Roll workspace. Phase 4B compiles that sequence into deterministic, sample-accurate pitched sampler playback. Phase 4C promotes sequences from session-only editor state into **project-owned** musical data under **schema 5**. Phase 4D places those sequences on the Song arrangement as persistent `PianoRollClip`s under **schema 6**.

The current write format is **schemaVersion 9**. Schema 1 through 8 still load. Opening a legacy file does not rewrite it; an explicit save writes schema 9. PlaybackMode remains session-only (default Pattern). Opening a project still starts in Pattern mode. Live MIDI audition (Phase 5F) uses the selected sequence as an instrument and does not persist device or held-note state. Hosted Mixer VST3 effects (Phase 5G) may process Piano Roll audio; insert effects receive an empty MIDI buffer.

Pattern steps and Piano Roll notes remain separate domains. There is no conversion in either direction.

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

Shared constants live in `MusicalTime.h`. Unrelated code must not scatter literal `960` / `240`.

Phase 3 Pattern clips still persist `startStep` / `lengthSteps` in sixteenth-note song steps. Conversion is exact:

`tickForSongStep(step) = step * 240`

Visual grid assumes 4/4. There is no time-signature editor.

## Tick-to-sample mapping (Phase 4B)

One authoritative helper converts an absolute musical tick to an engine sample:

```
sampleForMusicalTick(tick, sampleRate, milliBpm)
  = round_half_up(tick * sampleRate * 60000 / (960 * milliBpm))
```

where `BPM = milliBpm / 1000`. Implementation is checked integer/rational arithmetic:

`(tick * sampleRate * 60000 + denom/2) / denom`

with `denom = 960 * milliBpm`. Invalid or overflowing inputs return `0`. Tick `0` is sample `0`.

Every note-on and note-off is derived from an **absolute** tick position. Durations are never a running sum of rounded step lengths. Distant ticks therefore cannot accumulate timing error.

**Pattern Swing is not applied to Piano Roll notes.** Swing remains a Phase 3 Pattern sixteenth-grid overlay. Piano Roll timing is always straight 960-PPQ.

Known identity at 48000 Hz / 120.000 BPM:

| Tick | Sample |
| --- | --- |
| 0 | 0 |
| 240 | 6000 |
| 480 | 12000 |
| 960 | 24000 |

Fractional cases (44100 Hz / 120 BPM, 48000 Hz / 123.456 BPM) are compared against an independent absolute `floor(x + 0.5)` reference, including distant ticks such as 960, 96000, and 960000.

`musicalTickToTimelineTicks` converts a musical end through 48000 Hz samples then `samplesToTicks` so WAV export range can cover the selected sequence. That helper is not the audio-callback clock.

## Note interval mapping

A `PianoRollNote` occupies the half-open musical interval `[startTick, startTick + lengthTicks)`.

```
noteOnSample  = sampleForMusicalTick(startTick)
noteOffSample = sampleForMusicalTick(startTick + lengthTicks)
```

The voice may contribute on `[noteOnSample, noteOffSample)` subject to source natural end. A note starting exactly at a block boundary belongs to that block. A note ending exactly at `blockStart` contributes nothing to that block.

### Sub-sample-sized notes

Musical ticks can be finer than one engine sample at some rate/tempo combinations. If two tick boundaries quantize to the same sample, `noteOffSample <= noteOnSample` and the note produces **zero** audio samples. It is not stretched to one sample. Typical musical lengths (120 / 240 / 480 ticks) are unaffected at ordinary rates.

## Bounds

`isValidNoteSpan(start, length)` requires:

- `startTick >= 0`
- `lengthTicks >= 1`
- neither field exceeds `maxMusicalTick`
- `startTick + lengthTicks` does not overflow `int64`
- `startTick + lengthTicks <= maxNoteEndTick`

`maxMusicalTick` / `maxNoteEndTick` are `3840 * 100000` (100000 bars of 4/4).

Compiled note count is bounded by `maxNotesPerSequence` (**65536**). Excess notes are omitted with a compile warning.

## Note model

`essekstudio_core::PianoRollNote`:

- `id` — stable `EntityId` from `makeEntityId()`; unique **project-wide** (same policy as ChannelId)
- `startTick` — musical start, `>= 0`
- `lengthTicks` — duration, `>= 1`
- `pitch` — integer 0..127
- `velocity` — integer 1..127 (same range as Pattern steps; default 127)
- `insertionOrder` — runtime tie-break for equal start/pitch; **not persisted** (storage vector order is insertion order)

Two otherwise identical notes remain separate entities. Same-pitch overlap is legal and produces independent voices.

Pitch 60 displays as **C4**. Display strings (`midiPitchName`) are derived only.

## Sequence and root pitch

`essekstudio_core::PianoRollSequence` is JUCE-free project state owned by `ProjectDocument`:

- stable sequence `id` (identity; not name or vector index)
- display name (standalone default `Piano Roll`; project default `Piano Roll 1`)
- `assetId` — project imported-audio `EntityId`, or empty
- `rootPitch` — integer 0..127, default **60** (C4 = original source speed); each sequence owns its own root
- ordered `notes[]` (insertion-order storage, max 65536)

`setRootPitch` rejects values outside 0..127 and leaves the sequence unchanged. Root is persisted per sequence. It is not a stored note-name string.

The sequence does not store a filesystem path, `PreparedBuffer`, `sourceIndex`, PCM, or a decoder. A missing/unresolved asset keeps the same `assetId`. Notes then produce no prepared playback events. Editing still works with an unresolved source. The compiler does not rebind to another asset.

`endTick()` is the maximum `startTick + lengthTicks` (or 0 if empty). It is used only for export range, not as a loop length.

`PianoRollEditor` is a projection. When bound to `ProjectDocument`, `sequence()` is `document.selectedPianoRollSequence()`. Snap and selected-note inspector are editor/session state and are not persisted. Opening a project calls `resetEditorState()` (clears selected note) and does **not** wipe project sequences.

## Ordering

`notesInMusicalOrder()` is a stable sorted view:

1. `startTick`
2. `pitch`
3. `insertionOrder`

Prepared note-ons that quantize to the same engine sample keep that canonical order, then `sourceIndex` if needed. EntityId lexical order is not musical order.

On schema-5 load, notes are restored in stored vector order and `insertionOrder` is assigned `0..n-1`. That is enough to reproduce equal-start/equal-pitch enumeration after reload. `insertionOrder` is not a JSON field.

## Prepared playback

`compilePreparedPianoRoll` runs on the control/compile thread from:

- `PianoRollSequence`
- project Tempo (milli-BPM)
- render sample rate
- prepared sampler source index map
- sequence root pitch

into an immutable `PreparedPianoRoll` on `EngineSnapshot`:

```
PreparedPianoRollNote {
  noteOnSample, noteOffSample,
  sourceIndex, orderIndex,
  phaseIncrementQ32, gain
}
```

The audio callback inspects only that prepared vector. It does not read `PianoRollSequence`, editor widgets, or project JSON.

PCM is the existing `PreparedBuffer` already used by clips and Pattern one-shots. Compile does not decode, allocate a second sample cache, or load from disk in the callback.

## Pitch

Playback-rate ratio:

`ratio = 2 ^ ((notePitch - rootPitch) / 12)`

Examples: unison `1.0`, +12 `2.0`, -12 `0.5`, +7 approximately `1.4983070768766815`.

This is playback-speed transposition, **not** time stretching. Higher pitch consumes the source faster. Lower pitch consumes it slower. There is no looping, formant correction, or pitch bend.

`exp2` / `pow` run only in `phaseIncrementForSemitones` at compile time. The callback never calls them.

## Fixed-point source phase

Realtime source position is unsigned **32.32** fixed point (`uint64_t`):

- high 32 bits: source frame index
- low 32 bits: fractional source-frame position

Unity increment: `phaseOneQ32 = 1 << 32`. Octave up: `2 << 32`. Octave down: `1 << 31`.

Non-octave ratios are quantized by `llround(ratio * 2^32)` to a positive `uint64`. Exact integer octaves use bit shifts (no `exp2`). Increment `0` is rejected. Octave shifts of 32 or more fail. Overflow while adding the increment deactivates the voice.

Seek reconstruction:

`sourcePhase = elapsedOutputFrames * phaseIncrementQ32`

with checked unsigned multiply. If that product overflows, the note is not reconstructed.

## Interpolation

Non-integer source positions use linear interpolation:

```
i = floor(sourcePhase)
f = fractionalPart(sourcePhase)
out = source[i] * (1 - f) + source[i + 1] * f
```

If `i + 1` is past the last frame, the last frame is held for that output sample (`second = first`). The voice then ends when the next phase index is `>= frameCount`. It does not read beyond the buffer, loop, or repeat the last sample forever.

## Unity fast path

When `phaseIncrementQ32 == 1 << 32` and the fractional phase is 0, mixing uses the existing integer `mixVoiceSpan` copy, the same path as Pattern/Trigger Sample one-shots. Pitch-equals-root at velocity 127 therefore preserves one-shot source fidelity until note-off or source end.

## Velocity

Gain is the existing Pattern curve: `velocity / 127`, with 127 exactly `1.0f` (`stepVelocityToGain`). There is no second Piano Roll curve. Gain is captured on the voice at start.

## Voice lifetime

Piano Roll note-off is a **hard gate**. At `noteOffSample` the voice stops. There is no fade, release, loop, or sustain.

Actual lifetime is `min(musical note-off, natural source completion)`. A long note with a short or high-pitched source ends when source frames are exhausted. A short note with a long source ends exactly at `noteOffSample`.

Pattern one-shots and Trigger Sample remain `gated = false`, `pitched = false`, unity increment, natural-end only. Piano Roll duration and root pitch do not apply to them.

Same-pitch overlapping notes occupy independent voices. Note-off never means “stop all voices of pitch 60”. Voice identity is the prepared occurrence (`noteOnSample`, `orderIndex`, captured increment/gain/off), not pitch.

Capacity remains the shared **32-voice** pool. Steal policy is unchanged: oldest `startSample`, then lowest index. Pattern hits, Trigger Sample, and Piano Roll notes compete for the same pool.

## Playback modes

Session `PlaybackMode` is Pattern / Song / **Piano Roll**. Default on launch and after open is **Pattern**. It is not persisted.

- **Pattern:** selected Pattern loops as in Phase 3E. Playlist Pattern clips do not fire. Playlist Piano Roll clips do not fire. Piano Roll mode notes do not fire.
- **Song:** playlist Pattern clips and playlist Piano Roll clips fire. Selected Pattern does not auto-loop. Piano Roll mode notes do not fire.
- **Piano Roll:** Pattern auto-loop and playlist arrangement (Pattern clips and Piano Roll clips) are disabled. The **selected** persistent sequence plays once from transport sample 0 = MusicalTick 0. Other sequences in the project do not sound merely because they exist. After the last note, Piano Roll contributes silence. There is **no** automatic Piano Roll loop.

Existing ordinary audio clips keep their established clip-mix behaviour. The three PlaybackModes are never compiled into one snapshot together. Song compiles Pattern clips and Piano Roll clips into that one Song snapshot.

Transport remains the only clock. Editor scroll and workspace tabs are not playback origin. Stop follows existing engine transport: no new Piano Roll voices start while stopped.

## Live edit vs seek

Piano Roll edits run on the UI/control thread, rebuild `PreparedPianoRoll`, and publish through the existing snapshot mailbox at a normal block boundary.

Live snapshot generation change (not a transport jump), including selected-sequence switch:

- already-started voices keep captured `phaseIncrement`, `gain`, `noteOffSample`, and source
- future note-ons use the newly selected sequence
- a newly selected sequence's notes whose note-on is already in the past do **not** retro-fire
- sequence switch is not seek reconstruction
- moved/deleted notes do not kill or retune already-running voices

Transport discontinuity / seek **does** reconstruct:

if `noteOnSample < targetSample < noteOffSample` and the computed source phase still points inside the buffer, the voice resumes at that phase (not source frame 0). Seek target equal to `noteOnSample` starts from phase 0. Seek target `>= noteOffSample` does not reconstruct. A musically still-active note whose pitched source has already ended is not reconstructed.

## Realtime rules

The audio callback may inspect immutable `PreparedPianoRoll` and `PreparedPianoRollArrangement`, perform fixed-point phase arithmetic, linear interpolation, bounded voice mix, and sample-position compares.

It must not call `exp2`/`pow`, allocate, grow vectors, decode, access `PianoRollSequence`, walk the sequence collection, inspect `selectedPianoRollSequenceId`, inspect `pianoRollClips`, inspect `ProjectDocument`, inspect JUCE widgets, parse project JSON, perform file I/O, wait on mutexes, or create prepared note data.

Control-side compile resolves selected-sequence Piano Roll mode into `PreparedPianoRoll` and Song clips into `PreparedPianoRollArrangement`. Persistence does not add a second playback engine.

Realtime-style block rendering and `OfflineRenderer` share the same tick mapping, prepared notes, phase increment, interpolation, voice lifetime, and gain. Given identical sequence, source, root, Tempo, sample rate, origin, and duration, outputs are equivalent. Block size does not change output. Save/reload of that musical state reproduces equivalent pitched audio.

WAV export uses the current session PlaybackMode. In Piano Roll mode the export range also covers the selected sequence `endTick()` converted to timeline ticks. In Song mode the export range also covers `arrangementEndTicks`, which includes Piano Roll clip ends.

## Piano Roll workspace

Workspace tabs remain **Arrangement** | **Piano Roll**. Shared chrome keeps Import WAV, Save/Open, Export WAV, clip gain/pan/loop, transport, BPM, Swing%, test tone, Trigger Sample, and device diagnostics.

Phase 4B added:

- compact transport mode selector: **Pattern / Song / Piano Roll**
- compact Root control on the Piano Roll toolbar (0..127 plus derived name, e.g. `60` / `C4`)

Phase 4C adds compact sequence management on the Piano Roll toolbar: selector, New, Duplicate, Rename, Delete. Source and Root remain per selected sequence. Delete is disabled when only one sequence exists or when playlist clips still reference the selected sequence. Switching sequence refreshes notes, Source, Root, and clears a selected note that does not belong to the new sequence.

Phase 4D adds a second playlist lane for Piano Roll clips (green, distinct from Pattern blue). Add Piano Roll Clip places the selected sequence at the typed start tick with default length `max(sequence.endTick(), 240)`. Shared Start/Length/Apply/Delete edit the selected clip; Pattern clips still use song steps and `sampleForPatternStep`, Piano Roll clips use MusicalTick and `sampleForMusicalTick`.

The grid, piano-key strip, snap, note rectangles, and dark DAW presentation remain primary. Sequence management is not a settings form. Mode switching is explicit; entering the Piano Roll workspace does not silently change PlaybackMode.

## Project ownership (Phase 4C)

`ProjectDocument` owns:

```
pianoRoll
  selectedSequenceId
  sequences[]  // ordered, 1..128
```

A project always contains at least one sequence. New schema-6 projects (and in-memory migrations of schema 1/2/3/4) contain exactly one default sequence:

- name `Piano Roll 1`
- unique valid sequence ID
- empty `assetId`
- root pitch 60
- zero notes
- `selectedSequenceId` pointing at it

UI widgets are not authoritative storage. Note add/remove/move/resize/velocity, source, and root mutate the selected project sequence and are included on Save.

## Sequence management

Domain operations on `ProjectDocument`:

| Operation | Behaviour |
| --- | --- |
| `createPianoRollSequence()` | Unique sequence ID; smallest unused `Piano Roll N` name; root 60; no source; no notes; appended; becomes selected. Deleted names may be reused (`Piano Roll 2` after deleting that name). |
| `selectPianoRollSequence(id)` | Persists `selectedSequenceId`. Invalid ID fails and keeps the previous selection. |
| `renamePianoRollSequence(id, name)` | Trim leading/trailing whitespace; reject empty; max 64 UTF-8 bytes (same as Pattern names). Duplicate names are allowed; identity is sequence ID. |
| `duplicatePianoRollSequence(id)` | Copies assetId, root, musical note values, and storage order. New sequence ID and new note IDs. Name `X Copy`, then `X Copy 2`, `X Copy 3`. Becomes selected. Sounds equivalent until edited independently. Playlist clips that referenced the original still point at the original; they are not duplicated. |
| `removePianoRollSequence(id)` | Fails if it is the last sequence. Fails if any playlist Piano Roll clip still references it. Non-selected delete keeps selection. Selected delete uses Pattern policy: same index if a later sequence exists, otherwise the new last sequence. |

## Persistence

Newly saved projects write schemaVersion **9**. Musical fields include `sequences[].mixerChannelId`. Piano Roll audition and Song Piano Roll clips both use that assignment. Mixer VST3 inserts (schema 9) may process that routed audio; they do not receive Piano Roll MIDI.

```
pianoRoll.selectedSequenceId
sequences[].id, name, assetId, rootPitch
notes[].id, startTick, lengthTicks, pitch, velocity
playlist.pianoRollClips[].id, sequenceId, startTick, lengthTicks
```

Notes and clips are serialized in storage/insertion order. Tick values are JSON integers. IDs, root, pitch, velocity, and clip placement round-trip exactly.

Do not serialize `insertionOrder`, `noteOnSample`, `noteOffSample`, `sourceIndex`, `PreparedPianoRoll`, `PreparedPianoRollArrangement`, 32.32 phase, voice state, PlaybackMode, selected note, snap, scroll, zoom, or workspace tab.

Schema 4 (and 1/2/3 after their existing migrations) has no Piano Roll object. Load injects the default empty sequence in memory. Schema 5 has sequences but no `pianoRollClips`; load injects an empty clip vector. Pattern steps, Pattern clips, and audio clips are not converted into notes or Piano Roll clips. Opening the file does not rewrite it.

Malformed schema-5 Piano Roll data is rejected without repairing IDs: zero/too many sequences, duplicate sequence or note IDs, dangling/missing `selectedSequenceId`, invalid name/root, too many notes, negative start, length < 1, overflowing end, pitch outside 0..127, velocity outside 1..127, wrong JSON types. A valid stored `assetId` that no longer resolves is not malformed.

Malformed schema-6 Piano Roll clip data is rejected without repairing IDs: missing `pianoRollClips`, too many clips, duplicate clip IDs, dangling `sequenceId`, negative start, length < 1, overflowing end, wrong JSON types.

## Playlist Piano Roll clips (Phase 4D)

`essekstudio_core::PianoRollClip` is a JUCE-free reference plus placement:

- `id` — stable clip EntityId (not vector index, not SequenceId, not a pixel coordinate)
- `sequenceId` — referenced `PianoRollSequence`; the clip does not copy notes, assetId, or root
- `startTick` / `lengthTicks` — absolute 960-PPQ MusicalTick; interval `[startTick, startTick + lengthTicks)`

`ProjectDocument` owns the ordered `pianoRollClips` vector (max 2048). Placement uses the same `isValidNoteSpan` bounds as notes. `addPianoRollClip` requires an existing SequenceId, validates placement, generates a unique clip id, and appends. `movePianoRollClip` changes start only. `resizePianoRollClip` changes length only. `removePianoRollClip` deletes that placement only.

There is **no** automatic sequence repetition inside a clip. A long clip does not wrap sequence notes with modulo. Notes whose sequence-relative `startTick >= lengthTicks` never start. A note that starts inside the clip and would end after clip end is **hard-gated** at clip end: `globalOff = min(note.start + note.length, clip.start + clip.length)`. That is unlike Pattern clips, whose one-shot tails continue past clip end.

Global on/off samples use `sampleForMusicalTick` on **absolute** ticks (`clip.startTick + note.startTick`), never `clipStartSample + localRoundedSample`. Pattern Swing does not move Piano Roll notes.

Song compile stores unique referenced sequences once in `PreparedPianoRollArrangement`, plus bounded clip descriptors (`orderIndex`, `sequenceIndex`, `startTick`, `lengthTicks`). Sequence PCM sources stay in the snapshot even after a live clip remove so already-started pitched voices can finish. Mix-time expansion walks clip order, then prepared note order. Overlapping clips all fire, including two clips of the same SequenceId at the same location (two independent voices).

Same-sample order in Song:

1. Pattern arrangement events
2. Piano Roll arrangement note-ons
3. Piano Roll mode notes (empty in Song)

`arrangementEndTicks` is the maximum of Pattern-clip musical ends (via existing step conversion) and Piano Roll clip ends converted with `musicalTickToTimelineTicks`.

Live add/move/resize/remove and live sequence edits publish a new snapshot without seek: already-started voices keep captured pitch/gain/note-off; past note-ons of the new arrangement do not retro-fire. Transport discontinuities still reconstruct overlapping gated notes.

## Live MIDI audition (Phase 5F)

The selected sequence is also the live MIDI instrument (source, root, Mixer route). Incoming device notes are not written onto the sequence. See `docs/LIVE_MIDI.md`.

## Out of scope

Not in Phase 4D–5G Piano Roll playback: automatic Piano Roll clip looping, source/slip offset, per-clip transpose/velocity/root/stretch/swing, MIDI recording/output, pitch bend, MIDI CC, aftertouch, sustain, sample looping, time stretching, formant correction, per-note pan or automation, note probability, arbitrary tuning, tempo/swing automation, time-signature editing, Pattern ↔ note conversion, VST3 instruments, or schema 10.

Phase 5E MIDI **file** import is documented in `docs/MIDI.md`. Imported files become ordinary persistent Piano Roll notes.
