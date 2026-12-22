# Project format

A project is a directory whose name ends in `.essekstudio` and contains `project.json`. It can also contain:

- `samples/`: copies of the audio files the project uses. Every save copies in samples that are still outside the project directory. Files with equal content are shared; different files with the same name get a number. A sample that is missing or cannot be copied keeps its original path, and the user is told.
- `backups/`: the last 10 replaced `project.json` files, named `project-<time>.json`. A save that changes nothing adds none. A failed backup does not block saving.

The current write format is **schemaVersion 10**. Schema 1 through 9 remain readable. Unknown, missing, or future (`> 10`) `schemaVersion` values are rejected and the currently open document is left unchanged. Opening a schema-1 through schema-9 file does not rewrite it; the migrated document exists only in memory until the user saves, which writes schema 10. Browser UI state, the plugin catalog, undo/redo history, MIDI import provenance (original bytes, file PPQ, source path), and live MIDI device/queue/held-note state are session-only or discarded after conversion and are never serialized. Imported MIDI notes persist as ordinary Piano Roll fields. Hosted VST3 instances persist as Mixer FX descriptors plus opaque Base64 state blobs (max 16 MiB decoded per slot).

Saves write `project.json.tmp` in the project directory, flush that file, then replace `project.json` with `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`. If the temporary write fails, the existing `project.json` is not touched. If the replace fails, save reports failure.

