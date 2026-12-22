#include <essekstudio/core/ProjectHistory.h>

#include <cstddef>

namespace essekstudio::core {
namespace {

[[nodiscard]] bool entityEqual(const EntityId& left, const EntityId& right) noexcept
{
    return left == right;
}

[[nodiscard]] bool assetsEqual(const AudioAsset& left, const AudioAsset& right) noexcept
{
    return entityEqual(left.id, right.id)
        && left.sourcePath == right.sourcePath
        && left.originalFileName == right.originalFileName
        && left.sourceSampleRate == right.sourceSampleRate
        && left.sourceChannelCount == right.sourceChannelCount
        && left.sourceFrameCount == right.sourceFrameCount
        && left.missing == right.missing;
}

[[nodiscard]] bool clipsEqual(const AudioClip& left, const AudioClip& right) noexcept
{
    return entityEqual(left.id, right.id)
        && entityEqual(left.assetId, right.assetId)
        && entityEqual(left.trackId, right.trackId)
        && left.timelineStartTicks == right.timelineStartTicks
        && left.sourceOffsetTicks == right.sourceOffsetTicks
        && left.durationTicks == right.durationTicks
        && left.gainDb == right.gainDb
        && left.pan == right.pan
        && left.loopEnabled == right.loopEnabled
        && left.loopLengthTicks == right.loopLengthTicks
        && entityEqual(left.mixerChannelId, right.mixerChannelId);
}

[[nodiscard]] bool tracksEqual(const AudioTrack& left, const AudioTrack& right)
{
    if (!entityEqual(left.id, right.id) || left.name != right.name || left.clips.size() != right.clips.size())
        return false;
    for (std::size_t i = 0; i < left.clips.size(); ++i)
    {
        if (!clipsEqual(left.clips[i], right.clips[i]))
            return false;
    }
    return true;
}

[[nodiscard]] bool stepsEqual(const PatternStep& left, const PatternStep& right) noexcept
{
    return left.active == right.active && left.velocity == right.velocity;
}

[[nodiscard]] bool patternChannelsEqual(const PatternChannel& left, const PatternChannel& right)
{
    if (!entityEqual(left.id, right.id)
        || !entityEqual(left.assetId, right.assetId)
        || !entityEqual(left.mixerChannelId, right.mixerChannelId)
        || left.steps.size() != right.steps.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < left.steps.size(); ++i)
    {
        if (!stepsEqual(left.steps[i], right.steps[i]))
            return false;
    }
    return true;
}

[[nodiscard]] bool patternsEqual(const Pattern& left, const Pattern& right)
{
    if (!entityEqual(left.id(), right.id())
        || left.name() != right.name()
        || left.stepCount() != right.stepCount())
    {
        return false;
    }
    const auto& leftChannels = left.channels();
    const auto& rightChannels = right.channels();
    if (leftChannels.size() != rightChannels.size())
        return false;
    for (std::size_t i = 0; i < leftChannels.size(); ++i)
    {
        if (!patternChannelsEqual(leftChannels[i], rightChannels[i]))
            return false;
    }
    return true;
}

[[nodiscard]] bool patternClipsEqual(const PatternClip& left, const PatternClip& right) noexcept
{
    return entityEqual(left.id, right.id)
        && entityEqual(left.patternId, right.patternId)
        && left.startStep == right.startStep
        && left.lengthSteps == right.lengthSteps;
}

[[nodiscard]] bool notesEqual(const PianoRollNote& left, const PianoRollNote& right) noexcept
{
    return entityEqual(left.id, right.id)
        && left.startTick == right.startTick
        && left.lengthTicks == right.lengthTicks
        && left.pitch == right.pitch
        && left.velocity == right.velocity
        && left.insertionOrder == right.insertionOrder;
}

[[nodiscard]] bool fxSlotsEqual(const MixerFxSlot& left, const MixerFxSlot& right) noexcept;

[[nodiscard]] bool instrumentsEqual(const PianoRollSequence& left, const PianoRollSequence& right) noexcept
{
    const auto& a = left.instrument();
    const auto& b = right.instrument();
    if (a.has_value() != b.has_value())
        return false;
    return !a.has_value() || (fxSlotsEqual(a->slot, b->slot) && a->missing == b->missing);
}

[[nodiscard]] bool sequencesEqual(const PianoRollSequence& left, const PianoRollSequence& right)
{
    if (!entityEqual(left.id(), right.id())
        || left.name() != right.name()
        || !entityEqual(left.assetId(), right.assetId())
        || !entityEqual(left.mixerChannelId(), right.mixerChannelId())
        || left.rootPitch() != right.rootPitch()
        || !instrumentsEqual(left, right))
    {
        return false;
    }
    const auto& leftNotes = left.notes();
    const auto& rightNotes = right.notes();
    if (leftNotes.size() != rightNotes.size())
        return false;
    for (std::size_t i = 0; i < leftNotes.size(); ++i)
    {
        if (!notesEqual(leftNotes[i], rightNotes[i]))
            return false;
    }
    return true;
}

[[nodiscard]] bool pianoRollClipsEqual(const PianoRollClip& left, const PianoRollClip& right) noexcept
{
    return entityEqual(left.id, right.id)
        && entityEqual(left.sequenceId, right.sequenceId)
        && left.startTick == right.startTick
        && left.lengthTicks == right.lengthTicks;
}

[[nodiscard]] bool fxSlotsEqual(const MixerFxSlot& left, const MixerFxSlot& right) noexcept
{
    return entityEqual(left.id, right.id)
        && left.type == right.type
        && left.bypass == right.bypass
        && left.gainMilliDb == right.gainMilliDb
        && left.thresholdMilli == right.thresholdMilli
        && left.plugin.format == right.plugin.format
        && left.plugin.name == right.plugin.name
        && left.plugin.manufacturer == right.plugin.manufacturer
        && left.plugin.uniqueId == right.plugin.uniqueId
        && left.plugin.fileOrIdentifier == right.plugin.fileOrIdentifier
        && left.plugin.identifierString == right.plugin.identifierString
        && left.plugin.version == right.plugin.version
        && left.plugin.descriptiveName == right.plugin.descriptiveName
        && left.pluginState == right.pluginState;
}

[[nodiscard]] bool mixerChannelsEqual(const MixerChannel& left, const MixerChannel& right)
{
    if (!entityEqual(left.id, right.id)
        || left.name != right.name
        || left.volumeMilliDb != right.volumeMilliDb
        || left.panMilli != right.panMilli
        || left.mute != right.mute
        || left.solo != right.solo
        || left.fxSlots.size() != right.fxSlots.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < left.fxSlots.size(); ++i)
    {
        if (!fxSlotsEqual(left.fxSlots[i], right.fxSlots[i]))
            return false;
    }
    return true;
}

[[nodiscard]] bool mixerEqual(const MixerContents& left, const MixerContents& right)
{
    if (left.master.volumeMilliDb != right.master.volumeMilliDb
        || left.master.mute != right.master.mute
        || left.master.fxSlots.size() != right.master.fxSlots.size()
        || left.channels.size() != right.channels.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < left.master.fxSlots.size(); ++i)
    {
        if (!fxSlotsEqual(left.master.fxSlots[i], right.master.fxSlots[i]))
            return false;
    }
    for (std::size_t i = 0; i < left.channels.size(); ++i)
    {
        if (!mixerChannelsEqual(left.channels[i], right.channels[i]))
            return false;
    }
    return true;
}

} // namespace

bool projectContentsEqual(const ProjectContents& left, const ProjectContents& right)
{
    if (!entityEqual(left.id, right.id) || left.name != right.name)
        return false;
    if (left.assets.size() != right.assets.size() || left.tracks.size() != right.tracks.size())
        return false;
    for (std::size_t i = 0; i < left.assets.size(); ++i)
    {
        if (!assetsEqual(left.assets[i], right.assets[i]))
            return false;
    }
    for (std::size_t i = 0; i < left.tracks.size(); ++i)
    {
        if (!tracksEqual(left.tracks[i], right.tracks[i]))
            return false;
    }
    if (left.sequencer.milliBpm != right.sequencer.milliBpm
        || left.sequencer.milliPercent != right.sequencer.milliPercent
        || !entityEqual(left.sequencer.selectedPatternId, right.sequencer.selectedPatternId)
        || left.sequencer.patterns.size() != right.sequencer.patterns.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < left.sequencer.patterns.size(); ++i)
    {
        if (!patternsEqual(left.sequencer.patterns[i], right.sequencer.patterns[i]))
            return false;
    }
    if (left.playlist.patternClips.size() != right.playlist.patternClips.size()
        || left.playlist.pianoRollClips.size() != right.playlist.pianoRollClips.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < left.playlist.patternClips.size(); ++i)
    {
        if (!patternClipsEqual(left.playlist.patternClips[i], right.playlist.patternClips[i]))
            return false;
    }
    for (std::size_t i = 0; i < left.playlist.pianoRollClips.size(); ++i)
    {
        if (!pianoRollClipsEqual(left.playlist.pianoRollClips[i], right.playlist.pianoRollClips[i]))
            return false;
    }
    if (!entityEqual(left.pianoRoll.selectedSequenceId, right.pianoRoll.selectedSequenceId)
        || left.pianoRoll.sequences.size() != right.pianoRoll.sequences.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < left.pianoRoll.sequences.size(); ++i)
    {
        if (!sequencesEqual(left.pianoRoll.sequences[i], right.pianoRoll.sequences[i]))
            return false;
    }
    return mixerEqual(left.mixer, right.mixer);
}

void ProjectHistory::record(std::string name, ProjectContents before, ProjectContents after)
{
    if (projectContentsEqual(before, after))
        return;

    Transaction transaction;
    transaction.id = nextId++;
    transaction.name = std::move(name);
    transaction.before = std::move(before);
    transaction.after = std::move(after);
    undoStack.push_back(std::move(transaction));
    redoStack.clear();
    currentToken = undoStack.back().id;
    discardOldestIfNeeded();
}

bool ProjectHistory::restore(ProjectDocument& document, const ProjectContents& contents)
{
    auto copy = contents;
    std::string error;
    return document.replaceValidated(std::move(copy), error);
}

void ProjectHistory::discardOldestIfNeeded()
{
    while (undoStack.size() > maxUndoTransactions)
        undoStack.pop_front();
}

void ProjectHistory::beginGesture(ProjectDocument& document, std::string name)
{
    if (gestureActiveFlag)
        cancelGesture(document);

    gestureActiveFlag = true;
    gestureName = std::move(name);
    gestureBefore = document.contents();
}

bool ProjectHistory::commitGesture(ProjectDocument& document)
{
    if (!gestureActiveFlag)
        return false;

    auto before = std::move(gestureBefore);
    auto name = std::move(gestureName);
    gestureActiveFlag = false;
    gestureName.clear();
    gestureBefore = {};
    record(std::move(name), std::move(before), document.contents());
    return true;
}

void ProjectHistory::cancelGesture(ProjectDocument& document)
{
    if (!gestureActiveFlag)
        return;

    restore(document, gestureBefore);
    gestureActiveFlag = false;
    gestureName.clear();
    gestureBefore = {};
}

bool ProjectHistory::undo(ProjectDocument& document)
{
    if (gestureActiveFlag)
        cancelGesture(document);
    if (undoStack.empty())
        return false;

    auto transaction = std::move(undoStack.back());
    undoStack.pop_back();
    if (!restore(document, transaction.before))
    {
        undoStack.push_back(std::move(transaction));
        return false;
    }

    currentToken = undoStack.empty() ? 0 : undoStack.back().id;
    redoStack.push_back(std::move(transaction));
    return true;
}

bool ProjectHistory::redo(ProjectDocument& document)
{
    if (gestureActiveFlag)
        cancelGesture(document);
    if (redoStack.empty())
        return false;

    auto transaction = std::move(redoStack.back());
    redoStack.pop_back();
    if (!restore(document, transaction.after))
    {
        redoStack.push_back(std::move(transaction));
        return false;
    }

    currentToken = transaction.id;
    undoStack.push_back(std::move(transaction));
    return true;
}

void ProjectHistory::clear()
{
    undoStack.clear();
    redoStack.clear();
    nextId = 1;
    savedToken = 0;
    currentToken = 0;
    gestureActiveFlag = false;
    gestureName.clear();
    gestureBefore = {};
}

void ProjectHistory::adoptAssetPaths(const ProjectDocument& document,
                                     const std::function<std::string(const std::string&)>& formerPath)
{
    const auto update = [&document, &formerPath](ProjectContents& contents)
    {
        for (auto& asset : contents.assets)
        {
            if (const auto* current = document.findAsset(asset.id))
                asset.sourcePath = current->sourcePath;
            else if (formerPath && !asset.sourcePath.empty())
                asset.sourcePath = formerPath(asset.sourcePath);
        }
    };
    for (auto* stack : {&undoStack, &redoStack})
    {
        for (auto& transaction : *stack)
        {
            update(transaction.before);
            update(transaction.after);
        }
    }
    update(gestureBefore);
}

void ProjectHistory::markSaved()
{
    if (gestureActiveFlag)
        return;
    savedToken = currentToken;
}

void ProjectHistory::markUnsaved()
{
    if (gestureActiveFlag)
        return;
    if (currentToken == savedToken)
        currentToken = nextId++;
}

bool ProjectHistory::isDirty() const noexcept
{
    return gestureActiveFlag || currentToken != savedToken;
}

std::string ProjectHistory::undoLabel() const
{
    if (undoStack.empty())
        return "Undo";
    return "Undo " + undoStack.back().name;
}

std::string ProjectHistory::redoLabel() const
{
    if (redoStack.empty())
        return "Redo";
    return "Redo " + redoStack.back().name;
}

} // namespace essekstudio::core
