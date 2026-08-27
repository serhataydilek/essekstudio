# Project format

A project is a directory whose name ends in `.essekstudio` and contains `project.json`. Audio files stay at their referenced paths; this phase does not copy, collect, or rewrite media.

The current write format is **schemaVersion 4**. Schema 1, 2, and 3 remain readable. Unknown, missing, or future (`> 4`) `schemaVersion` values are rejected and the currently open document is left unchanged. Opening a schema-1, schema-2, or schema-3 file does not rewrite it; the migrated document exists only in memory until the user saves, which writes schema 4.

Saves write `project.json.tmp` in the project directory, flush that file, then replace `project.json` with `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`. If the temporary write fails, the existing `project.json` is not touched. If the replace fails, save reports failure.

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

Existing schema-2 assets, tracks, and clips are preserved exactly. Audio clips are not converted into Pattern channels. Opening the file does not rewrite it. An explicit save writes schema 4, including the default sequencer and an empty playlist.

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

Schema 3 has no playlist object. On load it receives an empty in-memory Pattern-clip playlist. Sequencer state, assets, tracks, and audio clips are preserved exactly. Opening the file does not rewrite it. An explicit save writes schema 4.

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

Device preferences remain at the JUCE user-application-data path (`essekstudio/audio-device.xml`) and are not part of the project.

Exported 24-bit stereo PCM WAV files are external render outputs. They are not stored inside the `.essekstudio` directory and are not project schema.

## Session-only Piano Roll (Phase 4A / 4B)

Schema remains **4**. `PianoRollSequence` / `PianoRollNote`, session root pitch, PlaybackMode, prepared phase increments, and derived sample positions are runtime session state. They are not written to `project.json`. There is no schema-5 placeholder. Opening a project or reconstructing the session discards the note sequence and resets root to 60 and mode to Pattern. Pattern clips still persist `startStep` / `lengthSteps`; `tickForSongStep` is a conversion helper only.
