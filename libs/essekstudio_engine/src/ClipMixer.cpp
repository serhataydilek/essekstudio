#include <essekstudio/engine/ClipMixer.h>

namespace essekstudio::engine {

void mixPreparedClips(const EngineSnapshot& snapshot,
                      std::int64_t blockStart,
                      int sampleCount,
                      float* const* channels,
                      int channelCount) noexcept
{
    if (channels == nullptr || sampleCount <= 0 || channelCount <= 0 || blockStart < 0)
        return;

    const std::int64_t blockEnd = blockStart + static_cast<std::int64_t>(sampleCount);

    for (const auto& clip : snapshot.clips)
    {
        const auto clipEnd = clip.startSample + clip.lengthSamples;
        if (clipEnd <= blockStart || clip.startSample >= blockEnd)
            continue;
        if (clip.bufferIndex < 0 || clip.bufferIndex >= static_cast<int>(snapshot.buffers.size()))
            continue;

        const auto& buffer = snapshot.buffers[static_cast<std::size_t>(clip.bufferIndex)];
        const auto overlapStart = clip.startSample > blockStart ? clip.startSample : blockStart;
        const auto overlapEnd = clipEnd < blockEnd ? clipEnd : blockEnd;
        const auto overlap = overlapEnd - overlapStart;
        if (overlap <= 0)
            continue;

        const auto destOffset = static_cast<int>(overlapStart - blockStart);
        auto sourceOffset = clip.sourceStartSample + (overlapStart - clip.startSample);
        auto safeOverlap = overlap;
        if (sourceOffset < 0 || sourceOffset >= buffer.frameCount)
            continue;
        if (sourceOffset + safeOverlap > buffer.frameCount)
            safeOverlap = buffer.frameCount - sourceOffset;
        if (safeOverlap <= 0)
            continue;

        const int mixChannels = channelCount < 2 ? channelCount : 2;

        for (int channel = 0; channel < mixChannels; ++channel)
        {
            if (channels[channel] == nullptr)
                continue;

            const float* source = snapshotChannel(buffer, channel);
            if (source == nullptr)
                continue;

            float* dest = channels[channel] + destOffset;
            const float* src = source + sourceOffset;
            for (std::int64_t i = 0; i < safeOverlap; ++i)
                dest[i] += src[i];
        }
    }
}

}
