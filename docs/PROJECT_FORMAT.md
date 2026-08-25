# Project format

Phase 2B ships the first on-disk project format. A project is a directory whose name ends in `.essekstudio` and contains `project.json`. Audio files stay at their referenced paths; this phase does not copy, collect, or rewrite media into `media/`.

`project.json` uses **schemaVersion 1**. That is the initial schema for this tree. No earlier schema has shipped, so there are no migrations. Unknown, missing, or future `schemaVersion` values are rejected and the currently open document is left unchanged.

Saves write `project.json.tmp` in the project directory, flush that file, then replace `project.json` with `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`. That is the Windows replace used here; it is not a stronger durability claim. If the temporary write fails, the existing `project.json` is not touched. If the replace fails, save reports failure.

## Schema 1

```json
{
  "schemaVersion": 1,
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
          "durationTicks": "28224000"
        }
      ]
    }
  ]
}
```

Field notes:

- Tick fields are written as decimal strings so values above `2^53` survive JSON. Load accepts a tick string or an exact integer.
- `sourcePath` is UTF-8. If the file is inside the `.essekstudio` directory it is stored relative with `/`. External files stay absolute. Missing files do not fail the load; `missing` is recomputed from the filesystem and is not serialized.
- Track `type` may be omitted (treated as `audio`). Any other type is rejected.
- A project must contain at least one track. Duplicate IDs, dangling `assetId`, mismatched `clip.trackId`, and negative timing are rejected.
- Unknown keys in schema 1 are ignored. Runtime objects are not written: decoded buffers, waveform cache, snapshots, mailbox state, meters, playhead, device settings, or worker jobs.

Device preferences remain at the JUCE user-application-data path (`essekstudio/audio-device.xml`) and are not part of the project.

Autosave, crash recovery, packaged archives, asset collection, and relink UI are later work.