Recovery copies are separate from projects: `%APPDATA%\essekstudio\recovery\<session>\` holds a `project.json` with absolute sample paths and an `info.json` with the project directory and time. A running window holds a named lock for its session, so only copies from crashed sessions are offered.

## Schema 1 → 2

Schema 1 clips have no gain/pan/loop fields. On load they receive:

- `gainDb`: `0.0` (unity)
- `pan`: `0.0` (centre balance)
- `loopEnabled`: `false`
- `loopLengthTicks`: `0`

Extra keys in schema 1 are ignored, including any accidental `gainDb`/`pan` values. That keeps Phase 2B playback identical.

## Schema 2

```json
{
  "schemaVersion": 2,
  "id": "0123456789abcdef0123456789abcdef",
  "name": "Untitled",
  "assets": [
    {
      "id": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
      "sourcePath": "clip.wav",
      "originalFileName": "clip.wav",
      "sourceSampleRate": 48000.0,
      "sourceChannelCount": 1,
      "sourceFrameCount": 48000
    }
  ],
  "tracks": [
    {
      "id": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
      "name": "Audio 1",
      "type": "audio",
      "clips": [
        {
          "id": "cccccccccccccccccccccccccccccccc",
          "assetId": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
          "trackId": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
          "timelineStartTicks": "0",
          "sourceOffsetTicks": "0",
          "durationTicks": "197568000",
          "gainDb": 0.0,
          "pan": 0.0,
          "loopEnabled": true,
          "loopLengthTicks": "56448000"
        }
      ]
    }
  ]
}
```

Field notes:

- Tick fields are decimal strings. Load accepts a tick string or an exact integer.
- `durationTicks` is the clip's length on the timeline.
- `loopLengthTicks` is the repeating source region `[sourceOffsetTicks, sourceOffsetTicks + loopLengthTicks)` when `loopEnabled` is true. It does not affect playback when looping is off. Enabled loops require `loopLengthTicks > 0` and a source range that fits the known asset duration, without integer overflow.
- `gainDb` is finite and in `[-96, +24]`. Linear gain is not stored.
- `pan` is a stereo balance in `[-1, +1]`, not an equal-power pan: centre keeps L and R at the clip gain; positive pan attenuates left only; negative pan attenuates right only.
- `sourcePath` is UTF-8. Paths inside the project directory are stored relative with `/`. `missing` is recomputed from the filesystem and is not serialized.
- Runtime objects are not written: decoded buffers, waveform cache, snapshots, mailbox state, meters, playhead, device settings, precomputed multipliers, sample loop coordinates, sampler voices, sampler trigger schedules, or prepared Pattern event sample positions. Musical sequencer state is written under `sequencer` (schema 3).

## Schema 2 → 3

Schema 2 has no sequencer object. On load it receives default in-memory sequencer state:

- one Pattern named `Pattern 1`
- 16 steps, zero channels
- `tempoMilliBpm`: `120000`
- `swingMilliPercent`: `50000`
- `selectedPatternId` pointing at that Pattern

Existing schema-2 assets, tracks, and clips are preserved exactly. Audio clips are not converted into Pattern channels. Opening the file does not rewrite it. An explicit save writes schema 9, including the default sequencer, an empty playlist, a default Piano Roll sequence, default mixer routing, and empty FX chains.

Schema 1 still migrates clips as in Schema 1 → 2, then receives the same sequencer defaults.

## Schema 3

```json
{
  "schemaVersion": 3,
  "id": "0123456789abcdef0123456789abcdef",
  "name": "Untitled",
  "assets": [],
  "tracks": [],
  "sequencer": {
    "tempoMilliBpm": 120000,
    "swingMilliPercent": 50000,
    "selectedPatternId": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
    "patterns": [
      {
        "id": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
        "name": "Pattern 1",
        "stepCount": 16,
        "channels": [
          {
            "id": "cccccccccccccccccccccccccccccccc",
            "assetId": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
            "steps": [
              { "active": true, "velocity": 127 },
              { "active": false, "velocity": 100 }
            ]
          }
        ]
      }
    ]
  }
}
```

Sequencer field notes:

- Pattern vector order, channel vector order, and step index order are serialized as-is. There is no unordered-container traversal.
- PatternId, ChannelId, and assetId round-trip unchanged. A syntactically valid assetId that does not resolve to a current asset is allowed (missing-asset channel).
- Empty assetId, zero Patterns, duplicate PatternIds, duplicate ChannelIds, dangling `selectedPatternId`, invalid names, stepCount outside 1..64, step-array length mismatch, velocity outside 1..127, Tempo outside 20000..300000 milli-BPM, and Swing outside 50000..75000 milli-percent are rejected. Identities are not silently repaired.
- Collection limits: 128 Patterns per project, 64 channels per Pattern.
- Pattern names are trimmed; empty names and names longer than 64 UTF-8 bytes are invalid. Duplicate names are allowed; identity is PatternId.

## Schema 3 → 4

Schema 3 has no playlist object. On load it receives an empty in-memory Pattern-clip playlist. Sequencer state, assets, tracks, and audio clips are preserved exactly. Opening the file does not rewrite it. An explicit save writes schema 9.

Schema 1 and 2 still take their existing migrations, then receive the same empty playlist.

PlaybackMode (Pattern / Song / Piano Roll) is session control state and is **not** persisted.

## Schema 4

```json
{
  "schemaVersion": 4,
  "id": "0123456789abcdef0123456789abcdef",
  "name": "Untitled",
  "assets": [],
  "tracks": [],
  "sequencer": {
    "tempoMilliBpm": 120000,
    "swingMilliPercent": 50000,
    "selectedPatternId": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
    "patterns": [
      {
        "id": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
        "name": "Pattern 1",
        "stepCount": 16,
        "channels": []
      }
    ]
  },
  "playlist": {
    "patternClips": [
      {
        "id": "dddddddddddddddddddddddddddddddd",
        "patternId": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
        "startStep": 0,
        "lengthSteps": 16
      }
    ]
  }
}
```

Playlist field notes:

- `patternClips` is an ordered array. Insertion order is the persistent identity order and the same-sample scheduling tie-break.
- Each clip is a reference plus placement: stable clip `id`, `patternId`, `startStep`, `lengthSteps`. Pattern steps, channels, PCM, and sample positions are not stored on the clip.
- `startStep` is the absolute song sixteenth-note ordinal (`>= 0`). `lengthSteps` is a positive duration. The clip is active on the half-open interval `[startStep, startStep + lengthSteps)`.
- Clip length need not be a multiple of the referenced Pattern `stepCount`.
- Bounds: at most 2048 Pattern clips; `startStep <= 1_000_000`; `lengthSteps <= 1_000_000`; `startStep + lengthSteps <= 2_000_000`. Checked integer arithmetic rejects overflow.
- Duplicate clip ids, empty ids, dangling `patternId` (not a Pattern in the same project), negative start, zero/negative length, wrong JSON types, and oversized collections are rejected. A missing **asset** inside a Pattern remains allowed; a dangling PatternId is not.
- Audio clips stay tick-placed and are not converted to Pattern clips.

## Schema 4 → 5

Schema 4 has no `pianoRoll` object. On load it receives default in-memory Piano Roll state:

- one sequence named `Piano Roll 1`
- unique valid sequence ID
- empty `assetId`
- `rootPitch`: `60`
- zero notes
- `selectedSequenceId` pointing at that sequence

Existing schema-4 assets, tracks, audio clips, sequencer, and playlist are preserved exactly. Pattern steps, Pattern clips, and audio clips are not converted into Piano Roll notes. Opening the file does not rewrite it. An explicit save writes schema 9, including the default sequence, default mixer routing, and empty FX chains.

Schema 1, 2, and 3 still take their existing migrations, then receive the same default Piano Roll sequence.

PlaybackMode remains session-only and is not written.

## Schema 5

```json
{
  "schemaVersion": 5,
  "id": "0123456789abcdef0123456789abcdef",
  "name": "Untitled",
  "assets": [],
  "tracks": [],
  "sequencer": {
    "tempoMilliBpm": 120000,
    "swingMilliPercent": 50000,
    "selectedPatternId": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
    "patterns": [
      {
        "id": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
        "name": "Pattern 1",
        "stepCount": 16,
        "channels": []
      }
    ]
  },
  "playlist": {
    "patternClips": []
  },
  "pianoRoll": {
    "selectedSequenceId": "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee",
    "sequences": [
      {
        "id": "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee",
        "name": "Piano Roll 1",
        "assetId": "",
        "rootPitch": 60,
        "notes": [
          {
            "id": "ffffffffffffffffffffffffffffffff",
            "startTick": 0,
            "lengthTicks": 960,
            "pitch": 60,
            "velocity": 127
          }
        ]
      }
    ]
  }
}
```

Piano Roll field notes:

- Sequence vector order and note vector order are serialized as-is. There is no unordered-container traversal. Note storage order is insertion order; `insertionOrder` is reconstructed as `0..n-1` on load and is not a JSON field.
- SequenceId and NoteId round-trip unchanged. Sequence identity is not the display name or vector index. Note IDs are unique project-wide. Sequence IDs are unique project-wide.
- `assetId` may be empty. A syntactically valid assetId that does not resolve to a current asset is allowed (missing-asset sequence). Playback omits pitched events; the sequence remains editable. The compiler does not rebind.
- `rootPitch` is an integer 0..127 per sequence (default 60).
- Note `startTick` / `lengthTicks` are JSON integers (not timeline-tick strings). Pitch 0..127, velocity 1..127.
- Empty sequences, zero sequences, more than 128 sequences, more than 65536 notes in a sequence, duplicate sequence or note IDs, dangling `selectedSequenceId`, invalid names, invalid root, negative start, length < 1, overflowing end, pitch/velocity out of range, and wrong JSON types are rejected. Identities are not silently repaired.
- Sequence names are trimmed; empty names and names longer than 64 UTF-8 bytes are invalid. Duplicate names are allowed; identity is SequenceId.
- Derived playback data is not written: `PreparedPianoRoll`, sample positions, 32.32 phase, voice state, PlaybackMode, selected note, snap, scroll, zoom, or workspace tab.

## Schema 5 → 6

Schema 5 has no `playlist.pianoRollClips` field. On load it receives an empty in-memory Piano Roll clip vector. Sequences, Pattern clips, audio clips, and sequencer state are preserved exactly. Opening the file does not rewrite it. An explicit save writes schema 9, including `"pianoRollClips": []` when none exist, default mixer routing, and empty FX chains.

Schema 1, 2, 3, and 4 still take their existing migrations, then receive the same empty Piano Roll clip vector.

PlaybackMode remains session-only and is not written.

## Schema 6

```json
{
  "schemaVersion": 6,
  "id": "0123456789abcdef0123456789abcdef",
  "name": "Untitled",
  "assets": [],
  "tracks": [],
  "sequencer": {
    "tempoMilliBpm": 120000,
    "swingMilliPercent": 50000,
    "selectedPatternId": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
    "patterns": [
      {
        "id": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
        "name": "Pattern 1",
        "stepCount": 16,
        "channels": []
      }
    ]
  },
  "playlist": {
    "patternClips": [],
    "pianoRollClips": [
      {
        "id": "cccccccccccccccccccccccccccccccc",
        "sequenceId": "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee",
        "startTick": 0,
        "lengthTicks": 1920
      }
    ]
  },
  "pianoRoll": {
    "selectedSequenceId": "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee",
    "sequences": [
      {
        "id": "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee",
        "name": "Piano Roll 1",
        "assetId": "",
        "rootPitch": 60,
        "notes": []
      }
    ]
  }
}
```

Piano Roll clip field notes:

- `pianoRollClips` is an ordered array. Insertion order is the persistent identity order and the same-sample scheduling tie-break.
- Each clip is a reference plus placement: stable clip `id`, `sequenceId`, `startTick`, `lengthTicks`. Sequence notes, assetId, root, PCM, and sample positions are not stored on the clip.
- `startTick` is the absolute song MusicalTick (`>= 0`). `lengthTicks` is a positive duration. The clip is active on the half-open interval `[startTick, startTick + lengthTicks)`.
- Clip length need not equal the referenced sequence `endTick()`. There is no automatic sequence looping inside the clip.
- Bounds match notes: `isValidNoteSpan` (`startTick + lengthTicks` must not overflow `maxNoteEndTick`). At most 2048 Piano Roll clips.
- Duplicate clip ids, empty ids, dangling `sequenceId` (not a sequence in the same project), negative start, zero/negative length, wrong JSON types, missing `pianoRollClips` on schema 6, and oversized collections are rejected. A missing **asset** inside a sequence remains allowed; a dangling SequenceId is not.
- Tick values are JSON integers (not timeline-tick strings).
- Derived playback data is not written: `PreparedPianoRollArrangement`, occurrence sample positions, 32.32 phase, or voice state.

## Schema 6 → 7

Schema 6 has no mixer object and no source `mixerChannelId` fields. On load it receives:

- one Master bus (unity, unmuted)
- one regular insert named `Insert 1` (unity, center, unmuted, unsoloed)
- every audio clip, Pattern channel, and Piano Roll sequence routed to that insert

Opening the file does not rewrite it. An explicit save writes schema 9 with `"mixer"` and `mixerChannelId` on sources.

Schema 1–5 still take their existing migrations, then receive the same default mixer and legacy routing.

## Schema 7 → 8

Schema 7 has mixer channels and routing but no FX chains. On load it receives empty `fxSlots` arrays on Master and every regular insert. Mixer IDs, names, volume, pan, mute, solo, and source routing are preserved. Opening the file does not rewrite it. An explicit save writes schema 9.

## Schema 8

```json
{
  "schemaVersion": 8,
  "mixer": {
    "master": {
      "volumeMilliDb": 0,
      "mute": false,
      "fxSlots": [
        {
          "id": "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee",
          "type": "utilityGain",
          "bypass": false,
          "parameters": { "gainMilliDb": -2000 }
        }
      ]
    },
    "channels": [
      {
        "id": "dddddddddddddddddddddddddddddddd",
        "name": "Insert 1",
        "volumeMilliDb": 0,
        "pan": 0,
        "mute": false,
        "solo": false,
        "fxSlots": [
          {
            "id": "ffffffffffffffffffffffffffffffff",
            "type": "hardClip",
            "bypass": false,
            "parameters": { "thresholdMilli": 800 }
          }
        ]
      }
    ]
  }
}
```

Mixer field notes:

- `mixer.channels` is ordered. Identity is channel `id`, not index or name. At least one and at most 64 regular channels.
- `volumeMilliDb` is an integer in `[-60000, +12000]`. `0` is unity. Linear gain is compiled, not stored.
- `pan` is an integer in `[-1000, +1000]` (stereo balance, center unity).
- `mute` / `solo` are booleans. Master has volume and mute only; it is not a routing target.
- Audio clips, Pattern channels, and Piano Roll sequences persist `mixerChannelId` referring to a regular insert. Dangling ids are rejected.
- `fxSlots` is ordered processing order, 0..8 slots per insert and on Master. Slot `id` is unique among mixer FX slots. Schema 8 `type` is `utilityGain` or `hardClip`. Schema 9 also allows `externalPlugin`. Unknown types are rejected.
- Utility Gain persists `gainMilliDb` in `[-24000, +24000]`. Hard Clip persists `thresholdMilli` in `[10, 1000]`. Prepared linear gain and float threshold are not written.
- Transient meters, fader pixels, prepared linear gains, and plugin runtime objects are not written.

## Schema 8 → 9

Schema 8 has built-in FX only. On load those Utility Gain / Hard Clip slots are preserved with empty VST fields. Opening the file does not rewrite it. Audio output of a schema-8 project is unchanged. An explicit save writes schema 9.

## Schema 9

```json
{
  "schemaVersion": 9,
  "mixer": {
    "master": {
      "volumeMilliDb": 0,
      "mute": false,
      "fxSlots": []
    },
    "channels": [
      {
        "id": "dddddddddddddddddddddddddddddddd",
        "name": "Insert 1",
        "volumeMilliDb": 0,
        "pan": 0,
        "mute": false,
        "solo": false,
        "fxSlots": [
          {
            "id": "ffffffffffffffffffffffffffffffff",
            "type": "externalPlugin",
            "bypass": false,
            "parameters": {
              "format": "VST3",
              "name": "Example EQ",
              "manufacturer": "Example",
              "uniqueId": "12345",
              "fileOrIdentifier": "C:/Program Files/Common Files/VST3/Example.vst3",
              "identifierString": "VST3-…",
              "version": "1.0",
              "descriptiveName": "Example EQ",
              "state": "AQIDBA=="
            }
          }
        ]
      }
    ]
  }
}
```

External plugin field notes:

- `format` must be `VST3`. Other formats are malformed.
- Descriptor identity uses format + uniqueId, then identifierString if both sides have it, else fileOrIdentifier. Display name is not sufficient.
- `state` is optional Base64 of opaque plugin bytes. Invalid Base64, or decoded size above 16 MiB, is malformed. A missing plugin on this machine is still valid project JSON.
- Runtime `AudioPluginInstance` pointers, editors, and the KnownPluginList catalog are not project schema. Future schema 10 is rejected.

Device preferences remain at the JUCE user-application-data path (`essekstudio/audio-device.xml`) and are not part of the project. The scanned plugin catalog may live at `essekstudio/plugin-catalog.xml` in the same application-data directory.

Exported 24-bit stereo PCM WAV files are external render outputs. They are not stored inside the `.essekstudio` directory and are not project schema.

## Schema 9 to 10: instrument slots

Schema 9 migrates deterministically without adding instruments or changing source behavior. A schema 10 Piano Roll sequence may contain `instrument`, an object with `missing` and a single-element `fxSlots` array. Its slot reuses the bounded Base64 descriptor/state format and has `role: "instrument"`. Effect slots write `role: "audioEffect"`; legacy effects default to that role. Unknown roles are rejected.

The instrument slot ID is unique across instrument and effect slots. Sequence duplication gives the instrument a fresh ID. The enclosing sequence ID targets notes and its `mixerChannelId` routes the instrument output. Existing sampler asset metadata is retained for recovery after removing the instrument. An assigned instrument takes precedence over the sample source.

Missing instruments retain name, exact descriptor, state, ID, bypass, and routing. Availability is checked at runtime and captured into `missing` on save; failure produces silence for that source. Runtime instances and editor pointers are never serialized.
