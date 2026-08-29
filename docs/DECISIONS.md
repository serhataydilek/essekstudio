# Architecture decisions

## ADR-001: Windows C++20 JUCE desktop stack

Use Windows 11 x64, C++20, JUCE, CMake, and MSVC. This optimizes for the personal target platform and JUCE’s native GUI/audio/MIDI facilities. Browser/Electron, Python core, and cross-platform support are out of scope.

## ADR-002: Pinned source dependencies

Use JUCE 8.0.15 and Catch2 3.7.1 as Git submodules. Pins make the bootstrap reproducible without silently installing dependencies. JUCE licence review is required before distribution.

## ADR-003: Authoritative document and immutable render snapshots

Keep the document independent of UI and compile it into immutable engine snapshots. This protects the callback from structural mutation and supports offline rendering.

## ADR-004: Stable IDs and directory project format

Use immutable UUID-like IDs and a schema-versioned `.essekstudio` project directory with JSON manifest and separate opaque plug-in state.

## ADR-005: VST3 discovery (updated Phase 5G)

Phase 5G scans VST3 effects **in-process** with JUCE `PluginDirectoryScanner` / `KnownPluginList` on a background thread. Catalog XML may persist under application data. Out-of-process helper scanning, crash sandboxing, and delay compensation remain later decisions. Third-party plugins can crash the host.

## ADR-006: Sample-accurate transport clock

Authoritative transport time is an `int64` sample position advanced only by audio-callback frame counts. Elapsed seconds are derived for display. Play starts advancing; Stop freezes position; Play again resumes; Return-to-start zeros the position and, if already playing, continues playing from zero. Device restart does not reset the timeline. A sample-rate change converts position so logical elapsed time is preserved: `newPos = round(oldPos * newRate / oldRate)`. Test tone enablement is independent of transport.

## ADR-007: Bounded SPSC transport commands

UI publishes Play/Stop/Return-to-start into a 16-slot lock-free SPSC queue of `uint32_t` command ids. The audio thread drains the queue in FIFO order at the start of each block so sequences such as Play → Stop → Return-to-start → Play remain ordered. This is not a general-purpose engine command bus.

## ADR-008: Absolute tick timeline

Store clip placement in integer ticks at 28,224,000 per second, not in the current device sample index. Convert to render samples with rounded 64-bit integer math. This is deterministic, survives sample-rate changes, and can later host a tempo map without rewriting clip identity. Clips are not beat-based in Phase 2A.

## ADR-009: Epoch mailbox for engine snapshots

Publish prepared snapshots with an atomic raw pointer plus an epoch handshake. `loadForAudio` seqlock-retries until the epoch and pointer are consistent, then records that epoch; the message thread reclaims retired `unique_ptr`s only after that handshake. This avoids `shared_ptr` last-release destruction on the audio thread and closes the window where epoch and pointer could be observed from different publishes.

## ADR-010: In-memory WAV prepare and pre-resample

Phase 2A fully decodes short WAV assets on a worker and pre-resamples them to the current engine rate before publish. The callback copies/mixes prepared stereo PCM. This trades memory for real-time safety. Streaming, arbitrary codecs, and files longer than 120 s at 192 kHz are out of scope.

## ADR-011: Schema 1 project directory and engine-side JSON

The first shipped project format is schemaVersion 1 inside a `.essekstudio` directory. Core stays JUCE-free; `juce::JSON` is used only in `essekstudio_engine::ProjectIo`. Tick fields are decimal strings. Windows save writes `project.json.tmp`, flushes, and replaces with `MoveFileExW` `MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH`.

## ADR-012: Schema 2 clip gain, balance pan, and source loops

Newly saved projects write schemaVersion 2. Schema 1 loads in memory with `gainDb = 0`, `pan = 0`, `loopEnabled = false`, `loopLengthTicks = 0` and is not rewritten until an explicit save. Gain is stored in dB `[-96, +24]` and converted to linear multipliers at compile time (`0 dB` is exactly `1.0`). Pan is a stereo balance, not an equal-power pan law, so centre playback matches Phase 2B. `durationTicks` is timeline length; `loopLengthTicks` is the repeating source region. Loop source position is derived from an absolute timeline offset modulo loop length so repetitions cannot accumulate tick-rounding error.

