#include <essekstudio/core/ProjectDocument.h>

#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace essekstudio::core {
namespace {

bool isFiniteNonNegative(double value) noexcept
{
    return std::isfinite(value) && value >= 0.0;
}

bool insertUniqueId(std::unordered_set<std::string>& seen, const EntityId& id, const char* kind, std::string& error)
{
    if (id.empty())
    {
        error = std::string("empty ") + kind + " id";
        return false;
    }

    if (!seen.insert(id.value).second)
    {
        error = std::string("duplicate ") + kind + " id";
        return false;
    }

    return true;
}

[[nodiscard]] std::int64_t roundedAssetRate(double sampleRate) noexcept
{
    if (!(sampleRate > 0.0) || !std::isfinite(sampleRate))
        return 0;

    const auto rounded = std::llround(sampleRate);
    return rounded > 0 ? rounded : 0;
}

} // namespace

bool isValidClipGainDb(double gainDb) noexcept
{
    return std::isfinite(gainDb) && gainDb >= minClipGainDb && gainDb <= maxClipGainDb;
}

bool isValidClipPan(double pan) noexcept
{
    return std::isfinite(pan) && pan >= minClipPan && pan <= maxClipPan;
}

float clipGainDbToLinear(double gainDb) noexcept
{
    if (!isValidClipGainDb(gainDb))
        return 0.0f;
    if (gainDb == 0.0)
        return 1.0f;
    return static_cast<float>(std::pow(10.0, gainDb / 20.0));
}

void clipBalanceMultipliers(float linearGain, float pan, float& left, float& right) noexcept
{
    if (pan > 0.0f)
    {
        left = linearGain * (1.0f - pan);
        right = linearGain;
        return;
    }

    left = linearGain;
    right = linearGain * (1.0f + pan);
}

std::string validateProjectContents(const ProjectContents& contents)
{
    if (contents.id.empty())
        return "empty project id";

    if (contents.tracks.empty())
        return "project must contain at least one track";

    std::unordered_set<std::string> assetIds;
    std::unordered_map<std::string, const AudioAsset*> assetsById;
    std::unordered_set<std::string> trackIds;
    std::unordered_set<std::string> clipIds;

    for (const auto& asset : contents.assets)
    {
        std::string error;
        if (!insertUniqueId(assetIds, asset.id, "asset", error))
            return error;
        if (!isFiniteNonNegative(asset.sourceSampleRate))
            return "asset sourceSampleRate must be finite and >= 0";
        if (asset.sourceChannelCount < 0)
            return "asset sourceChannelCount must be >= 0";
        if (asset.sourceFrameCount < 0)
            return "asset sourceFrameCount must be >= 0";
        assetsById.emplace(asset.id.value, &asset);
    }

    for (const auto& track : contents.tracks)
    {
        std::string error;
        if (!insertUniqueId(trackIds, track.id, "track", error))
            return error;

        for (const auto& clip : track.clips)
        {
            if (!insertUniqueId(clipIds, clip.id, "clip", error))
                return error;
            if (clip.assetId.empty() || assetIds.find(clip.assetId.value) == assetIds.end())
                return "clip assetId does not refer to an asset";
            if (clip.trackId != track.id)
                return "clip trackId does not match its track";
            if (clip.timelineStartTicks < 0 || clip.sourceOffsetTicks < 0 || clip.durationTicks < 0)
                return "clip timing must be >= 0";
            if (!isValidClipGainDb(clip.gainDb))
                return "clip gainDb is out of range";
            if (!isValidClipPan(clip.pan))
                return "clip pan is out of range";
            if (clip.loopLengthTicks < 0)
                return "clip loopLengthTicks must be >= 0";

            if (!clip.loopEnabled)
                continue;

            if (clip.loopLengthTicks <= 0)
                return "enabled loop length must be > 0";
            if (clip.loopLengthTicks > (std::numeric_limits<std::int64_t>::max() - clip.sourceOffsetTicks))
                return "clip loop source range overflows";

            const auto* asset = assetsById[clip.assetId.value];
            const auto rate = roundedAssetRate(asset->sourceSampleRate);
            if (asset->sourceFrameCount > 0 && rate > 0)
            {
                const auto assetTicks = samplesToTicks(asset->sourceFrameCount, rate);
                const auto loopEnd = clip.sourceOffsetTicks + clip.loopLengthTicks;
                if (loopEnd > assetTicks)
                    return "loop source range exceeds asset duration";
            }
        }
    }

    return {};
}

ProjectDocument::ProjectDocument()
    : projectId(makeEntityId())
{
    AudioTrack track;
    track.id = makeEntityId();
    track.name = "Audio 1";
    trackList.push_back(std::move(track));
}

AudioTrack& ProjectDocument::primaryTrack()
{
    return trackList.front();
}

const AudioTrack& ProjectDocument::primaryTrack() const
{
    return trackList.front();
}

ProjectContents ProjectDocument::contents() const
{
    return ProjectContents {projectId, projectName, assetList, trackList};
}

AudioAsset& ProjectDocument::addAsset(AudioAsset asset)
{
    if (asset.id.empty())
        asset.id = makeEntityId();

    assetList.push_back(std::move(asset));
    return assetList.back();
}

