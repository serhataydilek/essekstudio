#pragma once

#include <cstdint>
#include <vector>

namespace essekstudio::engine {

struct PreparedBuffer
{
    int channelCount {0};
    std::int64_t frameCount {0};
    std::vector<float> planar;
};

struct PreparedClip
{
    std::int64_t startSample {0};
    std::int64_t lengthSamples {0};
    int bufferIndex {0};
    std::int64_t sourceStartSample {0};
    std::int64_t loopLengthSamples {0};
    bool loopEnabled {false};
    float leftGain {1.0f};
    float rightGain {1.0f};
};

struct PreparedSamplerSource
{
    int bufferIndex {0};
};

struct PreparedSamplerTrigger
{
    std::int64_t startSample {0};
    int sourceIndex {0};
    float gain {1.0f};
};

// One cycle of pattern events. Repeats are derived at mix time from absolute
// step ordinals; this vector is not expanded for future cycles.
struct PreparedPatternEvent
{
    int stepIndex {0};
    int sourceIndex {0};
    int channelOrder {0};
    float gain {1.0f};
};

struct PreparedPattern
{
    int stepCount {0};
    std::int64_t milliBpm {0};
    std::int64_t milliPercent {0};
    std::int64_t sampleRate {0};
    std::vector<PreparedPatternEvent> events;
};

struct EngineSnapshot
{
    std::uint64_t generation {0};
    double renderSampleRate {0.0};
    std::vector<PreparedBuffer> buffers;
    std::vector<PreparedClip> clips;
    std::vector<PreparedSamplerSource> samplerSources;
    std::vector<PreparedSamplerTrigger> samplerTriggers;
    PreparedPattern preparedPattern;
};

[[nodiscard]] inline const float* snapshotChannel(const PreparedBuffer& buffer, int channel) noexcept
{
    if (channel < 0 || channel >= buffer.channelCount || buffer.frameCount <= 0)
        return nullptr;

    const auto offset = static_cast<std::size_t>(channel) * static_cast<std::size_t>(buffer.frameCount);
    if (offset >= buffer.planar.size())
        return nullptr;

    return buffer.planar.data() + offset;
}

}