## ADR-013: Isolated offline renderer sharing clip mix semantics

Offline export compiles a frozen `ProjectDocument` copy into a private `EngineSnapshot` and renders with `mixPreparedClips`. It does not hijack the live mailbox or require a device. Canonical output is 24-bit stereo PCM WAV. Internal sums stay unclipped; saturation happens only when converting to integer PCM. Missing/unprepared assets remain silent with a warning. Test tone is runtime diagnostics and is omitted from export. Schema stays at 2 because export settings are session state, not project data.

## ADR-014: Bounded one-shot sampler on the shared snapshot graph

Sampler playback is a compiled snapshot concern, not project schema. `SamplerCompileInput` lists source assets and sample-accurate triggers; compile reuses `PreparedBuffer` PCM already produced for clips. `SamplerEngine` is a 32-voice preallocated pool mixed after `mixPreparedClips` on both the device callback and `OfflineRenderer`. Overlapping voices sum. At capacity the oldest `startSample` is stolen, then the lowest voice index. Live “Trigger Sample” uses a 16-slot lock-free SPSC queue and starts at the next mixed block. Schema remains 2.

## ADR-015: Session pattern and channel rack without playback

A JUCE-free `Pattern` in `essekstudio_core` owns channel order, `EntityId` identity, and steps (default 16, max 64). Channels store a project `assetId` only. The editor UI mutates that object on the message thread. Patterns are not serialized; schema stays 2. Phase 3B did not schedule sampler events. Phase 3C compiles `enumerateActiveSteps` into a one-cycle `PreparedPattern` (see ADR-016). Phase 3D adds per-step velocity and session swing (see ADR-017). The Phase 3A live Trigger Sample queue is not the sequencer path.

## ADR-016: Absolute-ordinal pattern playback with session milli-BPM

Phase 3C maps sixteenth-note pattern steps to engine samples with integer milli-BPM (`120000` = 120 BPM) and

`sampleForPatternStep(n) = (n * sampleRate * 15000 + milliBpm / 2) / milliBpm`

so timing is computed from an absolute musical ordinal rather than accumulated rounded step lengths. One pattern cycle is compiled into `PreparedPattern`; repeating cycles are derived at mix time. The Phase 3A 1024-trigger compile cap is not a pattern duration horizon. Pattern events enter `SamplerEngine` directly; the live Trigger Sample SPSC queue is not used. Tempo, Pattern, channels, and steps remain session-only; schema stays 2. Live pattern/tempo edits publish a new snapshot at a block boundary and do not reset already-started voices.

## ADR-017: Per-step velocity and absolute-grid session swing

Phase 3D stores integer velocity `1..127` (default 127) on each `PatternStep` independently of `active`. Compiled event gain is `velocity / 127` with 127 as exactly `1.0f`. `SamplerEngine::Voice` captures that gain at start so a later snapshot cannot change an already-running one-shot. Manual Trigger Sample and Phase 3A scheduled triggers remain unity.

Session swing is integer milli-percent `50000..75000` (default `50000`). The four-argument `sampleForPatternStep` overlays swing on the Phase 3C formula: even absolute ordinals stay on the straight grid; odd ordinal `2k+1` is quantized from `2k + 2S` sixteenths. Parity uses `cycleIndex * stepCount + stepIndex`, so odd Pattern lengths do not reset swing each cycle. `50000` is bit-identical to the three-argument function. Swing, velocity, Pattern, and Tempo remain session-only in Phase 3D; schema stays 2. Phase 3E persists them (ADR-018).

## ADR-018: Schema 3 persistent Pattern collection

Newly saved projects write schemaVersion 3. `ProjectDocument` owns Tempo, Swing, `selectedPatternId`, and an ordered Pattern vector. Schema 1 still migrates clip defaults, then schema 1 and 2 receive one default Pattern (`Pattern 1`, 16 steps, no channels, 120000 milli-BPM, 50000 milli-percent). Opening a legacy file does not rewrite disk; an explicit save writes schema 3.

