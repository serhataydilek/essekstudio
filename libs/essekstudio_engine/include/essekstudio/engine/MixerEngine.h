#pragma once

#include <essekstudio/engine/EngineSnapshot.h>
#include <essekstudio/engine/HostPlayHead.h>
#include <essekstudio/engine/PluginRuntimeHost.h>
#include <essekstudio/engine/Sampler.h>

#include <cstdint>
#include <vector>

namespace essekstudio::engine {

// Shared realtime/offline mixer graph.
// Scratch is preallocated in the constructor: 64 channels * 2 * 512 frames
// plus a Master stereo bus of 2 * 512 frames. Effects process those buffers
// in place. Blocks larger than maxMixerScratchFrames are processed in chunks.
// Process order: accumulate sources per channel, channel insert FX (pre-pan /
// pre-fader), apply pan/volume/mute/solo gate, sum to Master, Master insert FX,
// apply Master volume/mute.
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
             int channelCount,
             bool playing = true,
             PluginRuntimeHost* hosted = nullptr,
             const HostPlayHeadState* playhead = nullptr) noexcept;

private:
    std::vector<float> scratch;
};

} // namespace essekstudio::engine
