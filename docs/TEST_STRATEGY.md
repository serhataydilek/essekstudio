# Test strategy

Automated tests do not require an active audio device: musical/sample time conversion, tempo maps, MIDI scheduling, clip/loop boundaries, serialization/migrations, undo/redo, route validation, plug-in cache, deterministic DSP, offline output, silence/clipping, and bounded performance benchmarks.

Manual smoke tests cover device start/reconfigure, sample/MIDI playback, scanning/editor use, recording, export, reopen, large latency, missing assets, missing plug-ins, and Windows DPI scaling.

Phase 0 uses Catch2 and CTest with a core identity smoke test. Phase 1 adds deterministic tests for the test-tone renderer, transport clock, device-state mapping, and preference XML load/save, plus a manual device/transport/restart acceptance run. Phase 2A adds generated-WAV fixture tests for import, clip placement, source ranges, channel mapping, sample-rate conversion, snapshot compile/mailbox reclamation, and a bounded clip-mix performance check. Phase 2B adds project JSON round-trip, validation, Windows temp+replace save, missing-media reopen, mailbox seqlock stress, and save/destroy/load/prepare/compile mix equivalence. Hardware is not required for the automated suite. Each future phase adds focused deterministic tests and a written manual acceptance run before proceeding.