Create uses the smallest unused `Pattern N`. Rename trims whitespace and rejects empty names and names longer than 64 UTF-8 bytes. Duplicate copies musical content with new PatternId and ChannelIds; name is `Name Copy` then `Name Copy 2`. Delete refuses the last Pattern; deleting the selected Pattern selects the Pattern now at that index, else the previous last Pattern. ChannelIds are unique project-wide. Malformed schema-3 sequencer JSON is rejected without silently repairing identities. Missing asset files keep their assetId.

Playback still compiles only the selected Pattern on the control thread. Live selection publishes a new snapshot at a block boundary. Already-started voices continue. The new Pattern is authoritative for occurrences at or after the first mix block that observes the new snapshot; past events from the new Pattern are not reconstructed. Playlist Pattern clips are Phase 3F (ADR-019).

## ADR-019: Schema 4 playlist Pattern clips and Song-mode arrangement

Newly saved projects write schemaVersion 4. `ProjectDocument` owns an ordered `patternClips` vector of `{ id, patternId, startStep, lengthSteps }`. A clip is a PatternId reference plus a half-open musical interval in absolute song sixteenths. Schema 3 (and 1/2 after their existing migrations) loads with an empty playlist. Opening a legacy file does not rewrite disk; an explicit save writes schema 4.

PlaybackMode (Pattern / Song) is session state, default Pattern, and is not persisted. Pattern mode compiles the selected Pattern as in Phase 3E. Song mode compiles unique referenced Patterns once into `PreparedArrangement` plus bounded clip descriptors; repetitions are derived at mix time from global song ordinal `G` with `localStep = (G - startStep) % stepCount` and `sampleForPatternStep(G, ...)`. Swing parity uses `G`, not local step. Overlapping clips all fire. Clip end does not mute tails. A Pattern with playlist references cannot be deleted. Duplicate Pattern does not duplicate clips.

Prepared clips are not pre-expanded. The callback reads only the published arrangement. Live add/move/resize/remove publish a new snapshot without seek reconstruction. Transport discontinuities still reconstruct overlapping tails.

## ADR-020: Session Piano Roll note model at 960 PPQ without playback

Phase 4A stores pitched notes as JUCE-free `PianoRollSequence` / `PianoRollNote` objects with stable `EntityId`s, integer `MusicalTick` start/length at 960 PPQ, MIDI-style pitch 0..127, and velocity 1..127. Interval is half-open. Overlaps including identical musical notes are legal. Enumeration is start, then pitch, then insertion order. Operations validate atomically.

This is a distinct domain from `TimelineTime` wall-clock ticks and from Pattern sixteenth steps. `tickForSongStep(n) = n * 240` is a conversion helper only; Pattern-clip persistence is unchanged. Schema stays 4. Notes are not written to `project.json`. Opening a project resets the session sequence.

The Piano Roll UI is a projection. `AudioFoundationComponent` owns the editor. Phase 4A notes were not compiled into `EngineSnapshot` and produced no audio. Phase 4B compiles them into `PreparedPianoRoll` (ADR-021).

## ADR-021: Sample-accurate pitched Piano Roll playback without persistence

Phase 4B maps absolute 960-PPQ ticks to engine samples with `sampleForMusicalTick`: checked `round_half_up(tick * rate * 60000 / (960 * milliBpm))`. Pattern Swing is not applied. Note-on/off are half-open sample intervals derived from absolute tick ends, not accumulated rounded durations. If quantized off <= on, the note is silent.

Session root pitch defaults to 60 (C4). Ratio is `2^((P-R)/12)`, prepared once as unsigned 32.32 `phaseIncrementQ32` (`exp2` only at compile). Callback mixing uses that increment plus linear interpolation, with a unity integer fast path when increment is `1<<32` and fraction is 0. Velocity reuses `stepVelocityToGain`.

`SamplerEngine` voices gain `gated` / `pitched` / `noteOffSample` / `sourcePhaseQ32` / `phaseIncrementQ32`. Pattern and Trigger Sample one-shots stay ungated unity-rate natural-end voices on the same 32-voice pool. Same-pitch overlaps are independent voices. Live snapshot edits capture pitch/gain/note-off; they do not retro-fire. Transport seek reconstructs sounding notes at `elapsed * increment` and skips naturally exhausted sources.

