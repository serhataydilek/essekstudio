#pragma once

#include <essekstudio/core/EntityId.h>
#include <essekstudio/core/TimelineTime.h>

#include <cstdint>
#include <string>
#include <vector>

namespace essekstudio::core {

inline constexpr int minimumProjectSchemaVersion = 1;
inline constexpr int currentProjectSchemaVersion = 2;
inline constexpr const char* projectFileName = "project.json";
inline constexpr const char* projectDirectoryExtension = ".essekstudio";
inline constexpr const char* projectTempFileName = "project.json.tmp";

inline constexpr double minClipGainDb = -96.0;
inline constexpr double maxClipGainDb = 24.0;
inline constexpr double minClipPan = -1.0;
inline constexpr double maxClipPan = 1.0;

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
};

struct AudioTrack
{
    EntityId id;
    std::string name {"Audio 1"};
    std::vector<AudioClip> clips;
};

struct ProjectContents
{
    EntityId id;
    std::string name;
    std::vector<AudioAsset> assets;
    std::vector<AudioTrack> tracks;
};

[[nodiscard]] bool isValidClipGainDb(double gainDb) noexcept;
[[nodiscard]] bool isValidClipPan(double pan) noexcept;
[[nodiscard]] float clipGainDbToLinear(double gainDb) noexcept;
void clipBalanceMultipliers(float linearGain, float pan, float& left, float& right) noexcept;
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
    EntityId projectId;
    std::string projectName {"Untitled"};
    std::vector<AudioAsset> assetList;
    std::vector<AudioTrack> trackList;
};

struct ProjectExtentResult
{
    bool ok {false};
    std::int64_t endTicks {0};
    std::string error;
};

[[nodiscard]] ProjectExtentResult projectEndTicks(const ProjectDocument& document);

}
