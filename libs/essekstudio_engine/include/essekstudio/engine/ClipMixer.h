#pragma once

#include <essekstudio/engine/EngineSnapshot.h>

#include <cstdint>

namespace essekstudio::engine {

void mixPreparedClips(const EngineSnapshot& snapshot,
                      std::int64_t blockStart,
                      int sampleCount,
                      float* const* channels,
                      int channelCount,
                      const MixerAccum* mixer = nullptr) noexcept;

}
