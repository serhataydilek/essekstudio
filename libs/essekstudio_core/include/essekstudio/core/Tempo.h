#pragma once

#include <cstdint>

namespace essekstudio::core {

inline constexpr std::int64_t milliBpmPerBpm = 1000;
inline constexpr std::int64_t defaultMilliBpm = 120000;
inline constexpr std::int64_t minMilliBpm = 20000;
inline constexpr std::int64_t maxMilliBpm = 300000;
inline constexpr int patternStepsPerQuarterNote = 4;
inline constexpr std::int64_t patternStepNumerator = 15000;

[[nodiscard]] bool isValidMilliBpm(std::int64_t milliBpm) noexcept;
[[nodiscard]] bool isValidBpm(double bpm) noexcept;
[[nodiscard]] std::int64_t bpmToMilliBpm(double bpm) noexcept;
[[nodiscard]] double milliBpmToBpm(std::int64_t milliBpm) noexcept;

// sampleForPatternStep(n) = round(n * sampleRate * 15 / BPM)
//                         = (n * sampleRate * 15000 + milliBpm/2) / milliBpm
// Absolute musical step ordinal n; never a running sum of rounded step lengths.
// Half rounds away from zero (n >= 0). Returns 0 on invalid/overflow inputs.
[[nodiscard]] std::int64_t sampleForPatternStep(std::int64_t stepOrdinal,
                                                std::int64_t sampleRate,
                                                std::int64_t milliBpm) noexcept;

// Swing overlay on the same absolute grid. milliPercent 50000 (50%) is bit-identical
// to the three-argument function. Even ordinals stay on the straight grid.
// Odd ordinal 2k+1 is quantized from musical position 2k + 2S sixteenths.
[[nodiscard]] std::int64_t sampleForPatternStep(std::int64_t stepOrdinal,
                                                std::int64_t sampleRate,
                                                std::int64_t milliBpm,
                                                std::int64_t milliPercent) noexcept;

// Floor inverse used to bound cycle search. Not a second timing authority.
[[nodiscard]] std::int64_t patternStepFloor(std::int64_t sample,
                                            std::int64_t sampleRate,
                                            std::int64_t milliBpm) noexcept;

[[nodiscard]] std::int64_t patternLengthTicks(int stepCount,
                                              std::int64_t milliBpm,
                                              int cycles) noexcept;

class Tempo
{
public:
    Tempo() = default;

    [[nodiscard]] std::int64_t milliBpm() const noexcept { return milliBpmValue; }
    [[nodiscard]] double bpm() const noexcept { return milliBpmToBpm(milliBpmValue); }

    bool setMilliBpm(std::int64_t milliBpm) noexcept;
    bool setBpm(double bpm) noexcept;

private:
    std::int64_t milliBpmValue {defaultMilliBpm};
};

} // namespace essekstudio::core
