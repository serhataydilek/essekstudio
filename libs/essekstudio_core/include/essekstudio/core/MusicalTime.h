#pragma once

#include <cstdint>
#include <string>

namespace essekstudio::core {

// Phase 4 musical time. Distinct from TimelineTime wall-clock ticks
// (28,224,000 per second). These are PPQ musical ticks only.
using MusicalTick = std::int64_t;

inline constexpr MusicalTick ticksPerQuarter = 960;
inline constexpr MusicalTick ticksPerEighth = 480;
inline constexpr MusicalTick ticksPerSixteenth = 240;
inline constexpr MusicalTick ticksPerThirtySecond = 120;
inline constexpr MusicalTick ticksPerSixtyFourth = 60;
inline constexpr MusicalTick ticksPerBarFourFour = ticksPerQuarter * 4;

// 100000 bars of 4/4. Generous for long projects; rejects pathological JSON-scale values.
inline constexpr MusicalTick maxMusicalTick = ticksPerBarFourFour * 100000;
inline constexpr MusicalTick maxNoteEndTick = maxMusicalTick;

inline constexpr int minNotePitch = 0;
inline constexpr int maxNotePitch = 127;
inline constexpr int minNoteVelocity = 1;
inline constexpr int maxNoteVelocity = 127;
inline constexpr int defaultNoteVelocity = 127;
inline constexpr int defaultRootPitch = 60;
inline constexpr MusicalTick defaultNoteLengthTicks = ticksPerSixteenth;
inline constexpr std::int64_t musicalTickSampleNumerator = 60000;

[[nodiscard]] bool isValidNotePitch(int pitch) noexcept;
[[nodiscard]] bool isValidNoteVelocity(int velocity) noexcept;
[[nodiscard]] bool isValidNoteSpan(MusicalTick startTick, MusicalTick lengthTicks) noexcept;

// song step n -> n * 240. Fails on negative or overflow/bound violation.
[[nodiscard]] bool tickForSongStep(std::int64_t songStep, MusicalTick& out) noexcept;

// MIDI file tick -> internal 960-PPQ MusicalTick.
// internal = round_half_up(fileTick * 960 / filePpq)
// Each absolute file tick converts independently. Fails on invalid PPQ, negative
// ticks, or overflow. Does not clamp to maxMusicalTick; callers validate spans.
[[nodiscard]] bool convertMidiTickToInternal(MusicalTick fileTick,
                                             std::int64_t filePpq,
                                             MusicalTick& out) noexcept;

// Absolute 960-PPQ tick to engine sample. Pattern Swing is not applied.
// sample = round_half_up(tick * sampleRate * 60000 / (960 * milliBpm))
// Returns 0 on invalid/overflow inputs. Never a running sum of rounded durations.
[[nodiscard]] std::int64_t sampleForMusicalTick(MusicalTick tick,
                                                std::int64_t sampleRate,
                                                std::int64_t milliBpm) noexcept;

// Inverse sample conversion, round-half-up into bounded 960-PPQ positions.
[[nodiscard]] bool musicalTickForSample(std::int64_t sample, std::int64_t sampleRate,
                                        std::int64_t milliBpm, MusicalTick& out) noexcept;

// Wall-clock TimelineTime ticks for a musical end, via 48000 Hz then samplesToTicks.
[[nodiscard]] std::int64_t musicalTickToTimelineTicks(MusicalTick tick, std::int64_t milliBpm) noexcept;

[[nodiscard]] MusicalTick snapMusicalTick(MusicalTick value, MusicalTick snap) noexcept;
[[nodiscard]] MusicalTick snapDivisionTicks(int denominator) noexcept;

// Piano-roll rows: row 0 is pitch 127 at the top.
[[nodiscard]] int pitchFromGridRow(int row) noexcept;
[[nodiscard]] int gridRowFromPitch(int pitch) noexcept;

// MIDI pitch 60 is C4. Derived display only.
[[nodiscard]] std::string midiPitchName(int pitch);

}
