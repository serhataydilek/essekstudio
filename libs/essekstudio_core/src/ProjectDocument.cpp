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

SequencerContents makeDefaultSequencerContents()
{
    SequencerContents sequencer;
    Pattern pattern;
    sequencer.selectedPatternId = pattern.id();
    sequencer.patterns.push_back(std::move(pattern));
    sequencer.milliBpm = defaultMilliBpm;
    sequencer.milliPercent = defaultMilliPercent;
    return sequencer;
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

    if (contents.sequencer.patterns.empty())
        return "project must contain at least one pattern";
    if (static_cast<int>(contents.sequencer.patterns.size()) > maxProjectPatterns)
        return "too many patterns";
    if (!isValidMilliBpm(contents.sequencer.milliBpm))
        return "invalid tempo";
    if (!isValidMilliPercent(contents.sequencer.milliPercent))
        return "invalid swing";
    if (contents.sequencer.selectedPatternId.empty())
        return "missing selectedPatternId";

    std::unordered_set<std::string> patternIds;
    std::unordered_set<std::string> channelIds;
    bool selectedFound = false;
    for (const auto& pattern : contents.sequencer.patterns)
    {
        std::string error;
        if (!insertUniqueId(patternIds, pattern.id(), "pattern", error))
            return error;
        if (!isValidPatternName(pattern.name()))
            return "invalid pattern name";
        if (!isValidPatternStepCount(pattern.stepCount()))
            return "invalid stepCount";
        if (static_cast<int>(pattern.channels().size()) > maxChannelsPerPattern)
            return "too many pattern channels";
        if (pattern.id() == contents.sequencer.selectedPatternId)
            selectedFound = true;

        for (const auto& channel : pattern.channels())
        {
            if (!insertUniqueId(channelIds, channel.id, "channel", error))
                return error;
            if (channel.assetId.empty())
                return "empty channel assetId";
            if (static_cast<int>(channel.steps.size()) != pattern.stepCount())
                return "channel step count mismatch";
            for (const auto& step : channel.steps)
            {
                if (!isValidStepVelocity(step.velocity))
                    return "invalid velocity";
            }
        }
    }

    if (!selectedFound)
        return "selectedPatternId does not refer to a pattern";

    if (static_cast<int>(contents.playlist.patternClips.size()) > maxPatternClips)
        return "too many pattern clips";

    std::unordered_set<std::string> patternClipIds;
    for (const auto& clip : contents.playlist.patternClips)
    {
        std::string error;
        if (!insertUniqueId(patternClipIds, clip.id, "pattern clip", error))
            return error;
        if (clip.patternId.empty() || patternIds.find(clip.patternId.value) == patternIds.end())
            return "pattern clip patternId does not refer to a pattern";
        if (!isValidPatternClipPlacement(clip.startStep, clip.lengthSteps))
            return "invalid pattern clip placement";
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
    applySequencer(makeDefaultSequencerContents());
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
    SequencerContents sequencer;
    sequencer.milliBpm = tempoValue.milliBpm();
    sequencer.milliPercent = swingValue.milliPercent();
    sequencer.selectedPatternId = selectedId;
    sequencer.patterns = patternList;
    PlaylistContents playlist;
    playlist.patternClips = patternClipList;
    return ProjectContents {projectId, projectName, assetList, trackList, std::move(sequencer), std::move(playlist)};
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
    applySequencer(std::move(nextContents.sequencer));
    applyPlaylist(std::move(nextContents.playlist));
    return true;
}

void ProjectDocument::applySequencer(SequencerContents sequencer)
{
    tempoValue.setMilliBpm(sequencer.milliBpm);
    swingValue.setMilliPercent(sequencer.milliPercent);
    selectedId = std::move(sequencer.selectedPatternId);
    patternList = std::move(sequencer.patterns);
}

void ProjectDocument::applyPlaylist(PlaylistContents playlist)
{
    patternClipList = std::move(playlist.patternClips);
}

bool isValidPatternClipPlacement(std::int64_t startStep, std::int64_t lengthSteps) noexcept
{
    if (startStep < 0 || lengthSteps < 1)
        return false;
    if (startStep > maxPatternClipStartStep || lengthSteps > maxPatternClipLengthSteps)
        return false;
    if (lengthSteps > std::numeric_limits<std::int64_t>::max() - startStep)
        return false;
    return startStep + lengthSteps <= maxPatternClipEndStep;
}

PatternClip* ProjectDocument::findPatternClip(const EntityId& clipId) noexcept
{
    if (clipId.empty())
        return nullptr;
    for (auto& clip : patternClipList)
    {
        if (clip.id == clipId)
            return &clip;
    }
    return nullptr;
}

const PatternClip* ProjectDocument::findPatternClip(const EntityId& clipId) const noexcept
{
    return const_cast<ProjectDocument*>(this)->findPatternClip(clipId);
}

bool ProjectDocument::patternHasPlaylistClips(const EntityId& patternId) const noexcept
{
    if (patternId.empty())
        return false;
    for (const auto& clip : patternClipList)
    {
        if (clip.patternId == patternId)
            return true;
    }
    return false;
}

EntityId ProjectDocument::addPatternClip(const EntityId& patternId, std::int64_t startStep, std::int64_t lengthSteps)
{
    if (findPattern(patternId) == nullptr)
        return {};
    if (!isValidPatternClipPlacement(startStep, lengthSteps))
        return {};
    if (static_cast<int>(patternClipList.size()) >= maxPatternClips)
        return {};

    PatternClip clip;
    clip.id = makeEntityId();
    clip.patternId = patternId;
    clip.startStep = startStep;
    clip.lengthSteps = lengthSteps;
    patternClipList.push_back(std::move(clip));
    return patternClipList.back().id;
}

bool ProjectDocument::removePatternClip(const EntityId& clipId)
{
    for (auto it = patternClipList.begin(); it != patternClipList.end(); ++it)
    {
        if (it->id == clipId)
        {
            patternClipList.erase(it);
            return true;
        }
    }
    return false;
}

bool ProjectDocument::movePatternClip(const EntityId& clipId, std::int64_t newStartStep)
{
    auto* clip = findPatternClip(clipId);
    if (clip == nullptr || !isValidPatternClipPlacement(newStartStep, clip->lengthSteps))
        return false;
    clip->startStep = newStartStep;
    return true;
}

bool ProjectDocument::resizePatternClip(const EntityId& clipId, std::int64_t newLengthSteps)
{
    auto* clip = findPatternClip(clipId);
    if (clip == nullptr || !isValidPatternClipPlacement(clip->startStep, newLengthSteps))
        return false;
    clip->lengthSteps = newLengthSteps;
    return true;
}

bool ProjectDocument::setPatternClipPlacement(const EntityId& clipId,
                                              std::int64_t newStartStep,
                                              std::int64_t newLengthSteps)
{
    auto* clip = findPatternClip(clipId);
    if (clip == nullptr || !isValidPatternClipPlacement(newStartStep, newLengthSteps))
        return false;
    clip->startStep = newStartStep;
    clip->lengthSteps = newLengthSteps;
    return true;
}

bool ProjectDocument::setPatternClipPattern(const EntityId& clipId, const EntityId& patternId)
{
    auto* clip = findPatternClip(clipId);
    if (clip == nullptr || findPattern(patternId) == nullptr)
        return false;
    clip->patternId = patternId;
    return true;
}

Pattern* ProjectDocument::findPattern(const EntityId& patternId) noexcept
{
    if (patternId.empty())
        return nullptr;
    for (auto& pattern : patternList)
    {
        if (pattern.id() == patternId)
            return &pattern;
    }
    return nullptr;
}

const Pattern* ProjectDocument::findPattern(const EntityId& patternId) const noexcept
{
    return const_cast<ProjectDocument*>(this)->findPattern(patternId);
}

int ProjectDocument::indexOfPattern(const EntityId& patternId) const noexcept
{
    if (patternId.empty())
        return -1;
    for (int i = 0; i < static_cast<int>(patternList.size()); ++i)
    {
        if (patternList[static_cast<std::size_t>(i)].id() == patternId)
            return i;
    }
    return -1;
}

Pattern* ProjectDocument::selectedPattern() noexcept
{
    auto* selected = findPattern(selectedId);
    if (selected != nullptr)
        return selected;
    return patternList.empty() ? nullptr : &patternList.front();
}

const Pattern* ProjectDocument::selectedPattern() const noexcept
{
    return const_cast<ProjectDocument*>(this)->selectedPattern();
}

bool ProjectDocument::setMilliBpm(std::int64_t milliBpm) noexcept
{
    return tempoValue.setMilliBpm(milliBpm);
}

bool ProjectDocument::setBpm(double bpm) noexcept
{
    return tempoValue.setBpm(bpm);
}

bool ProjectDocument::setMilliPercent(std::int64_t milliPercent) noexcept
{
    return swingValue.setMilliPercent(milliPercent);
}

bool ProjectDocument::setSwingPercent(double percent) noexcept
{
    return swingValue.setPercent(percent);
}

bool ProjectDocument::nameInUse(const std::string& name) const
{
    for (const auto& pattern : patternList)
    {
        if (pattern.name() == name)
            return true;
    }
    return false;
}

std::string ProjectDocument::unusedPatternName() const
{
    for (int n = 1; n < 100000; ++n)
    {
        auto name = std::string("Pattern ") + std::to_string(n);
        if (name.size() > static_cast<std::size_t>(maxPatternNameBytes))
            break;
        if (!nameInUse(name))
            return name;
    }
    return {};
}

std::string ProjectDocument::unusedDuplicateName(const std::string& sourceName) const
{
    const auto base = sourceName + " Copy";
    if (base.size() <= static_cast<std::size_t>(maxPatternNameBytes) && !nameInUse(base))
        return base;

    for (int n = 2; n < 100000; ++n)
    {
        auto name = base + " " + std::to_string(n);
        if (name.size() > static_cast<std::size_t>(maxPatternNameBytes))
            break;
        if (!nameInUse(name))
            return name;
    }

    return unusedPatternName();
}

EntityId ProjectDocument::createPattern()
{
    if (static_cast<int>(patternList.size()) >= maxProjectPatterns)
        return {};

    const auto name = unusedPatternName();
    if (name.empty())
        return {};

    Pattern pattern;
    if (!pattern.setName(name))
        return {};
    selectedId = pattern.id();
    patternList.push_back(std::move(pattern));
    return selectedId;
}

bool ProjectDocument::selectPattern(const EntityId& patternId)
{
    if (findPattern(patternId) == nullptr)
        return false;
    selectedId = patternId;
    return true;
}

bool ProjectDocument::renamePattern(const EntityId& patternId, std::string name)
{
    auto* pattern = findPattern(patternId);
    if (pattern == nullptr)
        return false;
    return pattern->setName(std::move(name));
}

EntityId ProjectDocument::duplicatePattern(const EntityId& patternId)
{
    const auto* source = findPattern(patternId);
    if (source == nullptr || static_cast<int>(patternList.size()) >= maxProjectPatterns)
        return {};

    const auto name = unusedDuplicateName(source->name());
    if (name.empty())
        return {};

    Pattern copy = *source;
    copy.assignFreshIdentities();
    if (!copy.setName(name))
        return {};
    selectedId = copy.id();
    patternList.push_back(std::move(copy));
    return selectedId;
}

bool ProjectDocument::removePattern(const EntityId& patternId)
{
    const auto index = indexOfPattern(patternId);
    if (index < 0 || patternList.size() <= 1)
        return false;
    if (patternHasPlaylistClips(patternId))
        return false;

    const bool wasSelected = patternId == selectedId;
    patternList.erase(patternList.begin() + index);
    if (!wasSelected)
        return true;

    if (index < static_cast<int>(patternList.size()))
        selectedId = patternList[static_cast<std::size_t>(index)].id();
    else
        selectedId = patternList.back().id();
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

std::int64_t arrangementEndTicks(const ProjectDocument& document)
{
    std::int64_t endStep = 0;
    for (const auto& clip : document.patternClips())
    {
        if (!isValidPatternClipPlacement(clip.startStep, clip.lengthSteps))
            continue;
        const auto clipEnd = clip.startStep + clip.lengthSteps;
        if (clipEnd > endStep)
            endStep = clipEnd;
    }
    if (endStep <= 0 || endStep > std::numeric_limits<int>::max())
        return 0;
    return patternLengthTicks(1, document.tempo().milliBpm(), static_cast<int>(endStep));
}

}
