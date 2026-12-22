# Undo / redo and keyboard shortcuts (Phase 5D)

Phase 5D adds a bounded, session-only project edit history and a small global shortcut router. Schema remains **8**. History is not written to `project.json`.

## Architecture

`essekstudio_core::ProjectHistory` sits above widgets. Arrangement, Piano Roll, Mixer, Channel Rack, Browser drops, Tempo, and Swing share one linear stack.

Each committed user intention is one transaction:

- human-readable name (`Add Note`, `Move Note`, `Drop Sample to Channel Rack`, …)
- `ProjectContents` before
- `ProjectContents` after

`ProjectContents` is compact domain state (IDs, names, notes, clips, mixer/FX parameters). It does **not** copy decoded PCM, `PreparedBuffer`, `EngineSnapshot`, mixer scratch, or Browser UI state. A 256-entry stack cannot grow with sample data.

Undo/redo restores through `ProjectDocument::replaceValidated`. EntityIds, vector order, and references come back as they were. Create → undo → redo restores the same IDs. Delete → undo restores the same IDs and original order.

Redo of a discarded branch is impossible: a new edit after undo clears the redo stack.

Bound: **256** transactions. The oldest undo entry is discarded when the limit is exceeded.

## Gestures

Pointer drags must not record one entry per `mouseMove`.

- `mouseDown` / slider `onDragStart`: `beginGesture(name)` captures original contents
- live drag mutates the document and publishes snapshots as before
- `mouseUp` / `onDragEnd`: `commitGesture` records original → final if they differ
- unchanged gestures create no history entry
- Escape cancels an active gesture and restores the captured original

This covers note move/resize, mixer fader/pan, Utility Gain, and Hard Clip threshold. Discrete clicks (toggle step, mute, add FX) are one `perform` each.

## Dirty state

Dirty tracking uses history tokens, not widget chatter.

- new / open: `clear()` — clean, empty stacks
- edit / committed gesture: dirty
- successful Save: `markSaved()` at the current history position
- undo back to that saved token: clean
- redo away from it: dirty
- failed Save: does not call `markSaved`

Browser navigation, workspace tabs, snap, selection, PlaybackMode, and transport do not create history entries and do not by themselves dirty the project.

## Coverage

Undoable:

- Piano Roll: add/delete/move/resize notes, inspector, velocity, root, source, mixer route, create/rename/duplicate/delete sequence, MIDI file import
- Pattern / Channel Rack: step toggle, velocity, add/remove channel, mixer route, create/rename/duplicate/delete Pattern, step count
- Arrangement: audio clip inspector edits, Pattern clip add/move/resize/delete, Piano Roll clip add/move/resize/delete, Browser sample drop, MIDI import to Arrangement Piano Roll lane
- Mixer: create/rename/delete insert, volume, pan, mute, solo, Master volume/mute, source routing
- FX: add/remove/bypass/reorder, Utility Gain, Hard Clip threshold
- Tempo / Swing (committed on Return or focus loss)
- Import WAV / filesystem Browser drop (one transaction for import + created object)

Not undoable (session/editor):

- workspace tab, Browser folder/search/width, scroll, zoom, note/clip/mixer selection, snap, play/stop, transport position, PlaybackMode

Sequence and Pattern *selection* publish playback snapshots but are not history entries.

## Browser drop policy

A Project Asset drop is one transaction. Undo removes the created PatternChannel or audio clip and restores the previous document.

A filesystem WAV drop also imports through the existing `decodeWavFile` / `addAsset` path in that same transaction. Undo restores the document from immediately before the drop, which **removes the newly created asset** when nothing else in that snapshot referenced it. The user's source WAV on disk is never deleted.

MIDI file import (Piano Roll workspace or Arrangement Piano Roll lane) is also one transaction. Undo removes every sequence and clip created by that import. Failed parse/preflight creates no history entry.

## Realtime

Undo/redo is a control-thread project restore plus the normal `AudioEngine::setProject` compile/publish. The audio callback does not inspect history, execute commands, or lock the undo stack.

Undo is not a transport seek:

- past note-ons do not retro-fire
- already-sounding sampler voices keep captured per-voice state (existing live-edit rules)
- mixer/FX from the new snapshot apply from the next mix block
- removing a source while a voice is active follows existing live-remove semantics

## Shortcuts

Resolved by `essekstudio_core::resolveShortcut` (JUCE-free) then applied in the shell:

| Key | Action |
| --- | --- |
| Ctrl+Z | Undo |
| Ctrl+Shift+Z | Redo |
| Ctrl+Y | Redo |
| Ctrl+S | Save (in-place if a project directory is already known, otherwise Save As) |
| Ctrl+Shift+S | Save As |
| Ctrl+N | New project |
| Ctrl+O | Open |
| Space | Play / Stop |
| Delete / Backspace | contextual musical delete |
| Escape | cancel active gesture |

Text-field focus: Space, Delete, Backspace, and Ctrl+Z/Y stay with the editor (native text undo while uncommitted). Ctrl+S and Ctrl+Shift+S still save.

Contextual Delete uses the visible workspace, not a hidden selection in another tab:

- Piano Roll: selected note
- Arrangement: selected playlist clip
- Mixer / Channel Rack / Browser: no musical delete from the global shortcut

## UI

Compact Undo / Redo buttons sit on the top project row. They disable when unavailable. Tooltips use history names (`Undo Move Note`).

## Persistence

Schema remains 9. Opening or navigating the Browser, or merely having undo available, does not rewrite `project.json`. History stacks, cursor, saved token, and key bindings are never serialized.

## Next boundaries

Undo/Redo + efficient workflow is in place. Phase 5E MIDI **file** import uses the same history (see `docs/MIDI.md`). Phase 5F live MIDI audition creates **no** history entries (device select, Panic, and incoming notes). Phase 5G VST3 slot add/remove/bypass/reorder are history transactions; native plugin-editor parameter moves dirty the project without per-knob undo.

Next likely work:

- MIDI recording into the selected Piano Roll sequence
- VST3 instrument hosting

Do not start those in this phase. Sample audition remains future Browser work.
