#include <essekstudio/core/Pattern.h>
#include <essekstudio/core/ProjectDocument.h>

#include <algorithm>
#include <cctype>
#include <utility>

namespace essekstudio::core {

bool isValidPatternStepCount(int stepCount) noexcept
{
    return stepCount >= minPatternStepCount && stepCount <= maxPatternStepCount;
}

bool isValidStepVelocity(int velocity) noexcept
{
    return velocity >= minStepVelocity && velocity <= maxStepVelocity;
}

float stepVelocityToGain(int velocity) noexcept
{
    if (velocity == defaultStepVelocity)
        return 1.0f;
    if (!isValidStepVelocity(velocity))
        return 0.0f;
    return static_cast<float>(velocity) / static_cast<float>(defaultStepVelocity);
}

std::string trimPatternName(std::string name)
{
    auto isSpace = [](unsigned char ch) { return std::isspace(ch) != 0; };
    while (!name.empty() && isSpace(static_cast<unsigned char>(name.front())))
        name.erase(name.begin());
    while (!name.empty() && isSpace(static_cast<unsigned char>(name.back())))
        name.pop_back();
    return name;
}

bool isValidPatternName(std::string_view name) noexcept
{
    return !name.empty() && name.size() <= static_cast<std::size_t>(maxPatternNameBytes);
}

Pattern::Pattern()
    : patternId(makeEntityId())
{
}

bool Pattern::setName(std::string name)
{
    name = trimPatternName(std::move(name));
    if (!isValidPatternName(name))
        return false;
    patternName = std::move(name);
    return true;
}

bool Pattern::adoptPersisted(EntityId id,
                             std::string name,
                             int stepCount,
                             std::vector<PatternChannel> channels,
                             std::string& error)
{
    if (id.empty())
    {
        error = "empty pattern id";
        return false;
    }

    name = trimPatternName(std::move(name));
    if (!isValidPatternName(name))
    {
        error = "invalid pattern name";
        return false;
    }
    if (!isValidPatternStepCount(stepCount))
    {
        error = "invalid stepCount";
        return false;
    }
    if (static_cast<int>(channels.size()) > maxChannelsPerPattern)
    {
        error = "too many pattern channels";
        return false;
    }

    for (const auto& channel : channels)
    {
        if (channel.id.empty())
        {
            error = "empty channel id";
            return false;
        }
        if (channel.assetId.empty())
        {
            error = "empty channel assetId";
            return false;
        }
        if (static_cast<int>(channel.steps.size()) != stepCount)
        {
            error = "channel step count mismatch";
            return false;
        }
        for (const auto& step : channel.steps)
        {
            if (!isValidStepVelocity(step.velocity))
            {
                error = "invalid velocity";
                return false;
            }
        }
    }

    patternId = std::move(id);
    patternName = std::move(name);
    stepCountValue = stepCount;
    channelList = std::move(channels);
    error.clear();
    return true;
}

void Pattern::assignFreshIdentities()
{
    patternId = makeEntityId();
    for (auto& channel : channelList)
        channel.id = makeEntityId();
}

bool Pattern::isValidStepIndex(int stepIndex) const noexcept
{
    return stepIndex >= 0 && stepIndex < stepCountValue;
}

PatternChannel* Pattern::findChannel(const EntityId& channelId) noexcept
{
    return const_cast<PatternChannel*>(static_cast<const Pattern&>(*this).findChannel(channelId));
}

const PatternChannel* Pattern::findChannel(const EntityId& channelId) const noexcept
{
    if (channelId.empty())
        return nullptr;

    for (const auto& channel : channelList)
    {
        if (channel.id == channelId)
            return &channel;
    }
    return nullptr;
}

int Pattern::indexOfChannel(const EntityId& channelId) const noexcept
{
    if (channelId.empty())
        return -1;

    for (int i = 0; i < static_cast<int>(channelList.size()); ++i)
    {
        if (channelList[static_cast<std::size_t>(i)].id == channelId)
            return i;
    }
    return -1;
}

EntityId Pattern::addChannel(const EntityId& assetId)
{
    return addChannel(assetId, {});
}

EntityId Pattern::addChannel(const EntityId& assetId, const EntityId& mixerChannelId)
{
    if (assetId.empty())
        return {};
    if (static_cast<int>(channelList.size()) >= maxChannelsPerPattern)
        return {};

    PatternChannel channel;
    channel.id = makeEntityId();
    channel.assetId = assetId;
    channel.mixerChannelId = mixerChannelId;
    channel.steps.assign(static_cast<std::size_t>(stepCountValue), PatternStep {});
    channelList.push_back(std::move(channel));
    return channelList.back().id;
}

bool Pattern::setChannelMixerChannel(const EntityId& channelId, const EntityId& mixerChannelId)
{
    auto* channel = findChannel(channelId);
    if (channel == nullptr || mixerChannelId.empty())
        return false;
    channel->mixerChannelId = mixerChannelId;
    return true;
}

bool Pattern::removeChannel(const EntityId& channelId)
{
    const auto index = indexOfChannel(channelId);
    if (index < 0)
        return false;

    channelList.erase(channelList.begin() + index);
    return true;
}

bool Pattern::moveChannel(const EntityId& channelId, int newIndex)
{
    const auto from = indexOfChannel(channelId);
    if (from < 0 || newIndex < 0 || newIndex >= static_cast<int>(channelList.size()))
        return false;
    if (from == newIndex)
        return true;

    if (from < newIndex)
    {
        std::rotate(channelList.begin() + from,
                    channelList.begin() + from + 1,
                    channelList.begin() + newIndex + 1);
    }
    else
    {
        std::rotate(channelList.begin() + newIndex,
                    channelList.begin() + from,
                    channelList.begin() + from + 1);
    }
    return true;
}

bool Pattern::setStep(const EntityId& channelId, int stepIndex, bool active)
{
    auto* channel = findChannel(channelId);
    if (channel == nullptr || !isValidStepIndex(stepIndex))
        return false;
    if (static_cast<int>(channel->steps.size()) != stepCountValue)
        return false;

    channel->steps[static_cast<std::size_t>(stepIndex)].active = active;
    return true;
}

bool Pattern::toggleStep(const EntityId& channelId, int stepIndex)
{
    auto* channel = findChannel(channelId);
    if (channel == nullptr || !isValidStepIndex(stepIndex))
        return false;
    if (static_cast<int>(channel->steps.size()) != stepCountValue)
        return false;

    auto& step = channel->steps[static_cast<std::size_t>(stepIndex)];
    step.active = !step.active;
    return true;
}

bool Pattern::isStepActive(const EntityId& channelId, int stepIndex) const noexcept
{
    const auto* channel = findChannel(channelId);
    if (channel == nullptr || !isValidStepIndex(stepIndex))
        return false;
    if (static_cast<int>(channel->steps.size()) != stepCountValue)
        return false;
    return channel->steps[static_cast<std::size_t>(stepIndex)].active;
}

bool Pattern::setStepVelocity(const EntityId& channelId, int stepIndex, int velocity)
{
    if (!isValidStepVelocity(velocity))
        return false;

    auto* channel = findChannel(channelId);
    if (channel == nullptr || !isValidStepIndex(stepIndex))
        return false;
    if (static_cast<int>(channel->steps.size()) != stepCountValue)
        return false;

    channel->steps[static_cast<std::size_t>(stepIndex)].velocity = velocity;
    return true;
}

int Pattern::stepVelocity(const EntityId& channelId, int stepIndex) const noexcept
{
    const auto* channel = findChannel(channelId);
    if (channel == nullptr || !isValidStepIndex(stepIndex))
        return 0;
    if (static_cast<int>(channel->steps.size()) != stepCountValue)
        return 0;
    return channel->steps[static_cast<std::size_t>(stepIndex)].velocity;
}

bool Pattern::setStepCount(int stepCount)
{
    if (!isValidPatternStepCount(stepCount))
        return false;
    if (stepCount == stepCountValue)
        return true;

    const auto newSize = static_cast<std::size_t>(stepCount);
    for (auto& channel : channelList)
        channel.steps.resize(newSize, PatternStep {});

    stepCountValue = stepCount;
    return true;
}

std::vector<PatternActiveStep> enumerateActiveSteps(const Pattern& pattern)
{
    std::vector<PatternActiveStep> active;
    const auto count = pattern.stepCount();
    for (const auto& channel : pattern.channels())
    {
        const auto limit = std::min(count, static_cast<int>(channel.steps.size()));
        for (int i = 0; i < limit; ++i)
        {
            if (!channel.steps[static_cast<std::size_t>(i)].active)
                continue;

            PatternActiveStep step;
            step.channelId = channel.id;
            step.assetId = channel.assetId;
            step.stepIndex = i;
            step.velocity = channel.steps[static_cast<std::size_t>(i)].velocity;
            active.push_back(std::move(step));
        }
    }
    return active;
}

bool channelAssetMissing(const PatternChannel& channel, const ProjectDocument& document) noexcept
{
    const auto* asset = document.findAsset(channel.assetId);
    return asset == nullptr || asset->missing;
}

std::string channelAssetLabel(const PatternChannel& channel, const ProjectDocument& document)
{
    const auto* asset = document.findAsset(channel.assetId);
    if (asset == nullptr)
        return "missing asset";
    if (asset->originalFileName.empty())
        return asset->missing ? "missing asset" : "audio asset";
    if (asset->missing)
        return asset->originalFileName + " (missing)";
    return asset->originalFileName;
}

std::vector<ChannelRackRowView> describeChannelRack(const Pattern& pattern, const ProjectDocument& document)
{
    std::vector<ChannelRackRowView> rows;
    rows.reserve(pattern.channels().size());
    for (const auto& channel : pattern.channels())
    {
        ChannelRackRowView row;
        row.channelId = channel.id;
        row.assetId = channel.assetId;
        row.label = channelAssetLabel(channel, document);
        row.assetMissing = channelAssetMissing(channel, document);
        row.activeSteps.resize(static_cast<std::size_t>(pattern.stepCount()), false);
        row.velocities.resize(static_cast<std::size_t>(pattern.stepCount()), defaultStepVelocity);
        const auto limit = std::min(pattern.stepCount(), static_cast<int>(channel.steps.size()));
        for (int i = 0; i < limit; ++i)
        {
            row.activeSteps[static_cast<std::size_t>(i)] = channel.steps[static_cast<std::size_t>(i)].active;
            row.velocities[static_cast<std::size_t>(i)] = channel.steps[static_cast<std::size_t>(i)].velocity;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

} // namespace essekstudio::core
