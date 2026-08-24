# Real-time rules

The audio callback must not access files, parse project data, scan plug-ins, show dialogs, perform network work, wait for UI/worker work, use blocking mutexes, or allocate memory in normal rendering.

UI-to-engine changes use bounded lock-free command queues and atomics for small state. Structural changes compile away from the callback and publish immutable prepared snapshots atomically at safe boundaries. Audio buffers, event storage, meters, and plug-in processing capacity are prepared before playback.

Every future audio change must document its callback allocations, locking behavior, worst-case work, and device-change behavior. A code review fails if a callback reaches filesystem/UI/project parsing paths or introduces a blocking primitive.

The Phase 1 oscillator reads only atomics for enabled/level state, keeps phase on the audio thread, writes output into callback-supplied buffers, and publishes peak values through atomics. It performs no UI, file, settings, or string work in the callback.
