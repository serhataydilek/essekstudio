#pragma once

#include <essekstudio/core/EntityId.h>
#include <essekstudio/core/Mixer.h>
#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/PianoRollSequence.h>
#include <essekstudio/core/Swing.h>
#include <essekstudio/core/Tempo.h>
#include <essekstudio/core/TimelineTime.h>

#include <cstdint>
#include <string>
#include <vector>

namespace essekstudio::core {

inline constexpr int minimumProjectSchemaVersion = 1;
inline constexpr int currentProjectSchemaVersion = 10;
inline constexpr const char* projectFileName = "project.json";
inline constexpr const char* projectDirectoryExtension = ".essekstudio";
inline constexpr const char* projectTempFileName = "project.json.tmp";

inline constexpr double minClipGainDb = -96.0;
inline constexpr double maxClipGainDb = 24.0;
inline constexpr double minClipPan = -1.0;
inline constexpr double maxClipPan = 1.0;
inline constexpr int maxPatternClips = 2048;
inline constexpr std::int64_t maxPatternClipStartStep = 1000000;
inline constexpr std::int64_t maxPatternClipLengthSteps = 1000000;
inline constexpr std::int64_t maxPatternClipEndStep = 2000000;
inline constexpr int maxPianoRollClips = 2048;

struct AudioAsset
{
    EntityId id;
    std::string sourcePath;
    std::string originalFileName;
    double sourceSampleRate {0.0};
    int sourceChannelCount {0};
    std::int64_t sourceFrameCount {0};
    bool missing {false};
};

struct AudioClip
{
    EntityId id;
    EntityId assetId;
    EntityId trackId;
    std::int64_t timelineStartTicks {0};
    std::int64_t sourceOffsetTicks {0};
    std::int64_t durationTicks {0};
    double gainDb {0.0};
    double pan {0.0};
    bool loopEnabled {false};
    std::int64_t loopLengthTicks {0};
    EntityId mixerChannelId;
};

struct AudioTrack
{
    EntityId id;
    std::string name {"Audio 1"};
    std::vector<AudioClip> clips;
};

struct SequencerContents
{
    std::int64_t milliBpm {defaultMilliBpm};
    std::int64_t milliPercent {defaultMilliPercent};
    EntityId selectedPatternId;
    std::vector<Pattern> patterns;
};

// Playlist Pattern clip. Placement is absolute song sixteenth-note steps.
// Interval is half-open: [startStep, startStep + lengthSteps).
struct PatternClip
{
    EntityId id;
    EntityId patternId;
    std::int64_t startStep {0};
    std::int64_t lengthSteps {1};
};

// Playlist Piano Roll clip. Placement is absolute 960-PPQ MusicalTick.
// Interval is half-open: [startTick, startTick + lengthTicks).
// The clip references a sequence; it does not copy notes.
struct PianoRollClip
{
    EntityId id;
    EntityId sequenceId;
    MusicalTick startTick {0};
    MusicalTick lengthTicks {1};
};

struct PlaylistContents
{
    std::vector<PatternClip> patternClips;
    std::vector<PianoRollClip> pianoRollClips;
};

struct PianoRollContents
{
    EntityId selectedSequenceId;
    std::vector<PianoRollSequence> sequences;
};

struct ProjectContents
{
    EntityId id;
    std::string name;
    std::vector<AudioAsset> assets;
    std::vector<AudioTrack> tracks;
    SequencerContents sequencer;
    PlaylistContents playlist;
    PianoRollContents pianoRoll;
    MixerContents mixer;
};

[[nodiscard]] bool isValidClipGainDb(double gainDb) noexcept;
[[nodiscard]] bool isValidClipPan(double pan) noexcept;
[[nodiscard]] float clipGainDbToLinear(double gainDb) noexcept;
void clipBalanceMultipliers(float linearGain, float pan, float& left, float& right) noexcept;
[[nodiscard]] SequencerContents makeDefaultSequencerContents();
[[nodiscard]] PianoRollContents makeDefaultPianoRollContents(const EntityId& mixerChannelId);
[[nodiscard]] void routeLegacySourcesToMixer(ProjectContents& contents, const EntityId& mixerChannelId);
[[nodiscard]] bool isValidPatternClipPlacement(std::int64_t startStep, std::int64_t lengthSteps) noexcept;
[[nodiscard]] bool isValidPianoRollClipPlacement(MusicalTick startTick, MusicalTick lengthTicks) noexcept;
[[nodiscard]] std::string validateProjectContents(const ProjectContents& contents);

class ProjectDocument
{
public:
    ProjectDocument();

