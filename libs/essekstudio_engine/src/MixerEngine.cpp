#include <essekstudio/engine/MixerEngine.h>
#include <essekstudio/engine/ClipMixer.h>

#include <algorithm>

namespace essekstudio::engine {

MixerEngine::MixerEngine()
{
    scratch.assign(static_cast<std::size_t>(maxPreparedMixerChannels) * 2u
                        * static_cast<std::size_t>(maxMixerScratchFrames),
                    0.0f);
}

void MixerEngine::mix(const EngineSnapshot& snapshot,
                        SamplerEngine& sampler,
                        std::int64_t blockStart,
                        int sampleCount,
                        float* const* output,
                        int channelCount) noexcept
{
    if (output == nullptr || sampleCount <= 0 || channelCount <= 0 || blockStart < 0)
        return;

    const auto& mixer = snapshot.mixer;
    if (mixer.channels.empty())
    {
        mixPreparedClips(snapshot, blockStart, sampleCount, output, channelCount);
        sampler.mix(snapshot, blockStart, sampleCount, output, channelCount);
        return;
    }

    const int preparedCount = static_cast<int>(mixer.channels.size());
    const int busCount = preparedCount < maxPreparedMixerChannels ? preparedCount : maxPreparedMixerChannels;
    const float masterGain = mixer.masterMute ? 0.0f : mixer.masterGain;

    float channelLeftGain[maxPreparedMixerChannels];
    float channelRightGain[maxPreparedMixerChannels];
    for (int c = 0; c < busCount; ++c)
    {
        const auto& channel = mixer.channels[static_cast<std::size_t>(c)];
        if (!channel.enabled)
        {
            channelLeftGain[c] = 0.0f;
            channelRightGain[c] = 0.0f;
            continue;
        }
        channelLeftGain[c] = channel.linearGain * channel.panLeft;
        channelRightGain[c] = channel.linearGain * channel.panRight;
    }

    int done = 0;
    while (done < sampleCount)
    {
        const int remaining = sampleCount - done;
        const int chunk = remaining < maxMixerScratchFrames ? remaining : maxMixerScratchFrames;
        const auto chunkStart = blockStart + static_cast<std::int64_t>(done);

        MixerAccum accum;
        accum.channelCount = busCount;
        for (int c = 0; c < busCount; ++c)
        {
            accum.left[c] = scratch.data()
                             + static_cast<std::size_t>(c) * 2u * static_cast<std::size_t>(maxMixerScratchFrames);
            accum.right[c] = accum.left[c] + maxMixerScratchFrames;
            std::fill(accum.left[c], accum.left[c] + chunk, 0.0f);
            std::fill(accum.right[c], accum.right[c] + chunk, 0.0f);
        }

        mixPreparedClips(snapshot, chunkStart, chunk, output, channelCount, &accum);
        sampler.mix(snapshot, chunkStart, chunk, output, channelCount, &accum);

        for (int i = 0; i < chunk; ++i)
        {
            float left = 0.0f;
            float right = 0.0f;
            for (int c = 0; c < busCount; ++c)
            {
                left += accum.left[c][i] * channelLeftGain[c];
                right += accum.right[c][i] * channelRightGain[c];
            }
            left *= masterGain;
            right *= masterGain;
            if (output[0] != nullptr)
                output[0][done + i] += left;
            if (channelCount > 1 && output[1] != nullptr)
                output[1][done + i] += right;
        }

        done += chunk;
    }
}

} // namespace essekstudio::engine
