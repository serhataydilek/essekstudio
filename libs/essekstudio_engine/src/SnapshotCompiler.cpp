#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/core/ProjectDocument.h>

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace essekstudio::engine {
namespace {

[[nodiscard]] std::int64_t integerSampleRate(double sampleRate) noexcept
{
    if (!(sampleRate > 0.0) || !std::isfinite(sampleRate))
        return 0;

    const auto rounded = std::llround(sampleRate);
    return rounded > 0 ? rounded : 0;
}

void resampleToStereo(const PreparedAsset& asset, double renderSampleRate, PreparedBuffer& out)
{
    out.channelCount = 2;
    const auto inRate = integerSampleRate(asset.sourceSampleRate);
    const auto outRate = integerSampleRate(renderSampleRate);
    if (inRate <= 0 || outRate <= 0 || asset.frameCount <= 0)
    {
        out.frameCount = 0;
        out.planar.clear();
        return;
    }

    const auto durationTicks = core::samplesToTicks(asset.frameCount, inRate);
    out.frameCount = core::ticksToSamples(durationTicks, outRate);
    if (out.frameCount <= 0)
    {
        out.planar.clear();
        return;
    }

    out.planar.assign(static_cast<std::size_t>(2) * static_cast<std::size_t>(out.frameCount), 0.0f);

    auto copyChannel = [&](int sourceChannel, int destChannel)
    {
        const float* source = preparedChannel(asset, sourceChannel);
        if (source == nullptr)
            return;

        float* dest = out.planar.data()
                      + static_cast<std::size_t>(destChannel) * static_cast<std::size_t>(out.frameCount);

        if (inRate == outRate && asset.frameCount == out.frameCount)
        {
            std::copy(source, source + static_cast<std::size_t>(asset.frameCount), dest);
            return;
        }

        std::vector<float> padded(static_cast<std::size_t>(asset.frameCount) + 8, 0.0f);
        std::copy(source, source + static_cast<std::size_t>(asset.frameCount), padded.begin());
        juce::LagrangeInterpolator interpolator;
        interpolator.reset();
        const double speedRatio = static_cast<double>(inRate) / static_cast<double>(outRate);
        interpolator.process(speedRatio, padded.data(), dest, static_cast<int>(out.frameCount));
    };

    if (asset.channelCount == 1)
    {
        copyChannel(0, 0);
        copyChannel(0, 1);
    }
    else
    {
        copyChannel(0, 0);
        copyChannel(1, 1);
    }
}

} // namespace

CompileResult compileSnapshot(const core::ProjectDocument& document,
                              const std::unordered_map<std::string, PreparedAsset>& preparedAssets,
                              double renderSampleRate,
                              std::uint64_t generation)
{
    CompileResult result;
    result.snapshot.generation = generation;
    result.snapshot.renderSampleRate = renderSampleRate;

    const auto rate = integerSampleRate(renderSampleRate);
    if (rate <= 0)
    {
        result.error = "Render sample rate is invalid.";
        return result;
    }

    std::unordered_map<std::string, int> bufferIndexByAsset;
    std::vector<PreparedClip> clips;
    std::string warning;

    for (const auto& track : document.tracks())
    {
        for (const auto& clip : track.clips)
        {
            if (clip.assetId.empty())
            {
                result.error = "Clip is missing an asset id.";
                return result;
            }

            const auto* asset = document.findAsset(clip.assetId);
            if (asset == nullptr)
            {
                result.error = "Clip references an unknown asset id.";
                return result;
            }

            const auto preparedIt = preparedAssets.find(clip.assetId.value);
            if (asset->missing || preparedIt == preparedAssets.end() || !preparedIt->second.available)
            {
                warning = "One or more clips are silent because their assets are unavailable.";
                continue;
            }

            const auto& prepared = preparedIt->second;
            auto indexIt = bufferIndexByAsset.find(prepared.assetId.value);
            if (indexIt == bufferIndexByAsset.end())
            {
                PreparedBuffer buffer;
                resampleToStereo(prepared, renderSampleRate, buffer);
                result.snapshot.buffers.push_back(std::move(buffer));
                indexIt = bufferIndexByAsset.emplace(
                              prepared.assetId.value,
                              static_cast<int>(result.snapshot.buffers.size() - 1))
                              .first;
            }

            const auto& buffer = result.snapshot.buffers[static_cast<std::size_t>(indexIt->second)];
            PreparedClip preparedClip;
            preparedClip.bufferIndex = indexIt->second;
            preparedClip.startSample = core::ticksToSamples(clip.timelineStartTicks, rate);
            preparedClip.sourceStartSample = core::ticksToSamples(clip.sourceOffsetTicks, rate);
            preparedClip.lengthSamples = core::ticksToSamples(clip.durationTicks, rate);

            if (preparedClip.sourceStartSample < 0)
                preparedClip.sourceStartSample = 0;
            if (preparedClip.sourceStartSample >= buffer.frameCount)
                continue;

            if (!core::isValidClipGainDb(clip.gainDb) || !core::isValidClipPan(clip.pan))
            {
                result.error = "Clip gain or pan is invalid.";
                return result;
            }

            const auto remaining = buffer.frameCount - preparedClip.sourceStartSample;
            preparedClip.loopEnabled = clip.loopEnabled;
            preparedClip.loopLengthSamples = 0;
            core::clipBalanceMultipliers(core::clipGainDbToLinear(clip.gainDb),
                                         static_cast<float>(clip.pan),
                                         preparedClip.leftGain,
                                         preparedClip.rightGain);

            if (clip.loopEnabled)
            {
                if (clip.loopLengthTicks <= 0
                    || clip.loopLengthTicks > (std::numeric_limits<std::int64_t>::max() - clip.sourceOffsetTicks))
                {
                    result.error = "Clip loop source range is invalid.";
                    return result;
                }

                const auto loopEndTicks = clip.sourceOffsetTicks + clip.loopLengthTicks;
                if (rate > 0 && loopEndTicks > (std::numeric_limits<std::int64_t>::max() - core::ticksPerSecond / 2) / rate)
                {
                    result.error = "Clip loop conversion overflows.";
                    return result;
                }

                const auto loopEndSample = core::ticksToSamples(loopEndTicks, rate);
                if (loopEndSample < preparedClip.sourceStartSample)
                {
                    result.error = "Clip loop source range is invalid.";
                    return result;
                }

                preparedClip.loopLengthSamples = loopEndSample - preparedClip.sourceStartSample;
                if (preparedClip.loopLengthSamples <= 0)
                {
                    result.error = "Clip loop length is empty after conversion.";
                    return result;
                }
                if (preparedClip.sourceStartSample + preparedClip.loopLengthSamples > buffer.frameCount)
                {
                    result.error = "Clip loop source range exceeds the prepared asset.";
                    return result;
                }
            }
            else
            {
                if (preparedClip.lengthSamples > remaining)
                    preparedClip.lengthSamples = remaining;
            }

            if (preparedClip.lengthSamples <= 0)
                continue;

            clips.push_back(preparedClip);
        }
    }

    std::sort(clips.begin(), clips.end(), [](const PreparedClip& left, const PreparedClip& right)
    {
        if (left.startSample != right.startSample)
            return left.startSample < right.startSample;
        if (left.bufferIndex != right.bufferIndex)
            return left.bufferIndex < right.bufferIndex;
        return left.sourceStartSample < right.sourceStartSample;
    });

    result.snapshot.clips = std::move(clips);
    result.warning = std::move(warning);
    result.ok = true;
    return result;
}

}