PlaybackMode extends to Pattern / Song / Piano Roll (session-only, default Pattern). The three sequencers are mutually exclusive. Piano Roll mode plays the finite selected sequence once from transport origin; it does not loop. Prepared phase increments and sample positions are not persisted. Phase 4C persists the musical sequence (ADR-022).

## ADR-022: Schema 5 persistent Piano Roll sequence collection

Newly saved projects write schemaVersion 5. `ProjectDocument` owns `pianoRoll.selectedSequenceId` and an ordered `sequences` vector of `PianoRollSequence` (`id`, `name`, `assetId`, `rootPitch`, notes). A project always has 1..128 sequences. Note IDs are unique project-wide. Sequence IDs are unique project-wide. Names are labels (trim, reject empty, max 64 UTF-8 bytes; duplicates allowed). Storage vector order is insertion order and is enough to reconstruct `notesInMusicalOrder` after load; `insertionOrder` is not serialized.

Schema 4 (and 1/2/3 after existing migrations) loads one default sequence (`Piano Roll 1`, root 60, no source, zero notes). Opening a legacy file does not rewrite disk; an explicit save writes schema 5. Pattern steps, Pattern clips, and audio clips are not converted into notes.

Create uses the smallest unused `Piano Roll N`. Duplicate copies musical content with new sequence and note IDs (`X Copy` / `X Copy N`) and becomes selected. The last sequence cannot be deleted. Selected-sequence deletion uses the same index-or-previous-last policy as Patterns.

Compile in Piano Roll mode uses only `selectedPianoRollSequence()`. Live sequence switch is a snapshot generation change, not a seek: captured voices continue; past note-ons of the newly selected sequence do not retro-fire. PlaybackMode, selected note, snap, scroll, and zoom remain session-only. Playlist Piano Roll clips are Phase 4D (ADR-023).

## ADR-023: Schema 6 persistent Piano Roll clips and Song arrangement

Newly saved projects write schemaVersion 6. `ProjectDocument` owns an ordered `pianoRollClips` vector of `{ id, sequenceId, startTick, lengthTicks }`. A clip is a SequenceId reference plus a half-open 960-PPQ interval. It does not copy notes. Schema 5 (and 1/2/3/4 after their existing migrations) loads with an empty Piano Roll clip vector. Opening a legacy file does not rewrite disk; an explicit save writes schema 6.

There is no automatic sequence looping inside a clip. Clip end hard-gates pitched notes (`globalOff = min(note end, clip end)`). Pattern clip tails still continue. Global on/off samples use `sampleForMusicalTick` on absolute ticks, never clip-local rounded samples. Pattern Swing does not move Piano Roll notes.

Prepared clips are not pre-expanded. Unique referenced sequences compile once into `PreparedPianoRollArrangement`. The callback reads only the published arrangement. Live add/move/resize/remove publish a new snapshot without seek reconstruction. Transport discontinuities still reconstruct overlapping gated notes.

A sequence referenced by any playlist Piano Roll clip cannot be deleted until those clips are removed. Duplicate sequence still copies sequence content only; it does not duplicate playlist clips. Pattern mode and Piano Roll mode ignore playlist Piano Roll clips. Song mode plays Pattern clips, Piano Roll clips, and existing audio clips together.

## ADR-024: Schema 7 mixer foundation

Newly saved projects write schemaVersion 7. `ProjectDocument` owns one Master bus and an ordered vector of regular `MixerChannel`s (stable EntityId, name, milli-dB volume, milli-pan, mute, solo). Sources persist `mixerChannelId` to a regular insert. Master is not a route target. Schema 6 (and 1–5 after existing migrations) loads Master + `Insert 1` and routes every legacy source to that insert. Opening a legacy file does not rewrite disk; an explicit save writes schema 7.

Volume is milli-dB `[-60000, +12000]` with `0` = exact linear 1.0, compiled with `10^(dB/20)` outside the callback. `-60 dB` is finite, not `-inf`. Pan is stereo balance `[-1000, +1000]` matching clip pan so center remains L=1 R=1. Mute/solo are channel gates; mute wins. If any insert is soloed, only unmuted soloed inserts contribute.

