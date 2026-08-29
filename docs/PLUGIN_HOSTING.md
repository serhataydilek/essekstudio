# Plug-in hosting (Phase 5G)

Phase 5G hosts **VST3 audio effects** in the existing Mixer insert FX chain (regular inserts and Master). Built-in Utility Gain and Hard Clip keep their lightweight DSP path. There is one ordered chain per strip; VST3 slots occupy the same 8-slot limit.

EssekStudio is a **host**. It does not build plugins. Hosting uses JUCE 8.0.15 (`juce_audio_processors`): `AudioPluginFormatManager`, `VST3PluginFormat`, `KnownPluginList`, `PluginDirectoryScanner`, `AudioPluginInstance`, `PluginDescription`. Build defines `JUCE_PLUGINHOST_VST3=1`; AU/CLAP/LV2/VST2 host flags stay off.

This phase does **not** implement VST3 instruments/synths, MIDI into VST3, AU, CLAP, LV2, sends, sidechain, automation, parameter mapping, plugin delay compensation, sandboxing/out-of-process hosting, 32-bit bridging, a plugin preset browser, recording, or schema 10.

## Discovery (session / preferences, not project state)

`PluginCatalog` is application state. It is **not** stored in `project.json`.

- Format: VST3 only (`formatManager.addFormat(VST3PluginFormat)`).
- Scan locations: JUCE `VST3PluginFormat::getDefaultLocationsToSearch()` plus optional user folders. Browser audio directories are not scanned as plugin paths.
- Threading: `scanAsync()` runs `PluginDirectoryScanner` on a background thread. Scanning never runs in the audio callback.
- Filtering: insert chooser lists VST3 entries with `!isInstrument`. Unsupported bus layouts are rejected at instantiate. Instruments do not appear as usable Mixer insert effects.
- Failures: unloadable files are recorded via JUCE’s dead-man’s pedal (`%APPDATA%/essekstudio/plugin-scan-failures.txt`) and are not added as usable effects. A broken plugin must not corrupt the catalog of good types.
- Persistence: `KnownPluginList` XML at `%APPDATA%/essekstudio/plugin-catalog.xml` so a full rescan is not required every launch. Project files store only the instances used by that project.
- Crash isolation: **not implemented**. Third-party plugin code runs **in-process** and may crash or hang EssekStudio.

## Persistent slot data (schema 9)

`MixerFxType::ExternalPlugin` (`"externalPlugin"`) extends `MixerFxSlot`:

- stable slot `EntityId`
- host bypass
- `MixerFxPluginDescriptor`: format (`VST3`), name, manufacturer, uniqueId, fileOrIdentifier, identifierString, version, descriptiveName
- opaque `pluginState` bytes, JSON-encoded as Base64, maximum **16 MiB** decoded per slot (`maxPluginStateBytes`)

Match policy (never name-only): format + uniqueId, then `identifierString` if both non-empty, else `fileOrIdentifier`.

Missing availability is **runtime**, not malformed JSON. A schema-9 project with an unavailable plugin still loads; the slot, descriptor, blob, bypass, and order are kept. Processing is dry identity until exact-descriptor recovery.

## Runtime ownership

`AudioPluginInstance` is **not** immutable snapshot data. `HostedProcessor` / `PluginRuntimeHost` own mutable instances.

1. Control thread instantiates and `prepareToPlay`s (sample rate from the device/render; max block `maxMixerScratchFrames` = 512).
2. A bounded SPSC command queue (256) publishes activate/deactivate/suspend/resume. Audio `applyPending()` at block start swaps raw pointers.
3. Audio may `processBlock` the active instance. Host bypass **skips** `processBlock` (plugin state freezes). Missing slots skip processing (dry).
4. Retired raw pointers go to a bounded retire queue (256). Control `drainRetired()` destroys `unique_ptr`s. Destructors never run on the audio callback.
5. State capture: control requests suspend; audio stops calling the plugin at the next mix boundary; control calls `getStateInformation`; then resume. The audio thread never blocks on Save and never serializes state.

Device rate changes `reprepareAll` under the same suspend handshake. `prepareToPlay` is never concurrent with `processBlock` from the host.

Stereo Mixer only. Insert VST3 effects receive an **empty MIDI buffer**. A minimal `AudioPlayHead` exposes playing/stopped, sample position, project BPM, 4/4, and PPQ `sample * milliBpm / (sampleRate * 60000)`. Realtime and offline use the same formula. Latency is read and shown; **there is no PDC**. Plugin tails are not extended past project end on export.

Host processBlock routing wraps existing Mixer stereo scratch (`juce::AudioBuffer` referring to those pointers). EssekStudio performs **no intentional realtime allocation** around `processBlock`. Third-party plugins may still allocate or miss deadlines.

## Offline / WAV

Offline render and WAV export create an **isolated** `PluginRuntimeHost` from the current descriptor/state. They never share a mutable instance with the realtime graph.

## UI / Undo / dirty

FX rack Add includes **VST3 Plugins…** (chooser: name, manufacturer, search, Scan, extra folder). Slots show name, `[VST3]` or `[Missing]`, optional latency samples, bypass, Open / Recover, move, remove. No custom editor is not a rejection (`No UI`). Closing the editor does not remove the slot. Removing a slot closes its editor first.

Add / remove / bypass / reorder are `ProjectHistory` transactions. Native editor knobs are **not** per-parameter undo. Opening the editor and `AudioProcessorListener` parameter/change callbacks mark the project dirty (listener sets an atomic; the UI timer consumes it). Explicit Save captures **current** runtime state. Capture failure does not `markSaved`.

Browser **Plugins** lists compatible scanned effects (not `.vst3` mixed into WAV/MIDI files). Scan / extra folder live there as well.

## Next boundary

VST3 **effect** hosting + live MIDI + Piano Roll → later VST3 **instrument** hosting. Do not treat this phase as instrument support.
