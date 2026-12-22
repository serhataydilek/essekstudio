#include <essekstudio/engine/OfflineRenderer.h>

#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/ClipMixer.h>
#include <essekstudio/engine/HostedProcessor.h>
#include <essekstudio/engine/HostPlayHead.h>
#include <essekstudio/engine/MixerEngine.h>
#include <essekstudio/engine/PluginRuntimeHost.h>
#include <essekstudio/engine/ProjectIo.h>
#include <essekstudio/engine/Sampler.h>
#include <essekstudio/engine/SnapshotCompiler.h>
#include <essekstudio/engine/WavDecoder.h>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace essekstudio::engine {
namespace {

[[nodiscard]] juce::File utf8File(const std::string& path)
{
    return juce::File(juce::String::fromUTF8(path.c_str()));
}

[[nodiscard]] bool conversionWouldOverflow(std::int64_t ticks, std::int64_t sampleRate) noexcept
{
    if (ticks <= 0 || sampleRate <= 0)
        return false;

    const auto maxValue = std::numeric_limits<std::int64_t>::max();
    const auto padding = core::ticksPerSecond / 2;
    if (sampleRate > 0 && ticks > (maxValue - padding) / sampleRate)
        return true;

    return false;
}

[[nodiscard]] float saturateForPcm(float sample) noexcept
{
    if (!std::isfinite(sample))
        return 0.0f;
    if (sample > 1.0f)
        return 1.0f;
    if (sample < -1.0f)
        return -1.0f;
    return sample;
}

void failResult(OfflineRenderResult& result, const char* message)
{
    result.ok = false;
    result.cancelled = false;
    result.error = message;
}

[[nodiscard]] bool validateConfig(const OfflineRenderConfig& config, std::string& error)
{
    if (!isSupportedExportSampleRate(config.sampleRate))
    {
        error = "Export sample rate is invalid.";
        return false;
    }

    if (config.blockSize <= 0)
    {
        error = "Export block size is invalid.";
        return false;
    }

    if (config.startTicks < 0)
    {
        error = "Export start is negative.";
        return false;
    }

    if (config.endTicks <= config.startTicks)
    {
        error = "Export range is empty.";
        return false;
    }

    return true;
}

void prepareFrozenAssets(core::ProjectDocument& document,
                         const std::string& projectDirectory,
                         std::unordered_map<std::string, PreparedAsset>& prepared,
                         std::string& warning)
{
    const auto assets = document.assets();
    for (const auto& asset : assets)
    {
        const auto resolved = resolveAssetPath(projectDirectory, asset.sourcePath);
        const auto file = utf8File(resolved);
        if (resolved.empty() || !file.existsAsFile())
        {
            document.markAssetMissing(asset.id, true);
            warning = "One or more clips are silent because their assets are unavailable.";
            continue;
        }

        auto decoded = decodeWavFile(resolved, asset.id);
        if (!decoded.ok)
        {
            document.markAssetMissing(asset.id, true);
            warning = decoded.error.empty()
                          ? "One or more assets could not be prepared."
                          : decoded.error;
            continue;
        }

        document.markAssetMissing(asset.id, false);
        prepared[asset.id.value] = std::move(decoded.asset);
    }
}

[[nodiscard]] bool replaceFileAtomically(const juce::File& from, const juce::File& to, std::string& error)
{
#ifdef _WIN32
    const auto replaced = ::MoveFileExW(from.getFullPathName().toWideCharPointer(),
                                        to.getFullPathName().toWideCharPointer(),
                                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (replaced == FALSE)
    {
        error = "could not replace destination WAV";
        return false;
    }
    return true;
#else
    // POSIX rename() replaces the destination atomically.
    if (std::rename(from.getFullPathName().toRawUTF8(), to.getFullPathName().toRawUTF8()) != 0)
    {
        error = "could not replace destination WAV";
        return false;
    }
    return true;
#endif
}

void deleteTempFile(const juce::File& tempFile)
{
    if (tempFile.existsAsFile())
        tempFile.deleteFile();
}

using BlockConsumer = std::function<bool(float* const* channels, int sampleCount)>;

[[nodiscard]] OfflineRenderResult renderBlocks(const EngineSnapshot& snapshot,
                                               std::int64_t startSample,
                                               std::int64_t frameCount,
                                               int blockSize,
                                               const std::atomic<bool>* cancelFlag,
                                               const OfflineProgressCallback& progress,
                                               const BlockConsumer& consume,
                                               PluginRuntimeHost* hosted = nullptr)
{
    OfflineRenderResult result;
    result.sampleRate = snapshot.renderSampleRate;
    result.channelCount = exportChannelCount;
    result.frameCount = frameCount;

    if (startSample < 0 || frameCount <= 0 || blockSize <= 0)
    {
        failResult(result, "Offline render range is invalid.");
        return result;
    }

    std::vector<float> left(static_cast<std::size_t>(blockSize), 0.0f);
    std::vector<float> right(static_cast<std::size_t>(blockSize), 0.0f);
    float* channels[2] = { left.data(), right.data() };
    SamplerEngine sampler;
    MixerEngine mixer;

    std::int64_t done = 0;
    while (done < frameCount)
    {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire))
        {
            result.cancelled = true;
            result.error = "Export was cancelled.";
            return result;
        }

        const auto remaining = frameCount - done;
        const auto count = remaining < static_cast<std::int64_t>(blockSize)
                               ? static_cast<int>(remaining)
                               : blockSize;

        std::fill(left.begin(), left.begin() + count, 0.0f);
        std::fill(right.begin(), right.begin() + count, 0.0f);
        const auto playhead = makeHostPlayHead(true, startSample + done, snapshot.renderSampleRate, snapshot.milliBpm);
        mixer.mix(snapshot, sampler, startSample + done, count, channels, exportChannelCount, true, hosted, &playhead);

        if (consume != nullptr && !consume(channels, count))
        {
            failResult(result, "Offline render output failed.");
            return result;
        }

        done += count;
        if (progress)
            progress(done, frameCount);
    }

