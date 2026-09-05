# Phase 5H validation

Baseline: `b41993357b5baa8874585fc22458480de820de2c` on `agent/phase5g-vst3-insert-hosting`, verified clean before branch creation. Work branch: `agent/phase5h-vst3-instrument-hosting`. No fetch, pull, rebase, push, PR, merge, dependency download, or Phase 5I work was performed.

## Executed validation

| Check | Result |
| --- | --- |
| `cmake --preset vs2022-debug` | PASS |
| `cmake --build --preset vs2022-debug --target essekstudio_tests essekstudio_app` | PASS |
| `ctest --test-dir build/vs2022-debug -C Debug --output-on-failure` | PASS: 427/427, 111.27 seconds |
| `cmake --preset vs2022-release` | PASS |
| `cmake --build --preset vs2022-release --target essekstudio_tests essekstudio_app` | PASS |
| `ctest --test-dir build/vs2022-release -C Release --output-on-failure` | PASS: 427/427, 41.31 seconds |
| `git diff --check` | PASS |

Baseline test count: 394. Added 33 focused test cases in `tests/HostedInstrumentTests.cpp`. Existing serializer output assertions now require schema 10; malformed legacy schema fixtures and behavioral assertions were retained. No existing tests were removed or weakened.

An exploratory parallel CTest run exposed collisions between existing WAV fixtures using shared temporary-name stems. Final acceptance runs were sequential. The editor reopen test initially identified missing JUCE `editorBeingDeleted` notification; the shared editor deleter now provides it. The final suites include capture-resume, editor, and stale-snapshot fixes. The final application-only refresh adjustment updates the instrument label after recovery; both app targets were rebuilt afterward, with the tested engine/test sources unchanged.

Local logs are under `build/phase5h-debug-build.log`, `build/phase5h-debug-tests.log`, `build/phase5h-release-config.log`, `build/phase5h-release-build.log`, and `build/phase5h-release-tests.log` (ignored build outputs).

## Coverage against requested matrix

| Requirement | Executed evidence |
| --- | --- |
| A: role classification | JUCE description classification; role participates in identity; effect assignment rejected |
| B-C: persistence and migration | schema 10 round trip; deterministic schema 9 migration without adding instruments |
| D-E: state and missing round trips | descriptor/ID/state/bypass/missing/routing; real disk save/load/runtime reconstruction |
| F: runtime creation | one creation across repeated compile; exact state restored after replacement |
| G-J: note timing | exact note-on/off offsets, multiple events, equal-time off-before-on, block boundaries; actual JUCE MidiBuffer observer |
| K: reset | stop, return/discontinuity, explicit reset, live panic, capture suspension covering a note-off |
| L: deterministic audio | pitch/velocity-dependent fake signal; exact sample values |
| M-O: mixer | insert processing/master gain, mute, solo, channel reassignment, bypass |
| P-Q: offline/equivalence | device-independent offline instrument render equals shared live mixer at 37- and 512-frame blocks |
| R: project replacement | control-thread destruction/recreation; removed source retirement; old snapshot rejected at reused runtime index |
| S: editor lifecycle | JUCE-backed fake editor close/reopen with retained held audio; one processor destruction after editor cleanup |
| T: unavailable plugin | silence with retained metadata/state; recovery; failed restoration remains silent |
| U: effect hosting regression | all prior hosted-effect tests plus instrument and hosted-gain insert in one runtime |
| Additional bounds | duplicate IDs, malformed role/state, fresh identity on duplication, bounded timeline rejection, 300-instance command/retirement stress |

## Manual VST3 instrument smoke

No installed plugin was used. The three standard locations checked were absent: `C:\Program Files\Common Files\VST3`, `C:\Program Files (x86)\Common Files\VST3`, and `%LOCALAPPDATA%\Programs\Common\VST3`. The EssekStudio catalog in `%APPDATA%\essekstudio` was also absent. This does not enumerate arbitrary custom installation folders. Nothing was downloaded or installed.

| Check | Result |
| --- | --- |
| Discover/load instrument | BLOCKED |
| Assign to source/track | BLOCKED |
| Create/play notes with installed VST3 | BLOCKED |
| Confirm audible device output | BLOCKED |
| Open/close installed plugin editor | BLOCKED |
| Save real-plugin project | BLOCKED |
| Reopen real-plugin project | BLOCKED |
| Verify real-plugin state restoration | BLOCKED |
| Export/offline render real plugin | BLOCKED |
| Stop/restart real plugin without crash | BLOCKED |

Automated fakes validate host behavior, not third-party compatibility or audible device output. Manual DPI/layout checks were not executed.

## Limits retained within Phase 5H

One stereo output per instrument, routed by its existing Piano Roll sequence. Existing step-sequencer sample channels retain drum semantics. Seeking into a held note resets to silence until the next note-on. Export tails are not extended beyond the requested range. Prepared instrument timelines are limited to 65536 note occurrences per instrument; overflow fails compilation before publication. No PDC, sandboxing, automation, multi-output routing, external MIDI additions, or subsequent phase work.

See `PLUGIN_HOSTING.md`, `PROJECT_FORMAT.md`, and `REALTIME_RULES.md` for persistence, ownership, buffer bounds, callback audit, and device-change behavior.
