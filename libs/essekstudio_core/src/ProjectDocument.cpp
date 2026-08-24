#include <essekstudio/core/ProjectDocument.h>

namespace essekstudio::core {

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

bool ProjectDocument::markAssetMissing(const EntityId& assetId, bool isMissing)
{
    auto* asset = findAsset(assetId);
    if (asset == nullptr)
        return false;

    asset->missing = isMissing;
    return true;
}

}