    [[nodiscard]] const EntityId& id() const noexcept { return projectId; }
    [[nodiscard]] const std::string& name() const noexcept { return projectName; }
    [[nodiscard]] const std::vector<AudioAsset>& assets() const noexcept { return assetList; }
    [[nodiscard]] const std::vector<AudioTrack>& tracks() const noexcept { return trackList; }
    [[nodiscard]] AudioTrack& primaryTrack();
    [[nodiscard]] const AudioTrack& primaryTrack() const;
    [[nodiscard]] ProjectContents contents() const;

    [[nodiscard]] const Tempo& tempo() const noexcept { return tempoValue; }
    [[nodiscard]] const Swing& swing() const noexcept { return swingValue; }
    [[nodiscard]] const EntityId& selectedPatternId() const noexcept { return selectedId; }
    [[nodiscard]] const std::vector<Pattern>& patterns() const noexcept { return patternList; }
    [[nodiscard]] Pattern* selectedPattern() noexcept;
    [[nodiscard]] const Pattern* selectedPattern() const noexcept;
    [[nodiscard]] Pattern* findPattern(const EntityId& patternId) noexcept;
    [[nodiscard]] const Pattern* findPattern(const EntityId& patternId) const noexcept;
    [[nodiscard]] int indexOfPattern(const EntityId& patternId) const noexcept;

    bool setMilliBpm(std::int64_t milliBpm) noexcept;
    bool setBpm(double bpm) noexcept;
    bool setMilliPercent(std::int64_t milliPercent) noexcept;
    bool setSwingPercent(double percent) noexcept;

    EntityId createPattern();
    bool selectPattern(const EntityId& patternId);
    bool renamePattern(const EntityId& patternId, std::string name);
    EntityId duplicatePattern(const EntityId& patternId);
    bool removePattern(const EntityId& patternId);

    [[nodiscard]] const std::vector<PatternClip>& patternClips() const noexcept { return patternClipList; }
    [[nodiscard]] PatternClip* findPatternClip(const EntityId& clipId) noexcept;
    [[nodiscard]] const PatternClip* findPatternClip(const EntityId& clipId) const noexcept;
    [[nodiscard]] bool patternHasPlaylistClips(const EntityId& patternId) const noexcept;
    EntityId addPatternClip(const EntityId& patternId, std::int64_t startStep, std::int64_t lengthSteps);
    bool removePatternClip(const EntityId& clipId);
    bool movePatternClip(const EntityId& clipId, std::int64_t newStartStep);
    bool resizePatternClip(const EntityId& clipId, std::int64_t newLengthSteps);
    bool setPatternClipPlacement(const EntityId& clipId, std::int64_t newStartStep, std::int64_t newLengthSteps);
    bool setPatternClipPattern(const EntityId& clipId, const EntityId& patternId);

    [[nodiscard]] const EntityId& selectedPianoRollSequenceId() const noexcept { return selectedPianoRollId; }
    [[nodiscard]] const std::vector<PianoRollSequence>& pianoRollSequences() const noexcept { return pianoRollList; }
    [[nodiscard]] PianoRollSequence* selectedPianoRollSequence() noexcept;
    [[nodiscard]] const PianoRollSequence* selectedPianoRollSequence() const noexcept;
    [[nodiscard]] PianoRollSequence* findPianoRollSequence(const EntityId& sequenceId) noexcept;
    [[nodiscard]] const PianoRollSequence* findPianoRollSequence(const EntityId& sequenceId) const noexcept;
    [[nodiscard]] int indexOfPianoRollSequence(const EntityId& sequenceId) const noexcept;

