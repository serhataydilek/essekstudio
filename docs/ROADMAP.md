# Roadmap

`PRODUCT_WORKPLAN.md` is the current plan. Its stages replace the unfinished phases of the original roadmap.

| Stage | Goal |
| --- | --- |
| 0 | Solid ground: automated builds, licence, first real plugin test |
| 1 | Never lose work |
| 2 | An arrangement people can use |
| 3 | Plugins you can trust |
| 4 | Record and edit audio |
| 5 | Enough sound to finish a track |
| 6 | Ready to hand out |
| 7 | Beta, then 1.0 |

A stage ends only when its exit test passes.

## Finished phases

Design documents and tests refer to these numbers.

| Phase | Delivered |
| --- | --- |
| 0 | Build, tests, planning documents, app window |
| 1 | Audio device handling, test tone, transport, recovery |
| 2A | WAV import and sample-accurate clip playback |
| 2B | Save and open (schema 1) |
| 2C | Clip gain, balance and looping (schema 2) |
| 2D | 24-bit WAV export |
| 3A | One-shot sampler |
| 3B | Channel rack and step patterns |
| 3C | Pattern playback from BPM |
| 3D | Step velocity and swing |
| 3E | Saved patterns (schema 3) |
| 3F | Pattern clips and Song mode (schema 4) |
| 4A | Piano Roll editor |
| 4B | Pitched Piano Roll playback |
| 4C | Saved Piano Roll sequences (schema 5) |
| 4D | Piano Roll clips (schema 6) |
| 5A | Mixer (schema 7) |
| 5B | Insert effects (schema 8) |
| 5C | Browser and sample drag and drop |
| 5D | Undo, redo and shortcuts |
| 5E | MIDI file import |
| 5F | Live MIDI input |
| 5G | VST3 effects (schema 9) |
| 5H | VST3 instruments (schema 10) |
| 5I | MIDI recording into the Piano Roll |

Phases 5G and 5H were tested only with stand-in plugins. `PLUGIN_TEST_CHECKLIST.md` covers the missing test with real ones.
