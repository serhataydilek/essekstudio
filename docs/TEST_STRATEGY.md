# Test strategy

Automated tests do not require an active audio device: musical/sample time conversion, tempo maps, MIDI scheduling, clip/loop boundaries, serialization/migrations, undo/redo, route validation, plug-in cache, deterministic DSP, offline output, silence/clipping, and bounded performance benchmarks.

Manual smoke tests cover device start/reconfigure, sample/MIDI playback, scanning/editor use, recording, export, reopen, large latency, missing assets, missing plug-ins, and Windows DPI scaling.

Phase 0 uses Catch2 and CTest with a core identity smoke test. Each future phase adds focused deterministic tests and a written manual acceptance run before proceeding.