    EntityId createPianoRollSequence();
    bool selectPianoRollSequence(const EntityId& sequenceId);
    bool renamePianoRollSequence(const EntityId& sequenceId, std::string name);
    EntityId duplicatePianoRollSequence(const EntityId& sequenceId);
    bool removePianoRollSequence(const EntityId& sequenceId);

    [[nodiscard]] const std::vector<PianoRollClip>& pianoRollClips() const noexcept { return pianoRollClipList; }
    [[nodiscard]] PianoRollClip* findPianoRollClip(const EntityId& clipId) noexcept;
    [[nodiscard]] const PianoRollClip* findPianoRollClip(const EntityId& clipId) const noexcept;
    [[nodiscard]] bool sequenceHasPianoRollClips(const EntityId& sequenceId) const noexcept;
    EntityId addPianoRollClip(const EntityId& sequenceId, MusicalTick startTick, MusicalTick lengthTicks);
    bool removePianoRollClip(const EntityId& clipId);
    bool movePianoRollClip(const EntityId& clipId, MusicalTick newStartTick);
    bool resizePianoRollClip(const EntityId& clipId, MusicalTick newLengthTicks);
    bool setPianoRollClipPlacement(const EntityId& clipId, MusicalTick newStartTick, MusicalTick newLengthTicks);
    bool setPianoRollClipSequence(const EntityId& clipId, const EntityId& sequenceId);
    EntityId duplicatePianoRollClip(const EntityId& clipId);

    [[nodiscard]] const MixerMaster& mixerMaster() const noexcept { return mixerState.master; }
    [[nodiscard]] const std::vector<MixerChannel>& mixerChannels() const noexcept { return mixerState.channels; }
    [[nodiscard]] const MixerChannel* findMixerChannel(const EntityId& channelId) const noexcept;
    [[nodiscard]] MixerChannel* findMixerChannel(const EntityId& channelId) noexcept;
    [[nodiscard]] int indexOfMixerChannel(const EntityId& channelId) const noexcept;
    [[nodiscard]] EntityId defaultMixerChannelId() const noexcept;
    [[nodiscard]] bool mixerChannelHasSources(const EntityId& channelId) const noexcept;

    EntityId createMixerChannel();
    bool renameMixerChannel(const EntityId& channelId, std::string name);
    bool removeMixerChannel(const EntityId& channelId);
    bool moveMixerChannel(const EntityId& channelId, int newIndex);
    bool setMixerVolume(const EntityId& channelId, std::int32_t milliDb);
    bool setMixerPan(const EntityId& channelId, int panMilli);
    bool setMixerMute(const EntityId& channelId, bool mute);
    bool setMixerSolo(const EntityId& channelId, bool solo);
    bool setMasterVolume(std::int32_t milliDb);
    bool setMasterMute(bool mute);

    [[nodiscard]] const MixerFxSlot* findHostedPluginSlot(const EntityId& slotId) const noexcept;
    [[nodiscard]] const MixerFxSlot* findMixerFxSlot(const EntityId& slotId) const noexcept;
    EntityId addMixerFxSlot(const EntityId& mixerChannelId, MixerFxType type);
    EntityId addMixerFxSlot(const EntityId& mixerChannelId, MixerFxSlot slot);
    EntityId addMasterFxSlot(MixerFxType type);
    EntityId addMasterFxSlot(MixerFxSlot slot);
    bool removeMixerFxSlot(const EntityId& mixerChannelId, const EntityId& slotId);
    bool removeMasterFxSlot(const EntityId& slotId);
    bool setMixerFxBypass(const EntityId& mixerChannelId, const EntityId& slotId, bool bypass);
    bool setMasterFxBypass(const EntityId& slotId, bool bypass);
    bool moveMixerFxSlot(const EntityId& mixerChannelId, const EntityId& slotId, int newIndex);
    bool moveMasterFxSlot(const EntityId& slotId, int newIndex);
    bool setUtilityGainMilliDb(const EntityId& slotId, std::int32_t milliDb);
    bool setHardClipThresholdMilli(const EntityId& slotId, int thresholdMilli);
    bool setMixerFxPluginState(const EntityId& slotId, std::vector<std::uint8_t> pluginState);

