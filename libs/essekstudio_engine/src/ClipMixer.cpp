#include <essekstudio/engine/ClipMixer.h>

namespace essekstudio::engine {
namespace {

void mixSpan(const PreparedBuffer& buffer,
             std::int64_t sourceOffset,
             std::int64_t count,
             float* const* channels,
             int destOffset,
             int channelCount,
             float leftGain,
             float rightGain) noexcept
{
    if (count <= 0 || destOffset < 0)
        return;

    const int mixChannels = channelCount < 2 ? channelCount : 2;
    const float gains[2] = {leftGain, rightGain};

    for (int channel = 0; channel < mixChannels; ++channel)
    {
        if (channels == nullptr || channels[channel] == nullptr)
            continue;

        const float* source = snapshotChannel(buffer, channel);
        if (source == nullptr)
            continue;

        float* dest = channels[channel] + destOffset;
        const float* src = source + sourceOffset;
        const float gain = gains[channel];
        for (std::int64_t i = 0; i < count; ++i)
            dest[i] += src[i] * gain;
    }
}

} // namespace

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
        if (overlapEnd <= overlapStart)
            continue;

        auto pos = overlapStart;
        while (pos < overlapEnd)
        {
            const auto timelineOffset = pos - clip.startSample;
            std::int64_t sourceOffset = clip.sourceStartSample + timelineOffset;
            std::int64_t span = overlapEnd - pos;

            if (clip.loopEnabled && clip.loopLengthSamples > 0)
            {
                const auto loopPos = timelineOffset % clip.loopLengthSamples;
                sourceOffset = clip.sourceStartSample + loopPos;
                const auto remainingInLoop = clip.loopLengthSamples - loopPos;
                if (remainingInLoop < span)
                    span = remainingInLoop;
            }

            if (sourceOffset < 0 || sourceOffset >= buffer.frameCount)
                break;
            if (sourceOffset + span > buffer.frameCount)
                span = buffer.frameCount - sourceOffset;
            if (span <= 0)
                break;

            const auto destOffset = static_cast<int>(pos - blockStart);
            mixSpan(buffer, sourceOffset, span, channels, destOffset, channelCount,
                    clip.leftGain, clip.rightGain);
            pos += span;
        }
    }
}

}