    result.ok = true;
    return result;
}

} // namespace

bool isSupportedExportSampleRate(double sampleRate) noexcept
{
    if (!std::isfinite(sampleRate))
        return false;
    if (sampleRate < minExportSampleRate || sampleRate > maxExportSampleRate)
        return false;
    return integerExportSampleRate(sampleRate) > 0;
}

std::int64_t integerExportSampleRate(double sampleRate) noexcept
{
    if (!(sampleRate > 0.0) || !std::isfinite(sampleRate))
        return 0;

    const auto rounded = std::llround(sampleRate);
    return rounded > 0 ? rounded : 0;
}

bool convertExportRange(std::int64_t startTicks,
                        std::int64_t endTicks,
                        std::int64_t sampleRate,
                        std::int64_t& startSample,
                        std::int64_t& frameCount,
                        std::string& error)
{
    startSample = 0;
    frameCount = 0;

    if (sampleRate <= 0)
    {
        error = "Export sample rate is invalid.";
        return false;
    }

    if (startTicks < 0)
    {
        error = "Export start is negative.";
        return false;
    }

    if (endTicks <= startTicks)
    {
        error = "Export range is empty.";
        return false;
    }

    if (conversionWouldOverflow(startTicks, sampleRate) || conversionWouldOverflow(endTicks, sampleRate))
    {
        error = "Export range overflows sample conversion.";
        return false;
    }

    startSample = core::ticksToSamples(startTicks, sampleRate);
    const auto endSample = core::ticksToSamples(endTicks, sampleRate);
    if (endSample <= startSample)
    {
        error = "Export range is empty after sample conversion.";
        return false;
    }

    frameCount = endSample - startSample;
    return true;
}

OfflineRenderResult renderOfflineToBuffers(const EngineSnapshot& snapshot,
                                           std::int64_t startSample,
                                           std::int64_t frameCount,
                                           int blockSize,
                                           OfflineRenderBuffers& out,
                                           const std::atomic<bool>* cancelFlag,
                                           OfflineProgressCallback progress,
                                           PluginRuntimeHost* hosted)
{
    out.left.assign(static_cast<std::size_t>(std::max<std::int64_t>(frameCount, 0)), 0.0f);
    out.right.assign(static_cast<std::size_t>(std::max<std::int64_t>(frameCount, 0)), 0.0f);

    std::int64_t written = 0;
    auto result = renderBlocks(snapshot, startSample, frameCount, blockSize, cancelFlag, progress,
        [&](float* const* channels, int sampleCount)
        {
            std::copy(channels[0], channels[0] + sampleCount, out.left.begin() + static_cast<std::ptrdiff_t>(written));
            std::copy(channels[1], channels[1] + sampleCount, out.right.begin() + static_cast<std::ptrdiff_t>(written));
            written += sampleCount;
            return true;
        },
        hosted);

    if (!result.ok)
    {
        out.left.clear();
        out.right.clear();
    }

    return result;
}

