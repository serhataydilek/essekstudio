# Product workplan

Written 2026-12-22 against commit `3b9b2ba`. This plan covers the way from the current engineering build to a DAW other people can install, trust and finish a song in. It is free, open source, and meant for every kind of music maker.

## Where the project stands

**The engine is the strong part.** Sample-accurate playback, one shared path for live and exported audio, atomic saves, versioned project files with migrations, undo, VST3 effects and instruments, and MIDI recording all exist and are well tested.

**The product around it is missing.** Today a user can lose their work without warning, can't comfortably arrange anything longer than about 12 seconds, and is running plugin support that has never been tried with a real plugin.

### What was checked

| Check | Result |
| --- | --- |
| Test suite, trial Linux build | 473 of 474 pass. The one failure relies on a file name only Windows forbids. |
| Windows build | Not run here. Last recorded run (`PHASE5H_VALIDATION.md`): 427 of 427, before MIDI recording was added. |
| App start and main screen | Runs. Seen without an audio device, so nothing was judged by ear. |
| Real VST3 plugins | Never tested, by this review or before (every manual check in `PHASE5H_VALIDATION.md` is BLOCKED). |

This table describes commit `3b9b2ba`. The Linux build needed small source changes, which became permanent in Stage 0. The failing test now passes.

## Problems found

Ordered by how much they hurt a user.

| # | Problem | Evidence |
| --- | --- | --- |
| P1 | **Closing the window discards unsaved work with no question.** Opening another project does too. There is no autosave and no New Project. | `Main.cpp` `systemRequestedQuit`; `AudioFoundationComponent::openProject` |
| P2 | **Edits freeze the app as projects grow.** Every edit, including every tick of a fader drag, copies or resamples all audio used in the project, on the UI thread. Measured: 129 ms per edit with 16 ten-second samples; 1,553 ms with 8 three-minute files (44.1 kHz files, 48 kHz device, timed on a cloud Linux machine). | `SnapshotCompiler.cpp` `ensureBuffer`; `MixerComponent.cpp` `applyVolume` |
| P3 | **Any edit during playback cuts off held synth notes.** Confirmed with a test: level drops from 0.48 to 0 and stays there until the next note. | `MixerEngine.cpp`, `instrumentGeneration != snapshot.generation` |
| P4 | **Audio clips are almost uneditable.** Only the first clip in a project can be changed, through typed numbers. None can be selected, dragged or deleted (undo aside). There is one audio lane. | `applyClipEdits` uses `firstClip()`; nothing in the app calls `removeClip` |
| P5 | **The arrangement does not scroll or zoom.** It is fixed at 80 pixels per second, so the default window shows about 12 seconds. Pattern and Piano Roll clips are placed by typing numbers. The Piano Roll shows 16 bars. | `PlaylistComponent.cpp`, `PianoRollComponent.cpp` |
| P6 | **The main screen is a diagnostics page.** The window opens 1520 px tall, more than a 1080p screen, and the first 870 px are status text and forms. | `AudioFoundationComponent::resized` |
| P7 | **A bad plugin takes the whole app down,** both while scanning and while playing. | ADR-005, `PluginCatalog::scanOnThread` |
| P8 | **Projects break when moved.** Samples outside the project folder are referenced by absolute path and never copied in. There is no way to relocate a missing file. | `PROJECT_FORMAT.md`, `storedAssetPath` |
| P9 | **Mixes drift out of time with latency-adding plugins,** and exports cut off reverb and delay tails. | No delay compensation; tails documented as not extended |
| P10 | **Saving during playback interrupts hosted plugins,** which are suspended while their state is read. Autosave must not inherit this. | `PluginRuntimeHost::captureAll` |
| P11 | **Undo may use a lot of memory.** Each of up to 256 steps stores two full project copies, including plugin state of up to 16 MiB per plugin. Not measured. | `ProjectHistory.h` `Transaction` |
| P12 | **Garbled text** wherever the interface uses a long dash, such as "No source — live MIDI silent". | Raw non-ASCII literals in four places. Fixed in Stage 0. |

Repository problems: no licence file, no automated builds, and the README still says Phase 5G and schema 9 with instruments "not started" (the code is at schema 10 with instruments and MIDI recording). MIDI recording arrived in a commit named "Initial commit" with no validation record.

## Decisions

Made by the project owner on 2026-12-22:

| Decision | Choice | What follows |
| --- | --- | --- |
| Audience | **All kinds of users** | Audio recording is part of 1.0. So are accessibility and translations. |
| Source and price | **Open source, free for everyone** | No payments, licence keys or paid tiers to build. |

Still open:

