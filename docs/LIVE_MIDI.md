# Live MIDI input (Phase 5F)

> This describes Phase 5F. MIDI recording was added later: see `PHASE5I_VALIDATION.md`.

Phase 5F adds **session-only live MIDI keyboard/device audition** through the selected Piano Roll sequence instrument. Schema remains **8**. There is no MIDI recording, output, thru, clock, sync, export, CC, sustain, pitch bend, aftertouch, program change, MIDI learn, mapping, MPE, multiple simultaneous input devices, or VST3.

See also `docs/MIDI.md` for Standard MIDI **file** import (Phase 5E). The two paths do not share a queue.

## Device model

Exactly **0 or 1** selected MIDI input device at a time.

- Enumeration: `juce::MidiInput::getAvailableDevices()`
- Open: `juce::MidiInput::openDevice(identifier, callback)` then `start()`
- **Identifiers** are authoritative for the session. Names are user-facing labels only.
- Selection is **not** written to `project.json` or `audio-device.xml`. `DevicePreferences::save` strips `MIDIINPUT` records and default MIDI output attributes.
- `refreshMidiInputs()` / Refresh is sufficient for hotplug. If the selected identifier disappears, the controller stops the device, marks **Disconnected**, and requests live-MIDI panic.
- `selectMidiInput` stops/unregisters the previous callback, panics live voices, then attaches the new device. Two callbacks never feed the SPSC queue.
- `disableMidiInput` and app shutdown also panic.

## Realtime path

```
MIDI callback (or test inject)
  → compact LiveMidiEvent
  → fixed 1024-slot SPSC LiveMidiQueue
  → SamplerEngine::mix at the next audio/mixer-chunk boundary
  → live pitched sampler voice
  → Mixer insert bus + insert FX
  → pan / fader / mute / solo
  → Master FX
  → Master
```

The MIDI callback may only inspect `MidiMessage` type, treat note-on velocity 0 as note-off, push a POD event, and set an overflow/panic atomic. It does not allocate, lock the engine, mutate `ProjectDocument`, call `exp2`/`pow`, or touch the UI.

The audio callback pops events, reads immutable `PreparedLiveMidiInstrument`, and starts/stops bounded voices. It does not enumerate, open, or close MIDI devices, inspect UI/`ProjectDocument`, allocate, or call `exp2`/`pow`.

## Timing

Phase 5F does **not** claim sample-accurate hardware MIDI timestamps.

Events are consumed at the beginning of the next `SamplerEngine::mix` invocation after they reach the queue (the current MixerEngine scratch chunk, max 512 frames, which matches the device callback block when `bufferSize <= 512`).

- NoteOn starts at the first sample of that mix.
- NoteOff hard-gates the matching live voice before that mix contributes samples.

Approximate extra scheduling latency is **up to one audio block**, plus device/callback latency:

| Block at 48 kHz | ≈ ms |
| --- | --- |
| 64 | 1.33 |
| 128 | 2.67 |
| 256 | 5.33 |
| 512 | 10.67 |

## Live instrument

The selected `PianoRollSequence` is the audition instrument:

- source asset
- root pitch (unity ratio at `pitch == rootPitch` is `phaseOneQ32` = `1 << 32`)
- Mixer route

Persistent notes already in the sequence are irrelevant to an incoming NoteOn. PlaybackMode is **not** forced to Piano Roll. Audition works while transport is stopped and while Pattern / Song / Piano Roll playback is running.

`PreparedLiveMidiInstrument` is compiled on the control thread: 128 phase increments and velocity gains (`velocity / 127`, 127 = unity). Missing/unresolved source → `playable = false` → NoteOn starts no voice. Live input stays enabled.

Active live voices **capture** source buffer index, phase increment, mixer index, and gain. Later source/root/route/selected-sequence edits affect **future** NoteOns only. Compile keeps every current Piano Roll sequence source, and AudioEngine retains the previous live source asset so a source change cannot drop PCM a held live voice still mixes.

## Note matching

- Match **MIDI channel (1..16) + pitch (0..127)**
- Same-pitch repeats: **FIFO** — NoteOff releases the oldest active live voice with that channel+pitch (`liveSequenceNumber`)
- Different channels with the same pitch are independent
- All channels feed the same selected instrument (no per-channel instruments)
- NoteOff is a hard gate (no envelope/release/sustain)
- Natural source end is allowed while a key is held (one-shot, no loop)
- NoteOff for a stolen/ended voice is a no-op and must not stop an unrelated replacement in that slot
- Panic / overflow / disconnect stop **only** `isLiveMidi` voices

## Queue overflow and Panic

Capacity: **1024** events. Push/pop never allocate or grow.

On overflow:

1. set `liveMidiPanicRequested`
2. reject the new event
3. next mix: stop all live MIDI voices, `drain()` the queue (read index = write index)
4. Pattern / Song / Piano Roll / Trigger Sample voices are left intact

Explicit **Panic** and device change/disable/disconnect use the same panic flag.

## Shared 32-voice pool

Live MIDI uses the existing `SamplerEngine` pool (oldest `startSample`, then lowest index). Live MIDI competes with Pattern, Song, Piano Roll, and Trigger Sample.

Block-start order when playing:

1. live-MIDI panic
2. transport seek reconstruct (live MIDI voices preserved)
3. Trigger Sample drain
4. scheduled timeline / Pattern / arrangement / Piano Roll events
5. live MIDI NoteOn/NoteOff
6. mix voices

While transport is stopped, clips and scheduled events are not mixed; only live MIDI voices advance (on a monotonic audition clock independent of frozen transport position).

## Persistence and history

- schema stays **8**
- no MIDI device, queue, held-note, panic, or activity state in `project.json`
- no `ProjectHistory` entries for incoming notes, device selection, Refresh, or Panic
- no dirty-state changes from live performance
- persistent Source/root/routing edits remain undoable as before

## Offline / WAV

`OfflineRenderer` constructs a **fresh** `SamplerEngine`. Live queue contents are never replayed. WAV export is project-domain only.

## UI

Global transport area:

- MIDI Input combo (Off + device names; identifiers stored internally)
- Refresh
- Panic
- activity flash (message-thread timer, atomic counter)
- source status (`No source — live MIDI silent` / disconnected)

Piano Roll hint: `No source — live MIDI and Piano Roll are silent` when Source is unassigned.

Global shortcuts (Ctrl+Z / Ctrl+S / Space) are not stolen by MIDI device handling.

## Shutdown

1. `accepting = false`
2. `MidiInput::stop` / destroy (no further producer callbacks)
3. panic/clear live MIDI
4. then destroy sampler/queue/engine

## Out of scope

MIDI recording, output, thru, clock/sync, export, sustain, CC, pitch bend, aftertouch, program changes, MIDI learn/mapping, multiple simultaneous input devices, per-channel instruments, MPE, MIDI into VST3 inserts, VST3 instruments.

## Next boundary

Safe live MIDI audition + persistent Piano Roll + Mixer VST3 **audio-effect** inserts (Phase 5G) → MIDI recording into Piano Roll, or VST3 **instrument** hosting. Phase 5F does not start that work. Insert VST3 effects receive an empty MIDI buffer.
