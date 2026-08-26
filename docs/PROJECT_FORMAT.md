# Project format

A project is a directory whose name ends in `.essekstudio` and contains `project.json`. Audio files stay at their referenced paths; this phase does not copy, collect, or rewrite media.

The current write format is **schemaVersion 2**. Schema 1 remains readable. Unknown, missing, or future (`> 2`) `schemaVersion` values are rejected and the currently open document is left unchanged. Opening a schema-1 file does not rewrite it; the migrated document exists only in memory until the user saves, which writes schema 2.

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
- Runtime objects are not written: decoded buffers, waveform cache, snapshots, mailbox state, meters, playhead, device settings, precomputed multipliers, sample loop coordinates, sampler voices, sampler trigger schedules, session tempo, session swing, or session pattern/channel-rack state (including step active flags and velocity).

Device preferences remain at the JUCE user-application-data path (`essekstudio/audio-device.xml`) and are not part of the project.

Exported 24-bit stereo PCM WAV files are external render outputs. They are not stored inside the `.essekstudio` directory and are not project schema.