| Decision | Recommendation | Why |
| --- | --- | --- |
| Which open source licence? | **AGPLv3** | JUCE is free to use in open source projects under AGPLv3, so this needs no paid licence or revenue limit. Anyone can use, change and share the app, but shared versions must stay open. Until a licence file exists, nobody has clear permission to use or contribute to the public code. |
| Name? | **Search trademarks and domains before the first public release.** | Renaming later also means changing the project file extension. |

### All users, but not all at once

Serving everyone is the destination. Building for everyone in parallel would leave every group with half a tool. Each stage below makes the app complete for one more group:

| Group | Needs | Complete after |
| --- | --- | --- |
| Beat makers and electronic producers | Patterns, piano roll, samples, plugins | Stages 2 and 3 |
| Singers, songwriters, podcasters | Recording a microphone, editing takes | Stage 4 |
| Beginners without plugins | Built-in effects and sounds, tutorials | Stage 5 |
| Bands | Recording several inputs at once | Stage 4 for the basics, more after 1.0 |
| Mac and Linux users | Their own builds | After 1.0 |

## The plan

Sizes compare stages with each other (S, M, L, XL); they are not dates. Each stage ends only when its exit test passes on Windows.

### Stage 0: Solid ground (S)

1. Add GitHub Actions on Windows: build Debug and Release and run all tests on every push. Protect `main`.
2. Add the AGPLv3 licence file and third-party notices.
3. Update README, `ROADMAP.md` and `PRODUCT_SCOPE.md` to the real state and the new goal (the scope still says "personal" and rules out Linux and macOS). Write the missing MIDI recording validation.
4. **Try 5 free VST3 plugins by hand** (2 synths, 3 effects): scan, play, open the editor, save, reopen, export. This is the cheapest way to find out whether plugin support works, and it can reorder Stage 3.
5. Fix the garbled text (P12).
6. Prepare for contributors: `CONTRIBUTING.md`, issue and pull request templates, a code of conduct, and a few issues marked "good first issue".
7. Add a Linux build to CI. The trial build needed only small fixes, and catching portability problems now makes later Linux and Mac versions much cheaper.

**Exit test:** a stranger can clone, build and pass the tests by following the README, and the plugin results are written down.

### Stage 1: Never lose work (M)

1. Ask Save / Don't save / Cancel on close and on open. Add New Project, Save As and recent projects (P1).
2. Autosave to a separate recovery file, offered after a crash. Reuse the last known plugin state while playing and refresh it only when stopped (P10).
3. Keep the last few saved versions.
4. Copy imported samples into the project folder. Add "Collect files" for old projects and "Locate" for missing ones (P8).
5. Write a log file and a crash dump on the user's machine.

**Exit test:** kill the app at random moments 20 times and lose no more than one autosave interval. A project moved to another PC opens complete.

**Status:** built. Both exit tests pass on Linux with a virtual display. They still have to pass on Windows; use [WORK_SAFETY_TEST_CHECKLIST.md](WORK_SAFETY_TEST_CHECKLIST.md). There is no separate "Collect files" command, because every save collects them.

### Stage 2: An arrangement people can use (XL)

The biggest stage and the one that turns this into a product. Do item 1 first; the rest is unpleasant without it.

1. Cache prepared audio by asset and sample rate, so edits share buffers instead of rebuilding them (P2). Send fader and pan moves as small parameter changes instead of full recompiles. Stop resetting held notes on unrelated edits (P3).
2. Rebuild the main screen: transport on top, browser left, arrangement in the centre, channel rack and mixer below. Move diagnostics into a settings window (P6).
3. One timeline with multiple tracks, bars and beats, scroll, zoom and snap (P5). Allow time signatures other than 4/4, which is fixed today.
4. Clips of all three kinds: select, drag, trim, split, duplicate, delete, copy and paste (P4).
5. Piano Roll: multi-select, copy and paste, quantize, zoom, more than 16 bars, velocity lane, hear a note when placing it.
6. Loop region, metronome and count-in. Click the ruler to move the playhead.
7. Level meters on every mixer channel.
8. Preview samples in the browser before importing.
9. Build accessibility in while the screen is new: full keyboard control, screen reader labels, readable contrast, display scaling. Keep all interface text in one place so it can be translated, starting with English and Turkish.
10. Break up `AudioFoundationComponent.cpp` (about 2,000 lines) as part of item 2, not as a separate project.

**Exit test:** someone who has never seen the app makes a 2-minute beat from samples and one synth without help. Edits stay under 16 ms in a project with 50 samples.

### Stage 3: Plugins you can trust (L)

