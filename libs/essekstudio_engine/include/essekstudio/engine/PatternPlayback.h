#pragma once

#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/Swing.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/engine/EngineSnapshot.h>

#include <string>
#include <unordered_map>

namespace essekstudio::engine {

// Builds one pattern cycle of prepared events. Missing/unprepared assets are
// omitted with a warning; the Pattern object is never mutated or rebound.
void compilePreparedPattern(const core::Pattern& pattern,
                            std::int64_t milliBpm,
                            std::int64_t milliPercent,
                            std::int64_t sampleRate,
                            const std::unordered_map<std::string, int>& samplerIndexByAsset,
                            const std::unordered_map<std::string, int>& mixerIndexById,
                            PreparedPattern& out,
                            std::string& warning);

// Absolute engine sample for cycleIndex * stepCount + stepIndex.
// Returns 0 on invalid/overflow inputs. Same formula as core::sampleForPatternStep.
[[nodiscard]] std::int64_t preparedPatternEventSample(const PreparedPattern& pattern,
                                                      std::int64_t cycleIndex,
                                                      int stepIndex) noexcept;

} // namespace essekstudio::engine
