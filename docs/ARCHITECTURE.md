# Architecture

`ProjectDocument` is the authoritative persistent model; JUCE UI components never own project state. UI commands mutate the document through undoable commands. A background compiler validates and transforms document snapshots into immutable engine snapshots; the audio callback reads only a prepared snapshot.

Modules are `core` (model, commands, persistence), `engine` (transport, sequencing, rendering), `plugins` (VST3 registry and lifecycle), `app` (JUCE UI), `scanner` (isolated discovery helper), and `tests` (deterministic verification).

Persistent state includes stable-ID tracks, clips, patterns, assets, plug-in slots, automation, routing, and schema version. Runtime state includes device settings, prepared buffers, playhead/voices, active instances, meters, job state, and UI selection.

UI runs on the message thread. Decoding, waveforms, scanning, saving, loading, and graph preparation run on workers. Offline rendering uses a frozen document snapshot and no live device. The audio callback performs only preallocated rendering and atomic/queue operations.

Phase 1 implements `AudioEngine` as the device facade and callback owner. `AudioDeviceManager` remains encapsulated by the engine; UI reads diagnostics and sends tone/transport controls through atomics and a bounded SPSC command queue. `TransportClock` is the authoritative playhead: 64-bit sample position advanced only by audio callback frames. Test tone rendering is independent of transport. Local machine preferences live under the JUCE user-application-data directory as `essekstudio/audio-device.xml`, outside future `.essekstudio` projects.