    bool setAudioClipMixerChannel(const EntityId& clipId, const EntityId& mixerChannelId);
    bool setPatternChannelMixerChannel(const EntityId& patternId,
                                        const EntityId& channelId,
                                        const EntityId& mixerChannelId);
    bool setPianoRollSequenceMixerChannel(const EntityId& sequenceId, const EntityId& mixerChannelId);

    AudioAsset& addAsset(AudioAsset asset);
    AudioClip& addClip(AudioClip clip);
    bool removeClip(const EntityId& clipId);

    [[nodiscard]] AudioAsset* findAsset(const EntityId& assetId) noexcept;
    [[nodiscard]] const AudioAsset* findAsset(const EntityId& assetId) const noexcept;
    [[nodiscard]] AudioClip* findClip(const EntityId& clipId) noexcept;
    [[nodiscard]] const AudioClip* findClip(const EntityId& clipId) const noexcept;
    [[nodiscard]] AudioClip* firstClip() noexcept;
    [[nodiscard]] const AudioClip* firstClip() const noexcept;

    bool setClipTimelineStart(const EntityId& clipId, std::int64_t ticks);
    bool setClipSourceOffset(const EntityId& clipId, std::int64_t ticks);
    bool setClipDuration(const EntityId& clipId, std::int64_t ticks);
    bool setClipGainDb(const EntityId& clipId, double gainDb);
    bool setClipPan(const EntityId& clipId, double pan);
    bool setClipLoopEnabled(const EntityId& clipId, bool enabled);
    bool setClipLoopLength(const EntityId& clipId, std::int64_t ticks);
    bool markAssetMissing(const EntityId& assetId, bool isMissing);
    void setName(std::string name);
    bool replaceValidated(ProjectContents nextContents, std::string& error);

private:
    [[nodiscard]] std::string unusedPatternName() const;
    [[nodiscard]] std::string unusedDuplicateName(const std::string& sourceName) const;
    [[nodiscard]] bool nameInUse(const std::string& name) const;
    [[nodiscard]] std::string unusedPianoRollName() const;
    [[nodiscard]] std::string unusedPianoRollDuplicateName(const std::string& sourceName) const;
    [[nodiscard]] bool pianoRollNameInUse(const std::string& name) const;
    void applySequencer(SequencerContents sequencer);
    void applyPlaylist(PlaylistContents playlist);
    void applyPianoRoll(PianoRollContents pianoRoll);
    void applyMixer(MixerContents mixer);

    EntityId projectId;
    std::string projectName {"Untitled"};
    std::vector<AudioAsset> assetList;
    std::vector<AudioTrack> trackList;
    Tempo tempoValue;
    Swing swingValue;
    EntityId selectedId;
    std::vector<Pattern> patternList;
    std::vector<PatternClip> patternClipList;
    EntityId selectedPianoRollId;
    std::vector<PianoRollSequence> pianoRollList;
    std::vector<PianoRollClip> pianoRollClipList;
    MixerContents mixerState;
};

struct ProjectExtentResult
{
    bool ok {false};
    std::int64_t endTicks {0};
    std::string error;
};

[[nodiscard]] ProjectExtentResult projectEndTicks(const ProjectDocument& document);
[[nodiscard]] std::int64_t arrangementEndTicks(const ProjectDocument& document);

}
