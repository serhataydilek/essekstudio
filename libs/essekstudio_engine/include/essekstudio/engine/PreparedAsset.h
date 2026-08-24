#pragma once

#include <essekstudio/core/EntityId.h>

#include <cstdint>
#include <string>
#include <vector>

namespace essekstudio::engine {

inline constexpr int maxSupportedChannels = 2;
inline constexpr std::int64_t maxSupportedSourceFrames = 120 * 192000;
inline constexpr int waveformBucketCount = 1024;

struct WaveformEnvelope
{
    int bucketCount {0};
    std::vector<float> minima;
    std::vector<float> maxima;
};

struct PreparedAsset
{
    core::EntityId assetId;
    double sourceSampleRate {0.0};
    int channelCount {0};
    std::int64_t frameCount {0};
    std::vector<float> planar;
    WaveformEnvelope waveform;
    bool available {false};
    std::string error;
};

[[nodiscard]] inline const float* preparedChannel(const PreparedAsset& asset, int channel) noexcept
{
    if (channel < 0 || channel >= asset.channelCount || asset.frameCount <= 0)
        return nullptr;

    const auto offset = static_cast<std::size_t>(channel) * static_cast<std::size_t>(asset.frameCount);
    if (offset >= asset.planar.size())
        return nullptr;

    return asset.planar.data() + offset;
}

}