OfflineRenderResult renderProjectOffline(const core::ProjectDocument& document,
                                         const std::unordered_map<std::string, PreparedAsset>& preparedAssets,
                                         const OfflineRenderConfig& config,
                                         OfflineRenderBuffers& out,
                                         const std::atomic<bool>* cancelFlag,
                                         OfflineProgressCallback progress,
                                         HostedProcessorFactory* hostedFactory)
{
    OfflineRenderResult result;
    std::string error;
    if (!validateConfig(config, error))
    {
        failResult(result, error.c_str());
        return result;
    }

    const auto rate = integerExportSampleRate(config.sampleRate);
    std::int64_t startSample = 0;
    std::int64_t frameCount = 0;
    if (!convertExportRange(config.startTicks, config.endTicks, rate, startSample, frameCount, error))
    {
        failResult(result, error.c_str());
        return result;
    }

    PluginRuntimeHost offlineHost;
    if (hostedFactory != nullptr)
        offlineHost.reconcile(document, *hostedFactory, config.sampleRate, maxMixerScratchFrames);
    offlineHost.applyPending();

    auto compiled = compileSnapshot(document, preparedAssets, config.sampleRate, 1, {},
                                    PatternCompileInput {
                                        (config.mode == PlaybackMode::Song
                                         || config.mode == PlaybackMode::PianoRoll)
                                            ? nullptr
                                            : (config.pattern.has_value()
                                                   ? &*config.pattern
                                                   : document.selectedPattern()),
                                        config.milliBpm,
                                        config.milliPercent,
                                        config.mode,
                                        config.pianoRoll.has_value() ? &*config.pianoRoll : nullptr
                                    },
                                    &offlineHost);
    if (!compiled.ok)
    {
        failResult(result, compiled.error.empty() ? "Snapshot compilation failed." : compiled.error.c_str());
        return result;
    }

    result = renderOfflineToBuffers(compiled.snapshot, startSample, frameCount, config.blockSize, out,
                                    cancelFlag, std::move(progress), &offlineHost);
    result.warning = compiled.warning;
    result.sampleRate = config.sampleRate;
    result.channelCount = exportChannelCount;
    result.frameCount = result.ok ? frameCount : 0;
    result.bitsPerSample = 0;
    return result;
}

