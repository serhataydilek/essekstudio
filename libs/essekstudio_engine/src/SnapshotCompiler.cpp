#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/engine/PatternPlayback.h>
#include <essekstudio/engine/PianoRollPlayback.h>
#include <essekstudio/engine/Sampler.h>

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
                              std::uint64_t generation,
                              const SamplerCompileInput& sampler,
                              const PatternCompileInput& pattern,
                              PluginRuntimeHost* hosted)
{
    CompileResult result;
    result.snapshot.generation = generation;
    result.snapshot.renderSampleRate = renderSampleRate;
    result.snapshot.milliBpm = pattern.milliBpm;

    const auto rate = integerSampleRate(renderSampleRate);
    if (rate <= 0)
    {
        result.error = "Render sample rate is invalid.";
        return result;
    }

    std::unordered_map<std::string, int> mixerIndexById;
    bool anySolo = false;
    for (const auto& channel : document.mixerChannels())
    {
        if (channel.solo)
            anySolo = true;
    }

    auto compileFxChain = [hosted](const std::vector<core::MixerFxSlot>& slots,
                              PreparedMixerFxSlot* out,
                              int& count)
    {
        count = 0;
        for (const auto& slot : slots)
        {
            if (count >= maxPreparedFxSlots)
                break;
            PreparedMixerFxSlot prepared;
            prepared.bypass = slot.bypass;
            if (slot.type == core::MixerFxType::UtilityGain)
            {
                prepared.kind = PreparedFxKind::UtilityGain;
                prepared.value = core::utilityGainMilliDbToLinear(slot.gainMilliDb);
            }
            else if (slot.type == core::MixerFxType::HardClip)
            {
                prepared.kind = PreparedFxKind::HardClip;
                prepared.value = core::hardClipThreshold(slot.thresholdMilli);
            }
            else
            {
                prepared.kind = PreparedFxKind::ExternalPlugin;
                prepared.hostedIndex = hosted != nullptr ? hosted->indexOf(slot.id) : -1;
                prepared.missing = hosted == nullptr || hosted->isMissing(slot.id) || prepared.hostedIndex < 0;
            }
            out[count++] = prepared;
        }
    };

    for (const auto& channel : document.mixerChannels())
    {
        if (static_cast<int>(result.snapshot.mixer.channels.size()) >= maxPreparedMixerChannels)
            break;
        PreparedMixerChannel prepared;
        prepared.linearGain = core::mixerMilliDbToLinear(channel.volumeMilliDb);
        core::mixerBalanceMultipliers(1.0f, channel.panMilli, prepared.panLeft, prepared.panRight);
        prepared.enabled = !channel.mute && (!anySolo || channel.solo);
        compileFxChain(channel.fxSlots, prepared.fx, prepared.fxCount);
        mixerIndexById.emplace(channel.id.value, static_cast<int>(result.snapshot.mixer.channels.size()));
        result.snapshot.mixer.channels.push_back(prepared);
    }
    result.snapshot.mixer.masterGain = core::mixerMilliDbToLinear(document.mixerMaster().volumeMilliDb);
    result.snapshot.mixer.masterMute = document.mixerMaster().mute;
    compileFxChain(document.mixerMaster().fxSlots,
                   result.snapshot.mixer.masterFx,
                   result.snapshot.mixer.masterFxCount);

    auto mixerIndexFor = [&](const core::EntityId& id) -> int
    {
        const auto it = mixerIndexById.find(id.value);
        return it != mixerIndexById.end() ? it->second : 0;
    };

    std::unordered_map<std::string, int> bufferIndexByAsset;
    std::vector<PreparedClip> clips;
    std::string warning;

    auto ensureBuffer = [&](const PreparedAsset& prepared) -> int
    {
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
        return indexIt->second;
    };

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
            const auto bufferIndex = ensureBuffer(prepared);
            const auto& buffer = result.snapshot.buffers[static_cast<std::size_t>(bufferIndex)];
            PreparedClip preparedClip;
            preparedClip.bufferIndex = bufferIndex;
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

            preparedClip.mixerChannelIndex = mixerIndexFor(clip.mixerChannelId);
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

    std::vector<core::EntityId> samplerAssetIds = sampler.sourceAssetIds;
    for (const auto& trigger : sampler.triggers)
    {
        bool listed = false;
        for (const auto& id : samplerAssetIds)
        {
            if (id.value == trigger.assetId.value)
            {
                listed = true;
                break;
            }
        }
        if (!listed)
            samplerAssetIds.push_back(trigger.assetId);
    }

    std::unordered_map<std::string, int> samplerIndexByAsset;
    std::vector<PreparedSamplerSource> samplerSources;
    for (const auto& assetId : samplerAssetIds)
    {
        if (assetId.empty())
        {
            result.error = "Sampler source is missing an asset id.";
            return result;
        }

        const auto* asset = document.findAsset(assetId);
        if (asset == nullptr)
        {
            result.error = "Sampler source references an unknown asset id.";
            return result;
        }

        const auto preparedIt = preparedAssets.find(assetId.value);
        if (asset->missing || preparedIt == preparedAssets.end() || !preparedIt->second.available)
        {
            warning = "One or more sampler sources are silent because their assets are unavailable.";
            continue;
        }

        if (samplerIndexByAsset.find(assetId.value) != samplerIndexByAsset.end())
            continue;

        PreparedSamplerSource source;
        source.bufferIndex = ensureBuffer(preparedIt->second);
        samplerIndexByAsset.emplace(assetId.value, static_cast<int>(samplerSources.size()));
        samplerSources.push_back(source);
    }

    std::vector<PreparedSamplerTrigger> samplerTriggers;
    for (const auto& trigger : sampler.triggers)
    {
        if (trigger.startSample < 0)
        {
            result.error = "Sampler trigger sample position is negative.";
            return result;
        }

        const auto* asset = document.findAsset(trigger.assetId);
        if (asset == nullptr)
        {
            result.error = "Sampler trigger references an unknown asset id.";
            return result;
        }

        const auto sourceIt = samplerIndexByAsset.find(trigger.assetId.value);
        if (sourceIt == samplerIndexByAsset.end())
        {
            warning = "One or more sampler sources are silent because their assets are unavailable.";
            continue;
        }

        PreparedSamplerTrigger preparedTrigger;
        preparedTrigger.startSample = trigger.startSample;
        preparedTrigger.sourceIndex = sourceIt->second;
        preparedTrigger.mixerChannelIndex = 0;
        samplerTriggers.push_back(preparedTrigger);
    }

    std::sort(samplerTriggers.begin(), samplerTriggers.end(),
              [](const PreparedSamplerTrigger& left, const PreparedSamplerTrigger& right)
              {
                  if (left.startSample != right.startSample)
                      return left.startSample < right.startSample;
                  return left.sourceIndex < right.sourceIndex;
              });

    if (samplerTriggers.size() > static_cast<std::size_t>(maxSamplerTriggers))
    {
        samplerTriggers.resize(static_cast<std::size_t>(maxSamplerTriggers));
        warning = "Sampler trigger list exceeded the compile-time bound.";
    }

    result.snapshot.samplerSources = std::move(samplerSources);
    result.snapshot.samplerTriggers = std::move(samplerTriggers);

    auto addPatternChannelSources = [&](const core::Pattern& compiledPattern)
    {
        for (const auto& channel : compiledPattern.channels())
        {
            if (channel.assetId.empty())
                continue;
            if (samplerIndexByAsset.find(channel.assetId.value) != samplerIndexByAsset.end())
                continue;

            const auto* asset = document.findAsset(channel.assetId);
            const auto preparedIt = preparedAssets.find(channel.assetId.value);
            if (asset == nullptr
                || asset->missing
                || preparedIt == preparedAssets.end()
                || !preparedIt->second.available)
            {
                warning = "One or more pattern channels are silent because their assets are unavailable.";
                continue;
            }

            PreparedSamplerSource source;
            source.bufferIndex = ensureBuffer(preparedIt->second);
            samplerIndexByAsset.emplace(channel.assetId.value,
                                        static_cast<int>(result.snapshot.samplerSources.size()));
            result.snapshot.samplerSources.push_back(source);
        }
    };

    if (pattern.mode == PlaybackMode::Song)
    {
        auto& arrangement = result.snapshot.arrangement;
        arrangement.milliBpm = pattern.milliBpm;
        arrangement.milliPercent = pattern.milliPercent;
        arrangement.sampleRate = rate;

        // Keep every Pattern channel source so a live clip remove/move cannot
        // drop PCM that already-started voices still need.
        for (const auto& projectPattern : document.patterns())
            addPatternChannelSources(projectPattern);

        std::unordered_map<std::string, int> patternIndexById;
        for (const auto& clip : document.patternClips())
        {
            const auto* referenced = document.findPattern(clip.patternId);
            if (referenced == nullptr)
                continue;

            auto indexIt = patternIndexById.find(clip.patternId.value);
            if (indexIt == patternIndexById.end())
            {
                PreparedPattern prepared;
                compilePreparedPattern(*referenced,
                                       pattern.milliBpm,
                                       pattern.milliPercent,
                                       rate,
                                       samplerIndexByAsset,
                                       mixerIndexById,
                                       prepared,
                                       warning);
                const auto index = static_cast<int>(arrangement.patterns.size());
                arrangement.patterns.push_back(std::move(prepared));
                indexIt = patternIndexById.emplace(clip.patternId.value, index).first;
            }

            PreparedArrangementClip preparedClip;
            preparedClip.orderIndex = static_cast<int>(arrangement.clips.size());
            preparedClip.patternIndex = indexIt->second;
            preparedClip.startStep = clip.startStep;
            preparedClip.lengthSteps = clip.lengthSteps;
            arrangement.clips.push_back(preparedClip);
        }

        // Keep every Piano Roll sequence source so live clip remove cannot drop
        // PCM that already-started pitched voices still need.
        for (const auto& sequence : document.pianoRollSequences())
        {
            if (sequence.assetId().empty())
                continue;
            if (samplerIndexByAsset.find(sequence.assetId().value) != samplerIndexByAsset.end())
                continue;
            const auto* asset = document.findAsset(sequence.assetId());
            const auto preparedIt = preparedAssets.find(sequence.assetId().value);
            if (asset == nullptr
                || asset->missing
                || preparedIt == preparedAssets.end()
                || !preparedIt->second.available)
            {
                continue;
            }
            PreparedSamplerSource source;
            source.bufferIndex = ensureBuffer(preparedIt->second);
            samplerIndexByAsset.emplace(sequence.assetId().value,
                                        static_cast<int>(result.snapshot.samplerSources.size()));
            result.snapshot.samplerSources.push_back(source);
        }

        auto& pianoArrangement = result.snapshot.pianoRollArrangement;
        pianoArrangement.milliBpm = pattern.milliBpm;
        pianoArrangement.sampleRate = rate;
        std::unordered_map<std::string, int> sequenceIndexById;
        for (const auto& clip : document.pianoRollClips())
        {
            const auto* referenced = document.findPianoRollSequence(clip.sequenceId);
            if (referenced == nullptr)
                continue;

            auto indexIt = sequenceIndexById.find(clip.sequenceId.value);
            if (indexIt == sequenceIndexById.end())
            {
                PreparedPianoRoll prepared;
                compilePreparedPianoRoll(*referenced,
                                          pattern.milliBpm,
                                          rate,
                                          samplerIndexByAsset,
                                          mixerIndexFor(referenced->mixerChannelId()),
                                          prepared,
                                          warning);
                const auto index = static_cast<int>(pianoArrangement.sequences.size());
                pianoArrangement.sequences.push_back(std::move(prepared));
                indexIt = sequenceIndexById.emplace(clip.sequenceId.value, index).first;
            }

            PreparedPianoRollArrangementClip preparedClip;
            preparedClip.orderIndex = static_cast<int>(pianoArrangement.clips.size());
            preparedClip.sequenceIndex = indexIt->second;
            preparedClip.startTick = clip.startTick;
            preparedClip.lengthTicks = clip.lengthTicks;
            pianoArrangement.clips.push_back(preparedClip);
        }
    }
    else if (pattern.mode == PlaybackMode::PianoRoll)
    {
        const auto* pianoRoll = pattern.pianoRoll != nullptr
                                    ? pattern.pianoRoll
                                    : document.selectedPianoRollSequence();
        if (pianoRoll != nullptr && !pianoRoll->assetId().empty())
        {
            const auto& assetId = pianoRoll->assetId();
            if (samplerIndexByAsset.find(assetId.value) == samplerIndexByAsset.end())
            {
                const auto* asset = document.findAsset(assetId);
                const auto preparedIt = preparedAssets.find(assetId.value);
                if (asset == nullptr
                    || asset->missing
                    || preparedIt == preparedAssets.end()
                    || !preparedIt->second.available)
                {
                    warning = "Piano Roll source is silent because the asset is unavailable.";
                }
                else
                {
                    PreparedSamplerSource source;
                    source.bufferIndex = ensureBuffer(preparedIt->second);
                    samplerIndexByAsset.emplace(assetId.value,
                                                static_cast<int>(result.snapshot.samplerSources.size()));
                    result.snapshot.samplerSources.push_back(source);
                }
            }
        }

        if (pianoRoll != nullptr)
        {
            compilePreparedPianoRoll(*pianoRoll,
                                     pattern.milliBpm,
                                     rate,
                                     samplerIndexByAsset,
                                     mixerIndexFor(pianoRoll->mixerChannelId()),
                                     result.snapshot.pianoRoll,
                                     warning);
        }
    }
    else if (pattern.pattern != nullptr)
    {
        addPatternChannelSources(*pattern.pattern);
        compilePreparedPattern(*pattern.pattern,
                               pattern.milliBpm,
                               pattern.milliPercent,
                               rate,
                               samplerIndexByAsset,
                               mixerIndexById,
                               result.snapshot.preparedPattern,
                               warning);
    }

    for (const auto& sequence : document.pianoRollSequences())
    {
        if (sequence.assetId().empty())
            continue;
        if (samplerIndexByAsset.find(sequence.assetId().value) != samplerIndexByAsset.end())
            continue;
        const auto* asset = document.findAsset(sequence.assetId());
        const auto preparedIt = preparedAssets.find(sequence.assetId().value);
        if (asset == nullptr
            || asset->missing
            || preparedIt == preparedAssets.end()
            || !preparedIt->second.available)
        {
            continue;
        }
        PreparedSamplerSource source;
        source.bufferIndex = ensureBuffer(preparedIt->second);
        samplerIndexByAsset.emplace(sequence.assetId().value,
                                    static_cast<int>(result.snapshot.samplerSources.size()));
        result.snapshot.samplerSources.push_back(source);
    }

    const auto* liveSequence = pattern.pianoRoll != nullptr
                                   ? pattern.pianoRoll
                                   : document.selectedPianoRollSequence();
    if (liveSequence != nullptr && !liveSequence->assetId().empty()
        && samplerIndexByAsset.find(liveSequence->assetId().value) == samplerIndexByAsset.end())
    {
        const auto& assetId = liveSequence->assetId();
        const auto* asset = document.findAsset(assetId);
        const auto preparedIt = preparedAssets.find(assetId.value);
        if (asset != nullptr
            && !asset->missing
            && preparedIt != preparedAssets.end()
            && preparedIt->second.available)
        {
            PreparedSamplerSource source;
            source.bufferIndex = ensureBuffer(preparedIt->second);
            samplerIndexByAsset.emplace(assetId.value,
                                        static_cast<int>(result.snapshot.samplerSources.size()));
            result.snapshot.samplerSources.push_back(source);
        }
    }

    compilePreparedLiveMidiInstrument(liveSequence,
                                      samplerIndexByAsset,
                                      liveSequence != nullptr ? mixerIndexFor(liveSequence->mixerChannelId()) : 0,
                                      result.snapshot.liveMidi);

    for (const auto& sequence : document.pianoRollSequences())
    {
        if (!sequence.instrument()) continue;
        const auto& slot = sequence.instrument()->slot;
        PreparedInstrument instrument;
        instrument.hostedIndex = hosted ? hosted->indexOf(slot.id) : -1;
        instrument.runtimeToken = hosted ? hosted->tokenAt(instrument.hostedIndex) : 0;
        instrument.mixerChannelIndex = mixerIndexFor(sequence.mixerChannelId());
        instrument.bypass = slot.bypass;
        auto append = [&](core::MusicalTick start, core::MusicalTick length)
        {
            for (const auto& note : sequence.notesInMusicalOrder())
            {
                PreparedPianoRollNote prepared;
                prepared.startTick = note.startTick;
                prepared.lengthTicks = note.lengthTicks;
                std::int64_t on = 0, off = 0;
                if (!pianoRollArrangementOccurrence(start, length, prepared, rate, pattern.milliBpm, on, off)) continue;
                instrument.events.push_back({on, note.pitch, note.velocity});
                instrument.events.push_back({off, note.pitch, 0});
            }
        };
        if (pattern.mode == PlaybackMode::Song)
        {
            for (const auto& clip : document.pianoRollClips())
            {
                if (clip.sequenceId == sequence.id()) append(clip.startTick, clip.lengthTicks);
                if (instrument.events.size() > core::maxNotesPerSequence * 2u) break;
            }
        }
        else if (pattern.mode == PlaybackMode::PianoRoll && liveSequence && liveSequence->id() == sequence.id())
            append(0, sequence.endTick());
        if (instrument.events.size() > core::maxNotesPerSequence * 2u)
        {
            result.error = "Instrument timeline exceeds 65536 note occurrences";
            return result;
        }
        std::stable_sort(instrument.events.begin(), instrument.events.end(), [](const auto& a, const auto& b)
        {
            if (a.sample != b.sample) return a.sample < b.sample;
            return (a.velocity == 0) > (b.velocity == 0); // release before retrigger
        });
        if (liveSequence && liveSequence->id() == sequence.id())
        {
            result.snapshot.liveHostedIndex = instrument.hostedIndex;
            result.snapshot.liveMidi.playable = !slot.bypass && hosted && !hosted->isMissing(slot.id);
        }
        result.snapshot.instruments.push_back(std::move(instrument));
    }
    result.warning = std::move(warning);
    result.ok = true;
    return result;
}

}
