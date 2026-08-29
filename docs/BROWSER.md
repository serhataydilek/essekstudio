# Browser and sample/MIDI drag/drop (Phase 5C / 5E)

Phase 5C adds a persistent left **Browser** panel so samples enter the project by drag/drop instead of only the Import WAV button. Phase 5E extends Files to show Standard MIDI files and typed MIDI drags into Piano Roll / Arrangement note lanes. See `docs/MIDI.md`.

This phase does **not** implement preview/audition playback, time stretching, slicing, BPM/key detection, waveform editing, recording, automation, or favorites. Phase 5G adds a Plugins section for scanned VST3 **audio effects** (not mixed into WAV/MIDI file listing). See `docs/PLUGIN_HOSTING.md`.

## Layout

Browser stays on the left while Arrangement, Piano Roll, and Mixer swap in the remaining workspace. Width is resizable (session-only). Hide/show is session-only. Navigation, search, scroll, and selection are **not** written to `project.json`. Schema remains **8**.

## Sections

**Project Assets** lists `ProjectDocument` audio assets (filename, missing marker). EntityId is not the primary label. This is a view over existing project data, not a second database. MIDI files are never stored here.

**Files** is a lazy, on-demand folder view. It lists the current directory’s subfolders plus `.wav`, `.mid`, and `.midi` files. MIDI rows use a distinct colour and a `MIDI` suffix. It does not recursively scan a drive. Enumeration uses JUCE `DirectoryContentsList` on a `TimeSliceThread` (not the audio thread). Existing search/filter matches visible MIDI names as well as WAV names. Project Assets filtering is unchanged.

Supported audio import type is **PCM WAV** (`.wav`), matching `decodeWavFile`. Supported MIDI import types are `.mid` / `.midi` (PPQ Standard MIDI Files only).

## Session state

Filesystem folder starts at the user home directory. Folder, expanded listing, search text, selected row, width, and collapsed state stay in the editor session. Opening a project or navigating the Browser does not dirty musical schema.

## Drag payload

Internal drag uses a typed `juce::var` object. Do not infer kind from display text.

Audio sample / project asset:

- `type`: `essekstudio.sample`
- `kind`: `file` or `asset`
- `path` or `assetId`

MIDI file:

- `type`: `essekstudio.midi`
- `kind`: `file`
- `path`

`SampleSource` in `essekstudio_engine` remains the JUCE-independent form used by audio drop helpers. MIDI uses `parseMidiFile` / `importMidiToPianoRoll` / `importMidiToArrangement`.

## Drop behavior

Filesystem WAV drop:

1. reject unsupported extension
2. `decodeWavFile` (existing importer)
3. on failure: no asset, no PatternChannel, no clip
4. on success: `ProjectDocument::addAsset` (same path-as-source-path policy as Import WAV; no hidden path-dedup)
5. destination-specific create

Existing Project Asset drop uses `assetId` directly and does not re-import or duplicate PCM.

**Channel Rack:** `dropSampleToSelectedPattern` appends a `PatternChannel` on the selected Pattern with default mixer routing. Insertion is append (not y-position) so Channel Rack step/velocity/mixer UI stays stable. MIDI drops are rejected.

**Arrangement (audio timeline lane):** `dropSampleToArrangement` creates a normal `AudioClip` on the primary track. Start time is `timelineTicksFromArrangementX` → absolute timeline ticks (`28,224,000` ticks/second). Duration comes from decoded frame count. Mixer routing is `defaultMixerChannelId()`. This is not a Pattern clip and not a new clip type. MIDI drops are rejected.

**Piano Roll workspace / Arrangement Piano Roll lane:** MIDI only. See `docs/MIDI.md`. WAV drops remain rejected.

Invalid/malformed payload or drop on Mixer: no mutation.

Missing project assets remain listed. They may still be dropped the same way Channel Rack “Add Channel” can reference them; playback omission follows the existing missing-asset compile path. Filesystem paths are not silently rebound.

## Import WAV

The Import WAV button remains as a fallback. Browser is the preferred workflow for samples. MIDI has no separate import button; drag from Files.

## Preview

Sample audition from Browser is **not** implemented. Future Browser work can reuse prepared-asset infrastructure without callback decode.

## Architecture

Browser owns no musical truth. `ProjectDocument` remains authoritative. After objects exist, Pattern scheduling, audio clips, Mixer, FX, and Piano Roll playback are unchanged. There is no Browser realtime path, no filesystem/decode/MIDI-parse/drag/project mutation in the audio callback.

## Next boundaries

- sample audition/preview
- live MIDI device input
- VST3 / plugin hosting
