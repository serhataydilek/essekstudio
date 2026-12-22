# Plugin test checklist

Plugin support has only been tested with stand-in plugins written for the automated tests. This checklist finds out how it behaves with real ones.

**Before you start:** a bad plugin can close the app without warning. Don't test with work you want to keep. Use headphones or speakers at low volume.

## Suggested plugins

Any VST3 plugins will do. These are free, and cover two instruments and three effects:

| Plugin | Kind |
| --- | --- |
| Surge XT | Instrument |
| Vital (free version) | Instrument |
| Dragonfly Reverb | Effect |
| TDR Nova | Effect |
| Valhalla Supermassive | Effect |

Download each from its maker's own site, and choose the VST3 version if the installer asks.

## Steps

Test one plugin at a time and write down the first step that fails.

1. **Scan.** Start the app and scan for VST3 plugins in the browser panel. The plugin appears in the list.
2. **Load.** For an instrument, choose it as the source of a Piano Roll sequence. For an effect, add it to a mixer channel that has sound playing through it.
3. **Listen.** Press Play. The instrument plays the notes, or the effect changes the sound.
4. **Open its window.** Change a setting you can clearly hear. Close the window and open it again. The setting is still there.
5. **Edit while playing.** Move a mixer fader during a long instrument note. The note is known to stop early (problem P3 in the workplan). Report anything worse, such as a crash or a stuck note.
6. **Save and reopen.** Save the project, close the app, start it and open the project. The setting from step 4 is still there.
7. **Export.** Export a WAV and play it in another player. It matches what you heard. The end of a reverb or delay is known to be cut off (problem P9).
8. **Remove.** Remove the plugin while its window is open. The app keeps running.

## Results

| Date | Build | Plugin and version | Result | First failing step, notes |
| --- | --- | --- | --- | --- |
| | | | | |

Add rows here, or use the "Plugin test result" form on GitHub.
