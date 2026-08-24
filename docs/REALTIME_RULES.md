# Real-time rules

The audio callback must not access files, parse project data, scan plug-ins, show dialogs, perform network work, wait for UI/worker work, use blocking mutexes, or allocate memory in normal rendering.

UI-to-engine changes use bounded lock-free command queues and atomics for small state. Structural changes compile away from the callback and publish immutable prepared snapshots atomically at safe boundaries. Audio buffers, event storage, meters, and plug-in processing capacity are prepared before playback.

Every future audio change must document its callback allocations, locking behavior, worst-case work, and device-change behavior. A code review fails if a callback reaches filesystem/UI/project parsing paths or introduces a blocking primitive.

The Phase 1 callback path is:

JUCE device callback → `AudioEngine::audioDeviceIOCallbackWithContext` → `TransportClock::processBlock` → `TestToneRenderer::render` → atomic peak store.

That path consumes a bounded SPSC command queue (lock-free `uint32_t` slots on Windows x64/MSVC), advances an `int64` sample position only while playing, renders the diagnostic tone from atomics, and publishes peak through an atomic. It performs no UI, file, settings, string, XML, or heap work.

`TransportClock::setSampleRate` runs from `audioDeviceAboutToStart`, not from the IO callback. Device preference I/O stays on the message thread.
