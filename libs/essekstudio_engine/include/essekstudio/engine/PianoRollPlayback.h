#pragma once

#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/PianoRollSequence.h>
#include <essekstudio/engine/EngineSnapshot.h>

#include <cstdint>
#include <string>
#include <unordered_map>

namespace essekstudio::engine {

inline constexpr std::uint64_t phaseOneQ32 = 1ULL << 32;

// 32.32 unsigned fixed-point source phase. High 32 bits = source frame index,
// low 32 bits = fraction. Unity increment is phaseOneQ32. Quantized from
// 2^((pitch-root)/12) by rounding to nearest uint64. Exact for 0, ±12, ±24, ...
[[nodiscard]] bool phaseIncrementForSemitones(int semitones, std::uint64_t& out) noexcept;

void compilePreparedPianoRoll(const core::PianoRollSequence& sequence,
                              std::int64_t milliBpm,
                              std::int64_t sampleRate,
                              const std::unordered_map<std::string, int>& samplerIndexByAsset,
                              PreparedPianoRoll& out,
                              std::string& warning);

}
