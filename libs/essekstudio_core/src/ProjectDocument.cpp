#include <essekstudio/core/ProjectDocument.h>
#include <essekstudio/core/MusicalTime.h>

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

PianoRollContents makeDefaultPianoRollContents(const EntityId& mixerChannelId)
{
    PianoRollContents pianoRoll;
    PianoRollSequence sequence;
    if (!sequence.setName("Piano Roll 1"))
        return {};
    sequence.setMixerChannelId(mixerChannelId);
    pianoRoll.selectedSequenceId = sequence.id();
    pianoRoll.sequences.push_back(std::move(sequence));
    return pianoRoll;
}

void routeLegacySourcesToMixer(ProjectContents& contents, const EntityId& mixerChannelId)
{
    for (auto& track : contents.tracks)
    {
        for (auto& clip : track.clips)
            clip.mixerChannelId = mixerChannelId;
    }

    for (auto& pattern : contents.sequencer.patterns)
    {
        const auto channels = pattern.channels();
        for (const auto& channel : channels)
            pattern.setChannelMixerChannel(channel.id, mixerChannelId);
    }

    for (auto& sequence : contents.pianoRoll.sequences)
        sequence.setMixerChannelId(mixerChannelId);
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

    if (contents.pianoRoll.sequences.empty())
        return "project must contain at least one piano roll sequence";
    if (static_cast<int>(contents.pianoRoll.sequences.size()) > maxProjectPianoRollSequences)
        return "too many piano roll sequences";
    if (contents.pianoRoll.selectedSequenceId.empty())
        return "missing selectedSequenceId";

    std::unordered_set<std::string> sequenceIds;
    std::unordered_set<std::string> noteIds;
    bool selectedSequenceFound = false;
    for (const auto& sequence : contents.pianoRoll.sequences)
    {
        std::string error;
        if (!insertUniqueId(sequenceIds, sequence.id(), "piano roll sequence", error))
            return error;
        if (!isValidSequenceName(sequence.name()))
            return "invalid piano roll sequence name";
        if (!isValidNotePitch(sequence.rootPitch()))
            return "invalid root pitch";
        if (static_cast<int>(sequence.notes().size()) > maxNotesPerSequence)
            return "too many notes";
        if (sequence.id() == contents.pianoRoll.selectedSequenceId)
            selectedSequenceFound = true;

        for (const auto& note : sequence.notes())
        {
            if (!insertUniqueId(noteIds, note.id, "note", error))
                return error;
            if (!isValidNoteSpan(note.startTick, note.lengthTicks)
                || !isValidNotePitch(note.pitch)
                || !isValidNoteVelocity(note.velocity))
            {
                return "invalid piano roll note";
            }
        }
    }

    if (!selectedSequenceFound)
        return "selectedSequenceId does not refer to a piano roll sequence";

    if (static_cast<int>(contents.playlist.pianoRollClips.size()) > maxPianoRollClips)
        return "too many piano roll clips";

    std::unordered_set<std::string> pianoRollClipIds;
    for (const auto& clip : contents.playlist.pianoRollClips)
    {
        std::string error;
        if (!insertUniqueId(pianoRollClipIds, clip.id, "piano roll clip", error))
            return error;
        if (clip.sequenceId.empty() || sequenceIds.find(clip.sequenceId.value) == sequenceIds.end())
            return "piano roll clip sequenceId does not refer to a piano roll sequence";
        if (!isValidPianoRollClipPlacement(clip.startTick, clip.lengthTicks))
            return "invalid piano roll clip placement";
    }

    if (static_cast<int>(contents.mixer.channels.size()) < minMixerChannelCount)
        return "project must contain at least one mixer channel";
    if (static_cast<int>(contents.mixer.channels.size()) > maxMixerChannels)
        return "too many mixer channels";
    if (!isValidMixerMilliDb(contents.mixer.master.volumeMilliDb))
        return "invalid master volume";

    std::unordered_set<std::string> mixerIds;
    for (const auto& channel : contents.mixer.channels)
    {
        std::string error;
        if (!insertUniqueId(mixerIds, channel.id, "mixer channel", error))
            return error;
        if (!isValidMixerName(channel.name))
            return "invalid mixer channel name";
        if (!isValidMixerMilliDb(channel.volumeMilliDb))
            return "invalid mixer volume";
        if (!isValidMixerPanMilli(channel.panMilli))
            return "invalid mixer pan";
    }

    std::unordered_set<std::string> fxSlotIds;
    auto validateFxChain = [&](const std::vector<MixerFxSlot>& slots) -> std::string
    {
        if (static_cast<int>(slots.size()) > maxMixerFxSlots)
            return "too many mixer fx slots";
        for (const auto& slot : slots)
        {
            std::string error;
            if (!insertUniqueId(fxSlotIds, slot.id, "mixer fx slot", error))
                return error;
            if (mixerIds.find(slot.id.value) != mixerIds.end())
                return "mixer fx slot id collides with mixer channel id";
            if (!isValidMixerFxSlot(slot) || slot.plugin.role != PluginRole::AudioEffect)
                return "invalid mixer fx slot";
        }
        return {};
    };

    if (const auto error = validateFxChain(contents.mixer.master.fxSlots); !error.empty())
        return error;
    for (const auto& channel : contents.mixer.channels)
    {
        if (const auto error = validateFxChain(channel.fxSlots); !error.empty())
            return error;
    }

    for (const auto& track : contents.tracks)
    {
        for (const auto& clip : track.clips)
        {
            if (!clip.mixerChannelId.empty()
                && mixerIds.find(clip.mixerChannelId.value) == mixerIds.end())
                return "clip mixerChannelId does not refer to a mixer channel";
        }
    }

    for (const auto& pattern : contents.sequencer.patterns)
    {
        for (const auto& channel : pattern.channels())
        {
            if (!channel.mixerChannelId.empty()
                && mixerIds.find(channel.mixerChannelId.value) == mixerIds.end())
            {
                return "pattern channel mixerChannelId does not refer to a mixer channel";
            }
        }
    }

    for (const auto& sequence : contents.pianoRoll.sequences)
    {
        if (sequence.instrument())
        {
            const auto& slot = sequence.instrument()->slot;
            std::string error;
            if (!insertUniqueId(fxSlotIds, slot.id, "instrument", error)) return error;
            if (!isValidMixerFxSlot(slot) || slot.type != MixerFxType::ExternalPlugin
                || slot.plugin.role != PluginRole::Instrument)
                return "invalid instrument slot";
        }
        if (!sequence.mixerChannelId().empty()
            && mixerIds.find(sequence.mixerChannelId().value) == mixerIds.end())
        {
            return "piano roll mixerChannelId does not refer to a mixer channel";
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
    applyMixer(makeDefaultMixerContents());
    applySequencer(makeDefaultSequencerContents());
    applyPianoRoll(makeDefaultPianoRollContents(defaultMixerChannelId()));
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
    playlist.pianoRollClips = pianoRollClipList;
    PianoRollContents pianoRoll;
    pianoRoll.selectedSequenceId = selectedPianoRollId;
    pianoRoll.sequences = pianoRollList;
    return ProjectContents {projectId, projectName, assetList, trackList, std::move(sequencer), std::move(playlist),
                            std::move(pianoRoll), mixerState};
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
    if (clip.mixerChannelId.empty())
        clip.mixerChannelId = defaultMixerChannelId();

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
    applyPianoRoll(std::move(nextContents.pianoRoll));
    applyMixer(std::move(nextContents.mixer));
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
    pianoRollClipList = std::move(playlist.pianoRollClips);
}

void ProjectDocument::applyPianoRoll(PianoRollContents pianoRoll)
{
    selectedPianoRollId = std::move(pianoRoll.selectedSequenceId);
    pianoRollList = std::move(pianoRoll.sequences);
}

void ProjectDocument::applyMixer(MixerContents mixer)
{
    mixerState = std::move(mixer);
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

bool isValidPianoRollClipPlacement(MusicalTick startTick, MusicalTick lengthTicks) noexcept
{
    return isValidNoteSpan(startTick, lengthTicks);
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

PianoRollClip* ProjectDocument::findPianoRollClip(const EntityId& clipId) noexcept
{
    if (clipId.empty())
        return nullptr;
    for (auto& clip : pianoRollClipList)
    {
        if (clip.id == clipId)
            return &clip;
    }
    return nullptr;
}

const PianoRollClip* ProjectDocument::findPianoRollClip(const EntityId& clipId) const noexcept
{
    return const_cast<ProjectDocument*>(this)->findPianoRollClip(clipId);
}

bool ProjectDocument::sequenceHasPianoRollClips(const EntityId& sequenceId) const noexcept
{
    if (sequenceId.empty())
        return false;
    for (const auto& clip : pianoRollClipList)
    {
        if (clip.sequenceId == sequenceId)
            return true;
    }
    return false;
}

EntityId ProjectDocument::addPianoRollClip(const EntityId& sequenceId, MusicalTick startTick, MusicalTick lengthTicks)
{
    if (findPianoRollSequence(sequenceId) == nullptr)
        return {};
    if (!isValidPianoRollClipPlacement(startTick, lengthTicks))
        return {};
    if (static_cast<int>(pianoRollClipList.size()) >= maxPianoRollClips)
        return {};

    PianoRollClip clip;
    clip.id = makeEntityId();
    clip.sequenceId = sequenceId;
    clip.startTick = startTick;
    clip.lengthTicks = lengthTicks;
    pianoRollClipList.push_back(std::move(clip));
    return pianoRollClipList.back().id;
}

bool ProjectDocument::removePianoRollClip(const EntityId& clipId)
{
    for (auto it = pianoRollClipList.begin(); it != pianoRollClipList.end(); ++it)
    {
        if (it->id == clipId)
        {
            pianoRollClipList.erase(it);
            return true;
        }
    }
    return false;
}

bool ProjectDocument::movePianoRollClip(const EntityId& clipId, MusicalTick newStartTick)
{
    auto* clip = findPianoRollClip(clipId);
    if (clip == nullptr || !isValidPianoRollClipPlacement(newStartTick, clip->lengthTicks))
        return false;
    clip->startTick = newStartTick;
    return true;
}

bool ProjectDocument::resizePianoRollClip(const EntityId& clipId, MusicalTick newLengthTicks)
{
    auto* clip = findPianoRollClip(clipId);
    if (clip == nullptr || !isValidPianoRollClipPlacement(clip->startTick, newLengthTicks))
        return false;
    clip->lengthTicks = newLengthTicks;
    return true;
}

bool ProjectDocument::setPianoRollClipPlacement(const EntityId& clipId,
                                              MusicalTick newStartTick,
                                              MusicalTick newLengthTicks)
{
    auto* clip = findPianoRollClip(clipId);
    if (clip == nullptr || !isValidPianoRollClipPlacement(newStartTick, newLengthTicks))
        return false;
    clip->startTick = newStartTick;
    clip->lengthTicks = newLengthTicks;
    return true;
}

bool ProjectDocument::setPianoRollClipSequence(const EntityId& clipId, const EntityId& sequenceId)
{
    auto* clip = findPianoRollClip(clipId);
    if (clip == nullptr || findPianoRollSequence(sequenceId) == nullptr)
        return false;
    clip->sequenceId = sequenceId;
    return true;
}

EntityId ProjectDocument::duplicatePianoRollClip(const EntityId& clipId)
{
    const auto* source = findPianoRollClip(clipId);
    if (source == nullptr || static_cast<int>(pianoRollClipList.size()) >= maxPianoRollClips)
        return {};

    PianoRollClip copy;
    copy.id = makeEntityId();
    copy.sequenceId = source->sequenceId;
    copy.startTick = source->startTick;
    copy.lengthTicks = source->lengthTicks;
    pianoRollClipList.push_back(std::move(copy));
    return pianoRollClipList.back().id;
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

PianoRollSequence* ProjectDocument::findPianoRollSequence(const EntityId& sequenceId) noexcept
{
    if (sequenceId.empty())
        return nullptr;
    for (auto& sequence : pianoRollList)
    {
        if (sequence.id() == sequenceId)
            return &sequence;
    }
    return nullptr;
}

const PianoRollSequence* ProjectDocument::findPianoRollSequence(const EntityId& sequenceId) const noexcept
{
    return const_cast<ProjectDocument*>(this)->findPianoRollSequence(sequenceId);
}

int ProjectDocument::indexOfPianoRollSequence(const EntityId& sequenceId) const noexcept
{
    for (int i = 0; i < static_cast<int>(pianoRollList.size()); ++i)
    {
        if (pianoRollList[static_cast<std::size_t>(i)].id() == sequenceId)
            return i;
    }
    return -1;
}

PianoRollSequence* ProjectDocument::selectedPianoRollSequence() noexcept
{
    auto* selected = findPianoRollSequence(selectedPianoRollId);
    if (selected != nullptr)
        return selected;
    return pianoRollList.empty() ? nullptr : &pianoRollList.front();
}

const PianoRollSequence* ProjectDocument::selectedPianoRollSequence() const noexcept
{
    return const_cast<ProjectDocument*>(this)->selectedPianoRollSequence();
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

bool ProjectDocument::pianoRollNameInUse(const std::string& name) const
{
    for (const auto& sequence : pianoRollList)
    {
        if (sequence.name() == name)
            return true;
    }
    return false;
}

std::string ProjectDocument::unusedPianoRollName() const
{
    for (int n = 1; n < 100000; ++n)
    {
        auto name = std::string("Piano Roll ") + std::to_string(n);
        if (name.size() > static_cast<std::size_t>(maxSequenceNameBytes))
            break;
        if (!pianoRollNameInUse(name))
            return name;
    }
    return {};
}

std::string ProjectDocument::unusedPianoRollDuplicateName(const std::string& sourceName) const
{
    const auto base = sourceName + " Copy";
    if (base.size() <= static_cast<std::size_t>(maxSequenceNameBytes) && !pianoRollNameInUse(base))
        return base;

    for (int n = 2; n < 100000; ++n)
    {
        auto name = base + " " + std::to_string(n);
        if (name.size() > static_cast<std::size_t>(maxSequenceNameBytes))
            break;
        if (!pianoRollNameInUse(name))
            return name;
    }

    return unusedPianoRollName();
}

EntityId ProjectDocument::createPianoRollSequence()
{
    if (static_cast<int>(pianoRollList.size()) >= maxProjectPianoRollSequences)
        return {};

    const auto name = unusedPianoRollName();
    if (name.empty())
        return {};

    PianoRollSequence sequence;
    if (!sequence.setName(name))
        return {};
    sequence.setMixerChannelId(defaultMixerChannelId());
    selectedPianoRollId = sequence.id();
    pianoRollList.push_back(std::move(sequence));
    return selectedPianoRollId;
}

bool ProjectDocument::selectPianoRollSequence(const EntityId& sequenceId)
{
    if (findPianoRollSequence(sequenceId) == nullptr)
        return false;
    selectedPianoRollId = sequenceId;
    return true;
}

bool ProjectDocument::renamePianoRollSequence(const EntityId& sequenceId, std::string name)
{
    auto* sequence = findPianoRollSequence(sequenceId);
    if (sequence == nullptr)
        return false;
    return sequence->setName(std::move(name));
}

EntityId ProjectDocument::duplicatePianoRollSequence(const EntityId& sequenceId)
{
    const auto* source = findPianoRollSequence(sequenceId);
    if (source == nullptr || static_cast<int>(pianoRollList.size()) >= maxProjectPianoRollSequences)
        return {};

    const auto name = unusedPianoRollDuplicateName(source->name());
    if (name.empty())
        return {};

    PianoRollSequence copy = *source;
    copy.assignFreshIdentities();
    if (!copy.setName(name))
        return {};
    selectedPianoRollId = copy.id();
    pianoRollList.push_back(std::move(copy));
    return selectedPianoRollId;
}

bool ProjectDocument::removePianoRollSequence(const EntityId& sequenceId)
{
    const auto index = indexOfPianoRollSequence(sequenceId);
    if (index < 0 || pianoRollList.size() <= 1)
        return false;
    if (sequenceHasPianoRollClips(sequenceId))
        return false;

    const bool wasSelected = sequenceId == selectedPianoRollId;
    pianoRollList.erase(pianoRollList.begin() + index);
    if (!wasSelected)
        return true;

    if (index < static_cast<int>(pianoRollList.size()))
        selectedPianoRollId = pianoRollList[static_cast<std::size_t>(index)].id();
    else
        selectedPianoRollId = pianoRollList.back().id();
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
    std::int64_t endTimeline = 0;
    std::int64_t endStep = 0;
    for (const auto& clip : document.patternClips())
    {
        if (!isValidPatternClipPlacement(clip.startStep, clip.lengthSteps))
            continue;
        const auto clipEnd = clip.startStep + clip.lengthSteps;
        if (clipEnd > endStep)
            endStep = clipEnd;
    }
    if (endStep > 0 && endStep <= std::numeric_limits<int>::max())
        endTimeline = patternLengthTicks(1, document.tempo().milliBpm(), static_cast<int>(endStep));

    for (const auto& clip : document.pianoRollClips())
    {
        if (!isValidPianoRollClipPlacement(clip.startTick, clip.lengthTicks))
            continue;
        const auto clipEnd = clip.startTick + clip.lengthTicks;
        const auto timeline = musicalTickToTimelineTicks(clipEnd, document.tempo().milliBpm());
        if (timeline > endTimeline)
            endTimeline = timeline;
    }
    return endTimeline;
}

const MixerChannel* ProjectDocument::findMixerChannel(const EntityId& channelId) const noexcept
{
    if (channelId.empty())
        return nullptr;
    for (const auto& channel : mixerState.channels)
    {
        if (channel.id == channelId)
            return &channel;
    }
    return nullptr;
}

MixerChannel* ProjectDocument::findMixerChannel(const EntityId& channelId) noexcept
{
    return const_cast<MixerChannel*>(static_cast<const ProjectDocument*>(this)->findMixerChannel(channelId));
}

int ProjectDocument::indexOfMixerChannel(const EntityId& channelId) const noexcept
{
    if (channelId.empty())
        return -1;
    for (int i = 0; i < static_cast<int>(mixerState.channels.size()); ++i)
    {
        if (mixerState.channels[static_cast<std::size_t>(i)].id == channelId)
            return i;
    }
    return -1;
}

EntityId ProjectDocument::defaultMixerChannelId() const noexcept
{
    if (mixerState.channels.empty())
        return {};
    return mixerState.channels.front().id;
}

bool ProjectDocument::mixerChannelHasSources(const EntityId& channelId) const noexcept
{
    if (channelId.empty())
        return false;

    for (const auto& track : trackList)
    {
        for (const auto& clip : track.clips)
        {
            if (clip.mixerChannelId == channelId)
                return true;
        }
    }
    for (const auto& pattern : patternList)
    {
        for (const auto& channel : pattern.channels())
        {
            if (channel.mixerChannelId == channelId)
                return true;
        }
    }
    for (const auto& sequence : pianoRollList)
    {
        if (sequence.mixerChannelId() == channelId)
            return true;
    }
    return false;
}

EntityId ProjectDocument::createMixerChannel()
{
    if (static_cast<int>(mixerState.channels.size()) >= maxMixerChannels)
        return {};

    MixerChannel channel;
    channel.id = makeEntityId();
    channel.name = unusedMixerInsertName(mixerState.channels);
    mixerState.channels.push_back(std::move(channel));
    return mixerState.channels.back().id;
}

bool ProjectDocument::renameMixerChannel(const EntityId& channelId, std::string name)
{
    auto* channel = findMixerChannel(channelId);
    if (channel == nullptr)
        return false;
    name = trimMixerName(std::move(name));
    if (!isValidMixerName(name))
        return false;
    channel->name = std::move(name);
    return true;
}

bool ProjectDocument::removeMixerChannel(const EntityId& channelId)
{
    const auto index = indexOfMixerChannel(channelId);
    if (index < 0)
        return false;
    if (static_cast<int>(mixerState.channels.size()) <= minMixerChannelCount)
        return false;
    if (mixerChannelHasSources(channelId))
        return false;

    mixerState.channels.erase(mixerState.channels.begin() + index);
    return true;
}

bool ProjectDocument::moveMixerChannel(const EntityId& channelId, int newIndex)
{
    const auto from = indexOfMixerChannel(channelId);
    if (from < 0 || newIndex < 0 || newIndex >= static_cast<int>(mixerState.channels.size()))
        return false;
    if (from == newIndex)
        return true;

    auto channel = mixerState.channels[static_cast<std::size_t>(from)];
    mixerState.channels.erase(mixerState.channels.begin() + from);
    mixerState.channels.insert(mixerState.channels.begin() + newIndex, std::move(channel));
    return true;
}

bool ProjectDocument::setMixerVolume(const EntityId& channelId, std::int32_t milliDb)
{
    auto* channel = findMixerChannel(channelId);
    if (channel == nullptr || !isValidMixerMilliDb(milliDb))
        return false;
    channel->volumeMilliDb = milliDb;
    return true;
}

bool ProjectDocument::setMixerPan(const EntityId& channelId, int panMilli)
{
    auto* channel = findMixerChannel(channelId);
    if (channel == nullptr || !isValidMixerPanMilli(panMilli))
        return false;
    channel->panMilli = panMilli;
    return true;
}

bool ProjectDocument::setMixerMute(const EntityId& channelId, bool mute)
{
    auto* channel = findMixerChannel(channelId);
    if (channel == nullptr)
        return false;
    channel->mute = mute;
    return true;
}

bool ProjectDocument::setMixerSolo(const EntityId& channelId, bool solo)
{
    auto* channel = findMixerChannel(channelId);
    if (channel == nullptr)
        return false;
    channel->solo = solo;
    return true;
}

bool ProjectDocument::setMasterVolume(std::int32_t milliDb)
{
    if (!isValidMixerMilliDb(milliDb))
        return false;
    mixerState.master.volumeMilliDb = milliDb;
    return true;
}

bool ProjectDocument::setMasterMute(bool mute)
{
    mixerState.master.mute = mute;
    return true;
}

namespace {

[[nodiscard]] int indexOfFxSlot(const std::vector<MixerFxSlot>& slots, const EntityId& slotId) noexcept
{
    if (slotId.empty())
        return -1;
    for (int i = 0; i < static_cast<int>(slots.size()); ++i)
    {
        if (slots[static_cast<std::size_t>(i)].id == slotId)
            return i;
    }
    return -1;
}

MixerFxSlot* findFxSlotIn(std::vector<MixerFxSlot>& slots, const EntityId& slotId) noexcept
{
    const auto index = indexOfFxSlot(slots, slotId);
    if (index < 0)
        return nullptr;
    return &slots[static_cast<std::size_t>(index)];
}

EntityId appendFxSlot(std::vector<MixerFxSlot>& slots, MixerFxType type)
{
    if (!isValidMixerFxType(type) || static_cast<int>(slots.size()) >= maxMixerFxSlots)
        return {};
    slots.push_back(makeDefaultMixerFxSlot(type));
    return slots.back().id;
}

EntityId appendFxSlot(std::vector<MixerFxSlot>& slots, MixerFxSlot slot)
{
    if (static_cast<int>(slots.size()) >= maxMixerFxSlots)
        return {};
    if (slot.id.empty())
        slot.id = makeEntityId();
    if (!isValidMixerFxSlot(slot) || slot.plugin.role != PluginRole::AudioEffect)
        return {};
    slots.push_back(std::move(slot));
    return slots.back().id;
}

bool removeFxSlotAt(std::vector<MixerFxSlot>& slots, const EntityId& slotId)
{
    const auto index = indexOfFxSlot(slots, slotId);
    if (index < 0)
        return false;
    slots.erase(slots.begin() + index);
    return true;
}

bool moveFxSlotAt(std::vector<MixerFxSlot>& slots, const EntityId& slotId, int newIndex)
{
    const auto from = indexOfFxSlot(slots, slotId);
    if (from < 0 || newIndex < 0 || newIndex >= static_cast<int>(slots.size()))
        return false;
    if (from == newIndex)
        return true;
    auto slot = slots[static_cast<std::size_t>(from)];
    slots.erase(slots.begin() + from);
    slots.insert(slots.begin() + newIndex, std::move(slot));
    return true;
}

bool setFxBypassAt(std::vector<MixerFxSlot>& slots, const EntityId& slotId, bool bypass)
{
    auto* slot = findFxSlotIn(slots, slotId);
    if (slot == nullptr)
        return false;
    slot->bypass = bypass;
    return true;
}

} // namespace

const MixerFxSlot* ProjectDocument::findHostedPluginSlot(const EntityId& slotId) const noexcept
{
    for (const auto& sequence : pianoRollList)
        if (sequence.instrument() && sequence.instrument()->slot.id == slotId)
            return &sequence.instrument()->slot;
    return findMixerFxSlot(slotId);
}

const MixerFxSlot* ProjectDocument::findMixerFxSlot(const EntityId& slotId) const noexcept
{
    if (slotId.empty())
        return nullptr;
    for (const auto& slot : mixerState.master.fxSlots)
    {
        if (slot.id == slotId)
            return &slot;
    }
    for (const auto& channel : mixerState.channels)
    {
        for (const auto& slot : channel.fxSlots)
        {
            if (slot.id == slotId)
                return &slot;
        }
    }
    return nullptr;
}

EntityId ProjectDocument::addMixerFxSlot(const EntityId& mixerChannelId, MixerFxType type)
{
    auto* channel = findMixerChannel(mixerChannelId);
    if (channel == nullptr)
        return {};
    return appendFxSlot(channel->fxSlots, type);
}

EntityId ProjectDocument::addMixerFxSlot(const EntityId& mixerChannelId, MixerFxSlot slot)
{
    auto* channel = findMixerChannel(mixerChannelId);
    if (channel == nullptr)
        return {};
    return appendFxSlot(channel->fxSlots, std::move(slot));
}

EntityId ProjectDocument::addMasterFxSlot(MixerFxType type)
{
    return appendFxSlot(mixerState.master.fxSlots, type);
}

EntityId ProjectDocument::addMasterFxSlot(MixerFxSlot slot)
{
    return appendFxSlot(mixerState.master.fxSlots, std::move(slot));
}

bool ProjectDocument::removeMixerFxSlot(const EntityId& mixerChannelId, const EntityId& slotId)
{
    auto* channel = findMixerChannel(mixerChannelId);
    if (channel == nullptr)
        return false;
    return removeFxSlotAt(channel->fxSlots, slotId);
}

bool ProjectDocument::removeMasterFxSlot(const EntityId& slotId)
{
    return removeFxSlotAt(mixerState.master.fxSlots, slotId);
}

bool ProjectDocument::setMixerFxBypass(const EntityId& mixerChannelId, const EntityId& slotId, bool bypass)
{
    auto* channel = findMixerChannel(mixerChannelId);
    if (channel == nullptr)
        return false;
    return setFxBypassAt(channel->fxSlots, slotId, bypass);
}

bool ProjectDocument::setMasterFxBypass(const EntityId& slotId, bool bypass)
{
    return setFxBypassAt(mixerState.master.fxSlots, slotId, bypass);
}

bool ProjectDocument::moveMixerFxSlot(const EntityId& mixerChannelId, const EntityId& slotId, int newIndex)
{
    auto* channel = findMixerChannel(mixerChannelId);
    if (channel == nullptr)
        return false;
    return moveFxSlotAt(channel->fxSlots, slotId, newIndex);
}

bool ProjectDocument::moveMasterFxSlot(const EntityId& slotId, int newIndex)
{
    return moveFxSlotAt(mixerState.master.fxSlots, slotId, newIndex);
}

bool ProjectDocument::setUtilityGainMilliDb(const EntityId& slotId, std::int32_t milliDb)
{
    if (!isValidUtilityGainMilliDb(milliDb))
        return false;

    auto apply = [&](std::vector<MixerFxSlot>& slots) -> bool
    {
        auto* slot = findFxSlotIn(slots, slotId);
        if (slot == nullptr || slot->type != MixerFxType::UtilityGain)
            return false;
        slot->gainMilliDb = milliDb;
        return true;
    };

    if (apply(mixerState.master.fxSlots))
        return true;
    for (auto& channel : mixerState.channels)
    {
        if (apply(channel.fxSlots))
            return true;
    }
    return false;
}

bool ProjectDocument::setHardClipThresholdMilli(const EntityId& slotId, int thresholdMilli)
{
    if (!isValidHardClipThresholdMilli(thresholdMilli))
        return false;

    auto apply = [&](std::vector<MixerFxSlot>& slots) -> bool
    {
        auto* slot = findFxSlotIn(slots, slotId);
        if (slot == nullptr || slot->type != MixerFxType::HardClip)
            return false;
        slot->thresholdMilli = thresholdMilli;
        return true;
    };

    if (apply(mixerState.master.fxSlots))
        return true;
    for (auto& channel : mixerState.channels)
    {
        if (apply(channel.fxSlots))
            return true;
    }
    return false;
}

bool ProjectDocument::setMixerFxPluginState(const EntityId& slotId, std::vector<std::uint8_t> pluginState)
{
    if (pluginState.size() > maxPluginStateBytes) return false;
    for (auto& sequence : pianoRollList)
        if (sequence.instrument() && sequence.instrument()->slot.id == slotId)
        {
            sequence.instrument()->slot.pluginState = std::move(pluginState);
            return true;
        }
    if (pluginState.size() > maxPluginStateBytes)
        return false;

    auto apply = [&](std::vector<MixerFxSlot>& slots) -> bool
    {
        auto* slot = findFxSlotIn(slots, slotId);
        if (slot == nullptr || slot->type != MixerFxType::ExternalPlugin)
            return false;
        slot->pluginState = std::move(pluginState);
        return true;
    };

    if (apply(mixerState.master.fxSlots))
        return true;
    for (auto& channel : mixerState.channels)
    {
        if (apply(channel.fxSlots))
            return true;
    }
    return false;
}

bool ProjectDocument::setAudioClipMixerChannel(const EntityId& clipId, const EntityId& mixerChannelId)
{
    auto* clip = findClip(clipId);
    if (clip == nullptr || findMixerChannel(mixerChannelId) == nullptr)
        return false;
    clip->mixerChannelId = mixerChannelId;
    return true;
}

bool ProjectDocument::setPatternChannelMixerChannel(const EntityId& patternId,
                                                      const EntityId& channelId,
                                                      const EntityId& mixerChannelId)
{
    auto* pattern = findPattern(patternId);
    if (pattern == nullptr || findMixerChannel(mixerChannelId) == nullptr)
        return false;
    return pattern->setChannelMixerChannel(channelId, mixerChannelId);
}

bool ProjectDocument::setPianoRollSequenceMixerChannel(const EntityId& sequenceId, const EntityId& mixerChannelId)
{
    auto* sequence = findPianoRollSequence(sequenceId);
    if (sequence == nullptr || findMixerChannel(mixerChannelId) == nullptr)
        return false;
    sequence->setMixerChannelId(mixerChannelId);
    return true;
}

}
