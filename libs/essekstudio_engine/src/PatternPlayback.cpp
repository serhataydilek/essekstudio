#include <essekstudio/engine/PatternPlayback.h>

#include <algorithm>
#include <limits>

namespace essekstudio::engine {
namespace {

[[nodiscard]] bool multiplyChecked(std::int64_t left, std::int64_t right, std::int64_t& out) noexcept
{
    if (left < 0 || right < 0)
        return false;
    if (left != 0 && right > std::numeric_limits<std::int64_t>::max() / left)
        return false;
    out = left * right;
    return true;
}

} // namespace

void compilePreparedPattern(const core::Pattern& pattern,
                            std::int64_t milliBpm,
                            std::int64_t sampleRate,
                            const std::unordered_map<std::string, int>& samplerIndexByAsset,
                            PreparedPattern& out,
                            std::string& warning)
{
    out = PreparedPattern {};
    out.stepCount = pattern.stepCount();
    out.milliBpm = milliBpm;
    out.sampleRate = sampleRate;

    if (!core::isValidMilliBpm(milliBpm) || sampleRate <= 0 || out.stepCount <= 0)
    {
        out.stepCount = 0;
        out.milliBpm = 0;
        out.sampleRate = 0;
        return;
    }

    for (const auto& step : core::enumerateActiveSteps(pattern))
    {
        const auto sourceIt = samplerIndexByAsset.find(step.assetId.value);
        if (sourceIt == samplerIndexByAsset.end())
        {
            warning = "One or more pattern channels are silent because their assets are unavailable.";
            continue;
        }

        const auto channelOrder = pattern.indexOfChannel(step.channelId);
        if (channelOrder < 0)
            continue;

        PreparedPatternEvent event;
        event.stepIndex = step.stepIndex;
        event.sourceIndex = sourceIt->second;
        event.channelOrder = channelOrder;
        out.events.push_back(event);
    }

    std::sort(out.events.begin(), out.events.end(),
              [](const PreparedPatternEvent& left, const PreparedPatternEvent& right)
              {
                  if (left.stepIndex != right.stepIndex)
                      return left.stepIndex < right.stepIndex;
                  if (left.channelOrder != right.channelOrder)
                      return left.channelOrder < right.channelOrder;
                  return left.sourceIndex < right.sourceIndex;
              });
}

std::int64_t preparedPatternEventSample(const PreparedPattern& pattern,
                                        std::int64_t cycleIndex,
                                        int stepIndex) noexcept
{
    if (pattern.stepCount <= 0 || cycleIndex < 0 || stepIndex < 0 || stepIndex >= pattern.stepCount)
        return 0;

    std::int64_t product = 0;
    if (!multiplyChecked(cycleIndex, static_cast<std::int64_t>(pattern.stepCount), product))
        return 0;
    if (product > std::numeric_limits<std::int64_t>::max() - static_cast<std::int64_t>(stepIndex))
        return 0;

    return core::sampleForPatternStep(product + static_cast<std::int64_t>(stepIndex),
                                      pattern.sampleRate,
                                      pattern.milliBpm);
}

} // namespace essekstudio::engine
