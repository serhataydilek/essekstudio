#pragma once

#include <essekstudio/engine/EngineSnapshot.h>
#include <essekstudio/engine/Sampler.h>

#include <cstdint>
#include <vector>

namespace essekstudio::engine {

// Shared realtime/offline mixer graph.
// Scratch is preallocated in the constructor: 64 channels * 2 * 512 frames.
// Blocks larger than maxMixerScratchFrames are processed in chunks.
// Process order: accumulate sources per channel, apply pan, volume, mute/solo
// gate, sum to Master, apply Master volume/mute.
class MixerEngine final
{
public:
    MixerEngine();

    MixerEngine(const MixerEngine&) = delete;
    MixerEngine& operator=(const MixerEngine&) = delete;

    void mix(const EngineSnapshot& snapshot,
             SamplerEngine& sampler,
             std::int64_t blockStart,
             int sampleCount,
             float* const* output,
             int channelCount) noexcept;

private:
    std::vector<float> scratch;
};

} // namespace essekstudio::engine
