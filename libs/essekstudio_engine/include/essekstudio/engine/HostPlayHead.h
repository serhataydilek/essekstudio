#pragma once

#include <essekstudio/core/Tempo.h>

#include <cstdint>

namespace essekstudio::engine {

// Minimal playhead snapshot shared by realtime MixerEngine and OfflineRenderer.
// Time signature is fixed 4/4. Tempo is the project Tempo (no automation).
struct HostPlayHeadState
{
    bool playing {false};
    std::int64_t samplePosition {0};
    double sampleRate {48000.0};
    double bpm {120.0};
    int timeSigNumerator {4};
    int timeSigDenominator {4};
    double ppqPosition {0.0};
};

// ppq = sample * milliBpm / (sampleRate * 60000)
// Inverse of sampleForMusicalTick's linear mapping at constant Tempo.
[[nodiscard]] inline HostPlayHeadState makeHostPlayHead(bool playing,
                                                        std::int64_t samplePosition,
                                                        double sampleRate,
                                                        std::int64_t milliBpm) noexcept
{
    HostPlayHeadState state;
    state.playing = playing;
    state.samplePosition = samplePosition < 0 ? 0 : samplePosition;
    state.sampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    state.bpm = core::milliBpmToBpm(milliBpm);
    state.timeSigNumerator = 4;
    state.timeSigDenominator = 4;
    if (state.sampleRate > 0.0 && milliBpm > 0)
    {
        state.ppqPosition = static_cast<double>(state.samplePosition) * static_cast<double>(milliBpm)
                            / (state.sampleRate * 60000.0);
    }
    return state;
}

} // namespace essekstudio::engine
