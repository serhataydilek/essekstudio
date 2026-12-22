# Phase 5I validation: MIDI recording

Phase 5I arrived in commit `3b9b2ba` ("Initial commit") without a validation record. This one was written afterwards, on 2026-12-22, from the code and its tests.

## What was added

- Record notes from the live MIDI input into the selected Piano Roll sequence.
- Arming chooses the target sequence. Recording starts when the transport starts.
- A finished take is one undo step. A loop pass adds notes without replacing earlier ones.
- A take holds up to 16,384 note events. If it overflows, the whole take is discarded and the project is unchanged.
- Recording state is not saved. The project format stays at schema 10.
- Most editing controls are disabled during a take, and saving and exporting ask you to end it first.

The audio thread only opens and closes the recording window. The project changes on the interface thread, after the take has ended (`MidiRecording.h`, `MidiRecording.cpp`).

## Automated tests

`tests/MidiRecordingTests.cpp` covers arming, note pairing, chords, held notes at stop, timing at different tempos and block sizes, looping, overflow, undo, wrong or deleted targets, saving and reopening, and playback of a recorded take.

Result on 2026-12-22: the full suite passes, 474 of 474, in a Linux Release build.

## Known limits

- No metronome or count-in, so playing in time is hard.
- No replace mode and no quantize while recording.
- Notes only: sustain pedal, pitch bend and controllers are not recorded.
- Opening another project during a take discards the take.

## Not yet tested by hand

Each needs a Windows computer with a MIDI keyboard:

- [ ] Recorded notes line up with what was heard, at small and large buffer sizes
- [ ] Unplugging the keyboard during a take leaves no stuck note and does not harm the project
- [ ] Changing the audio device during a take
- [ ] A take of several minutes with a VST3 instrument as the source