OfflineRenderResult exportOfflineWav(const core::ProjectDocument& document,
                                     const std::string& projectDirectory,
                                     const OfflineRenderConfig& config,
                                     const std::string& destinationPath,
                                     const std::atomic<bool>* cancelFlag,
                                     OfflineProgressCallback progress,
                                     OfflineExportFault fault,
                                     HostedProcessorFactory* hostedFactory)
{
    OfflineRenderResult result;
    result.channelCount = exportChannelCount;
    result.bitsPerSample = exportBitsPerSample;
    result.sampleRate = config.sampleRate;

    std::string error;
    if (!validateConfig(config, error))
    {
        failResult(result, error.c_str());
        return result;
    }

    if (destinationPath.empty())
    {
        failResult(result, "Export destination is empty.");
        return result;
    }

    const auto destFile = utf8File(destinationPath);
    if (destFile.getFileName().isEmpty())
    {
        failResult(result, "Export destination is invalid.");
        return result;
    }

    if (destFile.isDirectory())
    {
        failResult(result, "Export destination is a directory.");
        return result;
    }

    const auto parent = destFile.getParentDirectory();
    if (!parent.isDirectory())
    {
        failResult(result, "Destination directory does not exist.");
        return result;
    }

    const auto rate = integerExportSampleRate(config.sampleRate);
    std::int64_t startSample = 0;
    std::int64_t frameCount = 0;
    if (!convertExportRange(config.startTicks, config.endTicks, rate, startSample, frameCount, error))
    {
        failResult(result, error.c_str());
        return result;
    }

    auto frozen = document;
    std::unordered_map<std::string, PreparedAsset> prepared;
    std::string warning;
    prepareFrozenAssets(frozen, projectDirectory, prepared, warning);

    PluginRuntimeHost offlineHost;
    if (hostedFactory != nullptr)
        offlineHost.reconcile(frozen, *hostedFactory, config.sampleRate, maxMixerScratchFrames);
    offlineHost.applyPending();

    auto compiled = compileSnapshot(frozen, prepared, config.sampleRate, 1, {},
                                    PatternCompileInput {
                                        (config.mode == PlaybackMode::Song
                                         || config.mode == PlaybackMode::PianoRoll)
                                            ? nullptr
                                            : (config.pattern.has_value()
                                                   ? &*config.pattern
                                                   : frozen.selectedPattern()),
                                        config.milliBpm,
                                        config.milliPercent,
                                        config.mode,
                                        config.pianoRoll.has_value() ? &*config.pianoRoll : nullptr
                                    },
                                    &offlineHost);
    if (!compiled.ok)
    {
        failResult(result, compiled.error.empty() ? "Snapshot compilation failed." : compiled.error.c_str());
        return result;
    }

    if (fault == OfflineExportFault::failTempCreate)
    {
        failResult(result, "could not create temporary WAV");
        return result;
    }

    const auto tempFile = juce::File(destFile.getFullPathName() + ".tmp");
    deleteTempFile(tempFile);
    if (tempFile.exists())
    {
        failResult(result, "could not replace temporary WAV");
        return result;
    }

    auto stream = tempFile.createOutputStream();
    if (stream == nullptr || !stream->openedOk())
    {
        failResult(result, "could not create temporary WAV");
        deleteTempFile(tempFile);
        return result;
    }

    std::unique_ptr<juce::OutputStream> ownedStream(stream.release());
    juce::WavAudioFormat format;
    const auto options = juce::AudioFormatWriterOptions{}
                             .withSampleRate(config.sampleRate)
                             .withNumChannels(exportChannelCount)
                             .withBitsPerSample(exportBitsPerSample);
    auto writer = format.createWriterFor(ownedStream, options);
    if (writer == nullptr)
    {
        failResult(result, "could not create WAV writer");
        deleteTempFile(tempFile);
        return result;
    }

    if (fault == OfflineExportFault::failWriter)
    {
        writer.reset();
        deleteTempFile(tempFile);
        failResult(result, "WAV writer failed");
        return result;
    }

    juce::AudioBuffer<float> pcm(exportChannelCount, config.blockSize);
    auto rendered = renderBlocks(compiled.snapshot, startSample, frameCount, config.blockSize, cancelFlag, progress,
        [&](float* const* channels, int sampleCount)
        {
            for (int channel = 0; channel < exportChannelCount; ++channel)
            {
                float* dest = pcm.getWritePointer(channel);
                for (int i = 0; i < sampleCount; ++i)
                    dest[i] = saturateForPcm(channels[channel][i]);
            }
            return writer->writeFromAudioSampleBuffer(pcm, 0, sampleCount);
        },
        &offlineHost);

    writer.reset();

    if (rendered.cancelled)
    {
        deleteTempFile(tempFile);
        result.cancelled = true;
        result.error = rendered.error;
        result.warning = compiled.warning.empty() ? warning : compiled.warning;
        return result;
    }

    if (!rendered.ok)
    {
        deleteTempFile(tempFile);
        failResult(result, rendered.error.empty() ? "Offline render failed." : rendered.error.c_str());
        result.warning = compiled.warning.empty() ? warning : compiled.warning;
        return result;
    }

    if (!tempFile.existsAsFile())
    {
        failResult(result, "temporary WAV is missing after render");
        return result;
    }

    if (fault == OfflineExportFault::failReplace)
    {
        deleteTempFile(tempFile);
        failResult(result, "could not replace destination WAV");
        result.warning = compiled.warning.empty() ? warning : compiled.warning;
        return result;
    }

    if (!replaceFileAtomically(tempFile, destFile, error))
    {
        deleteTempFile(tempFile);
        failResult(result, error.c_str());
        result.warning = compiled.warning.empty() ? warning : compiled.warning;
        return result;
    }

    result.ok = true;
    result.frameCount = frameCount;
    result.warning = compiled.warning.empty() ? warning : compiled.warning;
    result.sampleRate = config.sampleRate;
    result.channelCount = exportChannelCount;
    result.bitsPerSample = exportBitsPerSample;
    return result;
}

}
