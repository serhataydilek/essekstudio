#pragma once

#include <essekstudio/core/EntityId.h>

#include <string>
#include <string_view>
#include <vector>

namespace essekstudio::core {

class ProjectDocument;

inline constexpr int defaultPatternStepCount = 16;
inline constexpr int minPatternStepCount = 1;
inline constexpr int maxPatternStepCount = 64;
inline constexpr int minStepVelocity = 1;
inline constexpr int maxStepVelocity = 127;
inline constexpr int defaultStepVelocity = 127;
inline constexpr int maxPatternNameBytes = 64;
inline constexpr int maxProjectPatterns = 128;
inline constexpr int maxChannelsPerPattern = 64;

[[nodiscard]] bool isValidPatternStepCount(int stepCount) noexcept;
[[nodiscard]] bool isValidStepVelocity(int velocity) noexcept;
[[nodiscard]] float stepVelocityToGain(int velocity) noexcept;
[[nodiscard]] std::string trimPatternName(std::string name);
[[nodiscard]] bool isValidPatternName(std::string_view name) noexcept;

struct PatternStep
{
    bool active {false};
    int velocity {defaultStepVelocity};
};

struct PatternChannel
{
    EntityId id;
    EntityId assetId;
    EntityId mixerChannelId;
    std::vector<PatternStep> steps;
};

struct PatternActiveStep
{
    EntityId channelId;
    EntityId assetId;
    int stepIndex {0};
    int velocity {defaultStepVelocity};
};

struct ChannelRackRowView
{
    EntityId channelId;
    EntityId assetId;
    std::string label;
    bool assetMissing {false};
    std::vector<bool> activeSteps;
    std::vector<int> velocities;
};

// Project Pattern. Identity is EntityId, not the display name or vector index.
// Channel order is vector order. Step indexes are [0, stepCount).
class Pattern
{
public:
    Pattern();

    [[nodiscard]] const EntityId& id() const noexcept { return patternId; }
    [[nodiscard]] const std::string& name() const noexcept { return patternName; }
    [[nodiscard]] int stepCount() const noexcept { return stepCountValue; }
    [[nodiscard]] const std::vector<PatternChannel>& channels() const noexcept { return channelList; }

    // Trims whitespace. Empty or over-long names are rejected; state is unchanged.
    bool setName(std::string name);

    // Empty assetId is rejected. Duplicate assets are allowed as distinct channels.
    // mixerChannelId may be empty until ProjectDocument assigns default routing.
    EntityId addChannel(const EntityId& assetId);
    EntityId addChannel(const EntityId& assetId, const EntityId& mixerChannelId);
    bool setChannelMixerChannel(const EntityId& channelId, const EntityId& mixerChannelId);
    bool removeChannel(const EntityId& channelId);
    bool moveChannel(const EntityId& channelId, int newIndex);

    bool setStep(const EntityId& channelId, int stepIndex, bool active);
    bool toggleStep(const EntityId& channelId, int stepIndex);
    [[nodiscard]] bool isStepActive(const EntityId& channelId, int stepIndex) const noexcept;
    bool setStepVelocity(const EntityId& channelId, int stepIndex, int velocity);
    [[nodiscard]] int stepVelocity(const EntityId& channelId, int stepIndex) const noexcept;

    // Rejects counts outside [minPatternStepCount, maxPatternStepCount].
    // Increase preserves existing steps and appends inactive steps.
    // Decrease keeps [0, newCount) and drops the rest.
    bool setStepCount(int stepCount);

    [[nodiscard]] PatternChannel* findChannel(const EntityId& channelId) noexcept;
    [[nodiscard]] const PatternChannel* findChannel(const EntityId& channelId) const noexcept;
    [[nodiscard]] int indexOfChannel(const EntityId& channelId) const noexcept;

    // Load/duplicate helpers. Reject malformed persisted channel/step state.
    bool adoptPersisted(EntityId id,
                        std::string name,
                        int stepCount,
                        std::vector<PatternChannel> channels,
                        std::string& error);
    void assignFreshIdentities();

private:
    [[nodiscard]] bool isValidStepIndex(int stepIndex) const noexcept;

    EntityId patternId;
    std::string patternName {"Pattern 1"};
    int stepCountValue {defaultPatternStepCount};
    std::vector<PatternChannel> channelList;
};

[[nodiscard]] std::vector<PatternActiveStep> enumerateActiveSteps(const Pattern& pattern);

[[nodiscard]] std::string channelAssetLabel(const PatternChannel& channel, const ProjectDocument& document);
[[nodiscard]] bool channelAssetMissing(const PatternChannel& channel, const ProjectDocument& document) noexcept;
[[nodiscard]] std::vector<ChannelRackRowView> describeChannelRack(const Pattern& pattern,
                                                                  const ProjectDocument& document);

} // namespace essekstudio::core