1. Scan in a separate process with a timeout. A crashing plugin is skipped and listed (P7).
2. Delay compensation across channels and Master. Export keeps going until tails fade (P9).
3. Test about 20 popular plugins and publish the results.
4. Share plugin state between undo steps instead of copying it (P11).
5. Before loading a project after a crash, offer to open it with plugins off.
6. Running each plugin in its own process stays out of 1.0. Autosave and safe mode cover most of the harm at far lower cost.

**Exit test:** the 20 plugins scan, play, save, reopen and export correctly, and a deliberately crashing test plugin cannot stop a scan.

### Stage 4: Record and edit audio (L)

New in this plan because the app is for everyone. The engine currently opens no audio inputs at all.

1. Choose an input per track, arm it, see its level and hear yourself.
2. Record straight to disk, so a crash keeps the take.
3. Play long files from disk. Today every file is loaded into memory and capped at 8 minutes at 48 kHz.
4. Line recordings up with the beat by measuring and correcting the device delay.
5. Add ASIO for low latency. Its SDK is available under GPLv3, which can be combined with an AGPLv3 app.
6. Fades, crossfades and take lanes for choosing the best parts.
7. Record several inputs at once.

**Exit test:** record a singer over a backing track, fix one bad line with a second take, and export the result in time.

### Stage 5: Enough sound to finish a track (L)

1. Built-in EQ, compressor, reverb, delay and limiter. Today there are only gain and hard clip.
2. Sampler: attack/release envelope, start and end points, filter, choke groups.
3. Automation for volume, pan and plugin parameters.
4. Send channels for shared reverb and delay.
5. Import MP3, FLAC and AIFF. Export 16-bit, float and stems.
6. A small starter kit of samples and 2 or 3 demo projects, with written rights for every sound. Use sounds that can be shared freely, such as CC0.

**Exit test:** a complete, release-quality track made with no third-party plugins.

### Stage 6: Ready to hand out (M)

1. Installer and uninstaller, file association for projects, app icon and version number.
2. **Code signing.** Unsigned installers trigger Windows warnings. Apply to SignPath Foundation, which signs open source projects for free. It requires a fully automated build and a published signing policy, and it appears as the publisher. The fallback is a paid certificate, because Microsoft's own service accepts individual developers only in the USA and Canada.
3. Publish every release on GitHub with source code, installer and checksums.
4. Update notification. Crash reports and usage data only if the user opts in.
5. Website with download, short manual, first-run tour, and privacy policy. In English and Turkish first.
6. A community space for help, and a bug template that attaches the log.
7. Optional donations, such as GitHub Sponsors, to cover costs.

**Exit test:** install, update and uninstall cleanly on a fresh Windows 11 machine.

### Stage 7: Beta, then 1.0 (M)

1. Open beta. Recruit people from each group: beat makers, singers, podcasters and complete beginners. Watch at least 2 from each work, live or on video.
2. Fix what stops them from finishing songs before adding anything new.
3. Release 1.0.

**Ready for 1.0 when:** at least 10 people outside the project, from at least three of the groups, have finished something they wanted to share, no known bug loses data, and crash-free sessions are above 99% among users who share reports.

## Fastest route to real feedback

Don't wait for Stage 6. After **Stages 0, 1 and 2**, publish an early test version on GitHub and give it to 3 to 5 beat makers you know, since they are the first group it can serve. If they don't come back to it on their own, find out why before starting Stage 3. Do the same with singers after Stage 4.

## Not in 1.0

Time stretching, pitch correction, tempo changes within a song, finished macOS and Linux versions, CLAP, video, notation, cloud sync, collaboration, mobile and AI features. Linux is the first candidate after 1.0, because the app already starts there.

## First ten tasks

1. Add the AGPLv3 licence.
2. CI for build and tests on Windows, then Linux.
3. Hand test with 5 real plugins.
4. Save prompt on close and open.
5. Fix the garbled text.
6. Prepared-audio cache (P2).
7. Stop edits from cutting held notes (P3).
8. New Project, Save As, recent projects.
9. Autosave and recovery.
10. Sketch the new main screen before writing any of it.

## Sources

Licensing and signing terms were looked up on 2026-12-22 through search results, not legal review.

- JUCE licensing: `third_party/JUCE/LICENSE.md` (AGPLv3 or commercial)
- ASIO and VST3 licences: <https://www.soundonsound.com/news/steinberg-adopt-mit-license-vst3>, <https://librearts.org/2025/11/steinberg-relicenses-vst3-and-asio/>. VST3 is MIT-licensed in the bundled SDK, so it needs no separate agreement.
- GPLv3 and AGPLv3 together: <https://lwn.net/Articles/833404>
- SignPath Foundation terms: <https://signpath.org/terms>
- Artifact Signing eligibility: <https://learn.microsoft.com/en-us/azure/artifact-signing/quickstart>
