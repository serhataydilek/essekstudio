# Project format

Phase 2A does not save or load projects. The in-memory `ProjectDocument` is the editable model, but there is no `.essekstudio` file yet. The notes below remain the intended later format.

During development, projects use an original `.essekstudio` directory: `project.json` for schema-versioned document data, `plugin-state/<slot-id>.bin` for opaque plug-in state, `media/` for collected copies, and disposable cache/waveform data.

Audio normally remains externally referenced until the user runs asset collection. IDs are UUID-like immutable identifiers for tracks, clips, assets, plug-in slots, and automation lanes. Saves write a temporary manifest/state set, flush it, then atomically replace the previous generation. Autosave uses dated copies.

Loading validates the schema and migrates sequentially. Missing media is represented by relinkable placeholders; missing plug-ins retain their saved state in visible placeholders. Corrupt manifests fall back to the newest valid autosave. Packaged archives are deferred.

## Schema versions

The current `project.json` schema version is **5**.

- Schema 1: drum channels, patterns, and core project fields.
- Schema 2: Arrangement / Playlist tracks, clips, and loop range.
- Schema 3: instrument channels, instrument patterns, and notes.
- Schema 4: Mixer routing-intent and empty insert-slot placeholders. All source destinations are Master. No buses or sends.
- Schema 5: Mixer buses, returns, primary destination kind/id, and sends.

Schemas 1–4 load by sequential migration. Schema 4 writes a top-level `mixer` object without `buses`/`sends`. Older projects without `mixer` receive default routes to Master and eight empty insert slots during `ensureProjectDefaults` / `reconcileMixerState`. Schema 4 → 5 keeps those Mixer inserts and source routes, forces destinations to Master, and starts with zero buses and zero sends. Schema versions greater than 5 are rejected before replacing an active document.

Mute, solo, volume, name, and sample path remain on drum/instrument channel objects. Mixer JSON does not duplicate those source fields. Bus mute, solo, and volume are Mixer-owned and persist on each bus object.

See `docs/PHASE4_MIXER_ROUTING.md` for Mixer field layout, cycle/deletion policy, and the Phase 4B-1 audio-deferral rule.

## Schema 5 Mixer JSON

Top-level `mixer` object:

```json
{
  "masterDestinationId": 1,
  "masterInserts": [ { "occupied": false, "enabled": true }, "...8 slots" ],
  "sources": [
    {
      "kind": "drum",
      "sourceId": 1,
      "destinationKind": "master",
      "destinationId": 1,
      "inserts": [ { "occupied": false, "enabled": true } ]
    }
  ],
  "buses": [
    {
      "id": 2,
      "name": "Bus 1",
      "role": "subgroup",
      "destinationKind": "master",
      "destinationId": 1,
      "volume": 1.0,
      "muted": false,
      "solo": false,
      "inserts": [ { "occupied": false, "enabled": true } ]
    }
  ],
  "sends": [
    {
      "id": 1,
      "ownerKind": "drum",
      "ownerId": 1,
      "destinationBusId": 2,
      "level": 0.0,
      "enabled": true
    }
  ]
}
```

Field notes:

- `kind` / `ownerKind`: `drum` | `instrument` (sources); sends also allow `bus`
- `destinationKind`: `master` | `bus`
- `role`: `subgroup` | `return`
- Bus `id` is a stable project-level ID and never equals `masterDestinationId` (`1`)
- Send `id` is a stable Mixer-owned ID; duplicates to the same owner+destination are forbidden
- Runtime bus indexes, UI selection, meter values, and transient graph state are not written

Invalid persisted routes are repaired on load (`reconcileMixerState`): missing/self/cycle primaries fall back to Master; invalid or cyclic sends are removed. The project is not rejected solely for an invalid Mixer route.
