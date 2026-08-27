# Real-time rules

The audio callback must not access files, parse project data, scan plug-ins, show dialogs, perform network work, wait for UI/worker work, use blocking mutexes, or allocate memory in normal rendering.

UI-to-engine changes use bounded lock-free command queues and atomics for small state. Structural changes compile away from the callback and publish immutable prepared snapshots atomically at safe boundaries. Audio buffers, event storage, meters, and plug-in processing capacity are prepared before playback.

Every future audio change must document its callback allocations, locking behavior, worst-case work, and device-change behavior. A code review fails if a callback reaches filesystem/UI/project parsing paths or introduces a blocking primitive.

The Phase 3A callback path is unchanged in structure for Phase 4A:

JUCE device callback → `AudioEngine::audioDeviceIOCallbackWithContext` → `TransportClock::applyPendingCommands` → `SnapshotMailbox::loadForAudio` → `mixPreparedClips` → `SamplerEngine::mix` → `TransportClock::advance` → `TestToneRenderer::mix` → atomic peak store.

That path consumes a bounded SPSC command queue (lock-free `uint32_t` slots on Windows x64/MSVC), advances an `int64` sample position only while playing, mixes prepared clip samples by pointer arithmetic into already-cleared output, applying precomputed left/right gains and walking contiguous loop spans, mixes one-shot sampler voices from a 32-slot preallocated pool (each voice captures a scalar gain at start), a 16-slot live trigger queue, an immutable one-cycle `PreparedPattern`, and an immutable `PreparedArrangement` (bounded clip descriptors, unique compiled Patterns, no repetition pre-expansion), additively mixes the diagnostic tone from atomics, and publishes peak through an atomic.

It performs no UI, file, settings, string, XML, JSON, WAV decode, waveform generation, WAV write, snapshot destruction, `shared_ptr` release, mutex, map insertion, heap allocation, or per-sample dB conversion. `loadForAudio` only loads atomics, retries if the epoch pair disagrees, and stores an epoch. Loop wraps use integer modulo of an absolute timeline offset, not accumulated rounded durations. Clip descriptors, sampler descriptors, and PCM buffers are already in the published snapshot. Unused output channels are cleared every block. Sampler voice stealing is oldest-`startSample`, then lowest index. Live sampler overflow drops the oldest queued trigger.

`TransportClock::setSampleRate` runs from `audioDeviceAboutToStart`, not from the IO callback. Device-rate changes `triggerAsyncUpdate()` so recompile/resample happens on the message thread. Device preference I/O, project JSON save/load, WAV decode, snapshot compile, mailbox reclaim, and offline WAV export stay off the audio thread. `OfflineRenderer` may allocate and write files because it is explicitly non-realtime and uses its own snapshot.

Message-thread status reads use `peekPublished()` so they cannot claim the audio epoch and accidentally allow reclamation of a snapshot the callback still holds.

Pattern / channel-rack / tempo / velocity / swing / Pattern-selection / playlist / PlaybackMode edits run only on the message thread and publish a new immutable snapshot. The callback reads `preparedPattern` and `arrangement` only. It does not parse JSON, walk the Pattern collection, inspect `selectedPatternId`, read mutable `Pattern` or `patternClips`, add locks for rack/playlist state, or enqueue step events on the live sampler queue. Sampler voice gain is already in the bounded voice struct. Live Pattern selection, arrangement edits, and Pattern/Song mode changes are snapshot generation changes without seek: already-started voices continue; future triggers come from the new snapshot for `[blockStart, blockEnd)`. Past events from the newly published arrangement or mode are not reconstructed. Transport discontinuities still reset and reconstruct overlapping tails.

Phase 4A Piano Roll notes are not on the snapshot. The callback does not traverse notes, queue note-ons, convert musical ticks to samples, or take locks for Piano Roll state.