AudioClip& ProjectDocument::addClip(AudioClip clip)
{
    if (clip.id.empty())
        clip.id = makeEntityId();
    if (clip.trackId.empty())
        clip.trackId = primaryTrack().id;
    if (clip.timelineStartTicks < 0)
        clip.timelineStartTicks = 0;
    if (clip.sourceOffsetTicks < 0)
        clip.sourceOffsetTicks = 0;
    if (clip.durationTicks < 0)
        clip.durationTicks = 0;
    if (!isValidClipGainDb(clip.gainDb))
        clip.gainDb = 0.0;
    if (!isValidClipPan(clip.pan))
        clip.pan = 0.0;
    if (clip.loopLengthTicks < 0)
        clip.loopLengthTicks = 0;
    if (!clip.loopEnabled)
        clip.loopLengthTicks = clip.loopLengthTicks < 0 ? 0 : clip.loopLengthTicks;

    for (auto& existing : trackList)
    {
        if (existing.id == clip.trackId)
        {
            existing.clips.push_back(std::move(clip));
            return existing.clips.back();
        }
    }

    primaryTrack().clips.push_back(std::move(clip));
    return primaryTrack().clips.back();
}

bool ProjectDocument::removeClip(const EntityId& clipId)
{
    for (auto& track : trackList)
    {
        for (auto it = track.clips.begin(); it != track.clips.end(); ++it)
        {
            if (it->id == clipId)
            {
                track.clips.erase(it);
                return true;
            }
        }
    }

    return false;
}

AudioAsset* ProjectDocument::findAsset(const EntityId& assetId) noexcept
{
    for (auto& asset : assetList)
    {
        if (asset.id == assetId)
            return &asset;
    }

    return nullptr;
}

const AudioAsset* ProjectDocument::findAsset(const EntityId& assetId) const noexcept
{
    return const_cast<ProjectDocument*>(this)->findAsset(assetId);
}

AudioClip* ProjectDocument::findClip(const EntityId& clipId) noexcept
{
    for (auto& track : trackList)
    {
        for (auto& clip : track.clips)
        {
            if (clip.id == clipId)
                return &clip;
        }
    }

    return nullptr;
}

const AudioClip* ProjectDocument::findClip(const EntityId& clipId) const noexcept
{
    return const_cast<ProjectDocument*>(this)->findClip(clipId);
}

AudioClip* ProjectDocument::firstClip() noexcept
{
    for (auto& track : trackList)
    {
        if (!track.clips.empty())
            return &track.clips.front();
    }

    return nullptr;
}

const AudioClip* ProjectDocument::firstClip() const noexcept
{
    return const_cast<ProjectDocument*>(this)->firstClip();
}

bool ProjectDocument::setClipTimelineStart(const EntityId& clipId, std::int64_t ticks)
{
    auto* clip = findClip(clipId);
    if (clip == nullptr)
        return false;

    clip->timelineStartTicks = ticks < 0 ? 0 : ticks;
    return true;
}

bool ProjectDocument::setClipSourceOffset(const EntityId& clipId, std::int64_t ticks)
{
    auto* clip = findClip(clipId);
    if (clip == nullptr)
        return false;

    clip->sourceOffsetTicks = ticks < 0 ? 0 : ticks;
    return true;
}

bool ProjectDocument::setClipDuration(const EntityId& clipId, std::int64_t ticks)
{
    auto* clip = findClip(clipId);
    if (clip == nullptr)
        return false;

    clip->durationTicks = ticks < 0 ? 0 : ticks;
    return true;
}

bool ProjectDocument::setClipGainDb(const EntityId& clipId, double gainDb)
{
    auto* clip = findClip(clipId);
    if (clip == nullptr || !isValidClipGainDb(gainDb))
        return false;

    clip->gainDb = gainDb;
    return true;
}

bool ProjectDocument::setClipPan(const EntityId& clipId, double pan)
{
    auto* clip = findClip(clipId);
    if (clip == nullptr || !isValidClipPan(pan))
        return false;

    clip->pan = pan;
    return true;
}

bool ProjectDocument::setClipLoopEnabled(const EntityId& clipId, bool enabled)
{
    auto* clip = findClip(clipId);
    if (clip == nullptr)
        return false;

    clip->loopEnabled = enabled;
    return true;
}

bool ProjectDocument::setClipLoopLength(const EntityId& clipId, std::int64_t ticks)
{
    auto* clip = findClip(clipId);
    if (clip == nullptr)
        return false;

    clip->loopLengthTicks = ticks < 0 ? 0 : ticks;
    return true;
}

bool ProjectDocument::markAssetMissing(const EntityId& assetId, bool isMissing)
{
    auto* asset = findAsset(assetId);
    if (asset == nullptr)
        return false;

    asset->missing = isMissing;
    return true;
}

void ProjectDocument::setName(std::string name)
{
    projectName = std::move(name);
}

bool ProjectDocument::replaceValidated(ProjectContents nextContents, std::string& error)
{
    error = validateProjectContents(nextContents);
    if (!error.empty())
        return false;

    projectId = std::move(nextContents.id);
    projectName = std::move(nextContents.name);
    assetList = std::move(nextContents.assets);
    trackList = std::move(nextContents.tracks);
    return true;
}

ProjectExtentResult projectEndTicks(const ProjectDocument& document)
{
    ProjectExtentResult result;
    std::int64_t end = 0;
    bool anyClip = false;

    for (const auto& track : document.tracks())
    {
        for (const auto& clip : track.clips)
        {
            anyClip = true;
            if (clip.timelineStartTicks < 0 || clip.durationTicks < 0)
            {
                result.error = "Clip timeline range is invalid.";
                return result;
            }

            if (clip.durationTicks > 0
                && clip.timelineStartTicks > (std::numeric_limits<std::int64_t>::max() - clip.durationTicks))
            {
                result.error = "Clip timeline range overflows.";
                return result;
            }

            const auto clipEnd = clip.timelineStartTicks + clip.durationTicks;
            if (clipEnd > end)
                end = clipEnd;
        }
    }

    if (!anyClip || end <= 0)
    {
        result.error = "Project has no duration to export.";
        return result;
    }

    result.ok = true;
    result.endTicks = end;
    return result;
}

}
