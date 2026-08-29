#include <essekstudio/engine/SampleWorkflow.h>
#include <essekstudio/core/EntityId.h>
#include <essekstudio/core/MusicalTime.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/core/TimelineTime.h>
#include <essekstudio/engine/WavDecoder.h>

#include <juce_core/juce_core.h>

#include <cmath>

namespace essekstudio::engine {
namespace {

SampleDropResult fail(std::string error)
{
    SampleDropResult result;
    result.error = std::move(error);
    return result;
}

SampleDropResult resolveOrImport(core::ProjectDocument& document, const SampleSource& source)
{
    if (source.kind == SampleSource::Kind::ProjectAsset)
    {
        const auto* asset = document.findAsset(source.assetId);
        if (asset == nullptr)
            return fail("project asset does not exist");
        SampleDropResult result;
        result.ok = true;
        result.assetId = asset->id;
        return result;
    }

    return importFilesystemAsset(document, source.filesystemPath);
}

} // namespace

bool isSupportedAudioFileName(std::string_view name) noexcept
{
    if (name.size() < 4)
        return false;
    const auto dot = name.rfind('.');
    if (dot == std::string_view::npos || dot + 1 >= name.size())
        return false;
    auto ext = name.substr(dot);
    return ext.size() == 4
           && (ext[1] == 'w' || ext[1] == 'W')
           && (ext[2] == 'a' || ext[2] == 'A')
           && (ext[3] == 'v' || ext[3] == 'V');
}

bool isSupportedAudioPath(const std::string& path)
{
    if (path.empty())
        return false;
    return juce::File(path).hasFileExtension(".wav");
}

SampleSource filesystemSampleSource(std::string path)
{
    SampleSource source;
    source.kind = SampleSource::Kind::FilesystemFile;
    source.filesystemPath = std::move(path);
    return source;
}

SampleSource projectAssetSampleSource(core::EntityId assetId)
{
    SampleSource source;
    source.kind = SampleSource::Kind::ProjectAsset;
    source.assetId = std::move(assetId);
    return source;
}

SampleDropResult importFilesystemAsset(core::ProjectDocument& document, const std::string& path)
{
    if (!isSupportedAudioPath(path))
        return fail("unsupported audio file");

    const auto decoded = decodeWavFile(path, core::makeEntityId());
    if (!decoded.ok)
        return fail(decoded.error.empty() ? "audio file could not be imported" : decoded.error);

    core::AudioAsset asset;
    asset.id = decoded.asset.assetId;
    asset.sourcePath = path;
    asset.originalFileName = juce::File(path).getFileName().toStdString();
    asset.sourceSampleRate = decoded.asset.sourceSampleRate;
    asset.sourceChannelCount = decoded.asset.channelCount;
    asset.sourceFrameCount = decoded.asset.frameCount;
    asset.missing = false;
    auto& stored = document.addAsset(std::move(asset));

    SampleDropResult result;
    result.ok = true;
    result.assetId = stored.id;
    return result;
}

SampleDropResult dropSampleToSelectedPattern(core::ProjectDocument& document, const SampleSource& source)
{
    auto* pattern = document.selectedPattern();
    if (pattern == nullptr)
        return fail("no selected pattern");

    const auto resolved = resolveOrImport(document, source);
    if (!resolved.ok)
        return resolved;

    const auto channelId = pattern->addChannel(resolved.assetId, document.defaultMixerChannelId());
    if (channelId.empty())
    {
        auto result = fail("pattern channel could not be created");
        result.assetId = resolved.assetId;
        return result;
    }

    SampleDropResult result;
    result.ok = true;
    result.assetId = resolved.assetId;
    result.createdId = channelId;
    return result;
}

SampleDropResult dropSampleToArrangement(core::ProjectDocument& document,
                                         const SampleSource& source,
                                         std::int64_t timelineStartTicks)
{
    const auto resolved = resolveOrImport(document, source);
    if (!resolved.ok)
        return resolved;

    const auto* asset = document.findAsset(resolved.assetId);
    if (asset == nullptr)
        return fail("project asset does not exist");

    core::AudioClip clip;
    clip.assetId = resolved.assetId;
    clip.timelineStartTicks = timelineStartTicks < 0 ? 0 : timelineStartTicks;
    if (asset->sourceFrameCount > 0 && asset->sourceSampleRate > 0.0)
    {
        clip.durationTicks = core::samplesToTicks(asset->sourceFrameCount,
                                                      std::llround(asset->sourceSampleRate));
    }

    auto& stored = document.addClip(clip);
    SampleDropResult result;
    result.ok = true;
    result.assetId = resolved.assetId;
    result.createdId = stored.id;
    return result;
}

std::int64_t timelineTicksFromArrangementX(int x, int originX, double pixelsPerSecond) noexcept
{
    if (!(pixelsPerSecond > 0.0) || !std::isfinite(pixelsPerSecond))
        return 0;
    const double seconds = static_cast<double>(x - originX) / pixelsPerSecond;
    if (!(seconds > 0.0) || !std::isfinite(seconds))
        return 0;
    return core::secondsToTicks(seconds);
}

core::MusicalTick musicalTicksFromArrangementX(int x,
                                               int originX,
                                               double pixelsPerSecond,
                                               std::int64_t milliBpm) noexcept
{
    if (!(pixelsPerSecond > 0.0) || !std::isfinite(pixelsPerSecond) || !core::isValidMilliBpm(milliBpm))
        return 0;
    const double seconds = static_cast<double>(x - originX) / pixelsPerSecond;
    if (!(seconds > 0.0) || !std::isfinite(seconds))
        return 0;

    const double ticks = seconds * static_cast<double>(milliBpm)
                         * static_cast<double>(core::ticksPerQuarter)
                         / static_cast<double>(core::musicalTickSampleNumerator);
    if (!std::isfinite(ticks) || ticks < 0.0)
        return 0;
    const auto rounded = std::llround(ticks);
    if (rounded < 0)
        return 0;
    if (rounded > core::maxMusicalTick)
        return core::maxMusicalTick;
    return rounded;
}

} // namespace essekstudio::engine