``PreparedMixer` carries precomputed gains, pan coefficients, and enabled flags. `MixerEngine` accumulates sources into preallocated per-channel scratch (64×512 frames, chunked) then applies insert processing and Master. Realtime and offline share that path. Live fader/pan/mute/solo apply to already-running signal at the snapshot boundary. Sampler/pitched voices capture mixer index at start; audio clips reroute at the snapshot boundary.

Insert FX chains are specified in ADR-025.

## ADR-025: Schema 8 insert FX chains

Newly saved projects write schemaVersion 8. Each regular `MixerChannel` and Master owns an ordered `fxSlots` vector of `MixerFxSlot` (`id`, `MixerFxType`, bypass, integer parameters). Slot IDs are unique among mixer FX slots in the project. Each chain is bounded to 8 slots. Schema 7 (and 1–6 after existing migrations) loads empty FX chains. Opening a legacy file does not rewrite disk; an explicit save writes schema 8.

Phase 5B supports exactly two built-in types: Utility Gain (`gainMilliDb` −24..+24 dB) and Hard Clip (`thresholdMilli` 10..1000). Both are stateless. Prepared linear gain / threshold are compiled outside the callback. Channel FX run after source accumulation and before pan/fader/mute/solo. Master FX run after the summed bus and before Master volume/mute. Realtime and offline share `MixerEngine` in-place processing on existing scratch buffers.

VST3 hosting is not implemented.

## ADR-026: Session Browser and sample drag/drop

Phase 5C does not bump schema. Browser folder, search, selection, width, and collapse are editor state only. Project Assets is a view of `ProjectDocument` assets. Filesystem drops import through `decodeWavFile` then `addAsset`; existing assets are referenced by EntityId. Channel Rack drop appends a PatternChannel with default mixer routing. Arrangement drop creates a normal audio clip on the existing tick timeline. There is no Browser audio callback path.

Sample audition and VST3 hosting are not implemented.

## ADR-027: Session project history snapshots

Phase 5D does not bump schema. `ProjectHistory` stores compact `ProjectContents` before/after snapshots (limit 256), not PCM or engine buffers. One user intention is one transaction. Pointer drags commit on mouse-up. Dirty state is the current history token versus the last successful Save. Open/new clears the stacks. Undo/redo restores through `replaceValidated` and republishes with `setProject`. The audio callback never reads history. Keyboard routing is a JUCE-free `resolveShortcut` helper; text-field focus suppresses Space, Delete, and project Undo.

## ADR-028: MIDI file import into persistent Piano Roll notes

Phase 5E does not bump schema. JUCE `MidiFile` parses Standard MIDI Files with positive PPQ time division. File ticks convert independently to internal 960 PPQ with round-half-up. One note-bearing MIDI track becomes one `PianoRollSequence`; empty tracks are omitted; channels in a track are flattened. SMPTE timing, tempo maps, CC, sustain, and live devices are out of scope for 5E. Import is a control-thread preflight then one history transaction. The original `.mid` file is not a runtime dependency and is not serialized.

## ADR-029: Session-only live MIDI input

Phase 5F does not bump schema. Exactly one MIDI input device may be open. JUCE `MidiInput` identifiers are authoritative; names are labels. The MIDI callback pushes POD `LiveMidiEvent`s into a 1024-slot SPSC. The audio thread consumes them at the next mix boundary (not sample-accurate hardware timestamps). Live notes use `PreparedLiveMidiInstrument` from the selected Piano Roll sequence. Overflow and device change request a live-MIDI-only panic. Incoming notes, device selection, and Panic never enter `ProjectHistory` or `project.json`. `OfflineRenderer` uses a fresh sampler and ignores the live queue. Recording, output, CC, sustain, pitch bend, and MPE remain out of scope.

## ADR-030: Schema 9 VST3 insert hosting

Newly saved projects write schemaVersion 9. Mixer FX slots may be `externalPlugin` with a VST3 descriptor and Base64 state (max 16 MiB). Schema 8 loads with built-in FX only. Opening a legacy file does not rewrite disk. Hosted instances are runtime objects handed through a bounded SPSC mailbox; destruction is never on the audio callback. Offline render uses isolated instances. VST3 instruments, MIDI into plugins, PDC, and sandboxing are out of scope.
