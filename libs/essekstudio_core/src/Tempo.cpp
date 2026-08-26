#include <essekstudio/core/Tempo.h>
#include <essekstudio/core/Swing.h>
#include <essekstudio/core/TimelineTime.h>

#include <cmath>
#include <limits>

namespace essekstudio::core {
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

[[nodiscard]] std::int64_t addChecked(std::int64_t left, std::int64_t right) noexcept
{
    if (right < 0 || left > std::numeric_limits<std::int64_t>::max() - right)
        return -1;
    return left + right;
}

} // namespace

bool isValidMilliBpm(std::int64_t milliBpm) noexcept
{
    return milliBpm >= minMilliBpm && milliBpm <= maxMilliBpm;
}

bool isValidBpm(double bpm) noexcept
{
    if (!std::isfinite(bpm))
        return false;
    const auto milli = bpmToMilliBpm(bpm);
    return isValidMilliBpm(milli);
}

std::int64_t bpmToMilliBpm(double bpm) noexcept
{
    if (!std::isfinite(bpm) || bpm <= 0.0)
        return 0;
    const auto rounded = std::llround(bpm * static_cast<double>(milliBpmPerBpm));
    return rounded < 0 ? 0 : rounded;
}

double milliBpmToBpm(std::int64_t milliBpm) noexcept
{
    if (milliBpm <= 0)
        return 0.0;
    return static_cast<double>(milliBpm) / static_cast<double>(milliBpmPerBpm);
}

std::int64_t sampleForPatternStep(std::int64_t stepOrdinal,
                                  std::int64_t sampleRate,
                                  std::int64_t milliBpm) noexcept
{
    if (stepOrdinal < 0 || sampleRate <= 0 || !isValidMilliBpm(milliBpm))
        return 0;
    if (stepOrdinal == 0)
        return 0;

    std::int64_t nRate = 0;
    if (!multiplyChecked(stepOrdinal, sampleRate, nRate))
        return 0;
    std::int64_t numerator = 0;
    if (!multiplyChecked(nRate, patternStepNumerator, numerator))
        return 0;

    const auto rounding = milliBpm / 2;
    const auto rounded = addChecked(numerator, rounding);
    if (rounded < 0)
        return 0;
    return rounded / milliBpm;
}

std::int64_t sampleForPatternStep(std::int64_t stepOrdinal,
                                  std::int64_t sampleRate,
                                  std::int64_t milliBpm,
                                  std::int64_t milliPercent) noexcept
{
    if (stepOrdinal < 0 || sampleRate <= 0 || !isValidMilliBpm(milliBpm))
        return 0;
    if (!isValidMilliPercent(milliPercent) || milliPercent == defaultMilliPercent || (stepOrdinal % 2) == 0)
        return sampleForPatternStep(stepOrdinal, sampleRate, milliBpm);

    const auto pairOrigin = stepOrdinal - 1;
    std::int64_t twoSwing = 0;
    if (!multiplyChecked(2, milliPercent, twoSwing))
        return 0;
    std::int64_t originScaled = 0;
    if (!multiplyChecked(pairOrigin, swingRatioDenominator, originScaled))
        return 0;
    const auto musicalNumerator = addChecked(originScaled, twoSwing);
    if (musicalNumerator < 0)
        return 0;

    std::int64_t withRate = 0;
    if (!multiplyChecked(musicalNumerator, sampleRate, withRate))
        return 0;
    std::int64_t numerator = 0;
    if (!multiplyChecked(withRate, patternStepNumerator, numerator))
        return 0;

    std::int64_t denom = 0;
    if (!multiplyChecked(swingRatioDenominator, milliBpm, denom) || denom <= 0)
        return 0;
    const auto rounding = denom / 2;
    const auto rounded = addChecked(numerator, rounding);
    if (rounded < 0)
        return 0;
    return rounded / denom;
}

std::int64_t patternStepFloor(std::int64_t sample,
                              std::int64_t sampleRate,
                              std::int64_t milliBpm) noexcept
{
    if (sample <= 0 || sampleRate <= 0 || !isValidMilliBpm(milliBpm))
        return 0;

    std::int64_t sampleMilli = 0;
    if (!multiplyChecked(sample, milliBpm, sampleMilli))
        return 0;
    std::int64_t denom = 0;
    if (!multiplyChecked(sampleRate, patternStepNumerator, denom) || denom <= 0)
        return 0;
    return sampleMilli / denom;
}

std::int64_t patternLengthTicks(int stepCount, std::int64_t milliBpm, int cycles) noexcept
{
    if (stepCount <= 0 || cycles <= 0 || !isValidMilliBpm(milliBpm))
        return 0;

    std::int64_t totalSteps = 0;
    if (!multiplyChecked(static_cast<std::int64_t>(stepCount), static_cast<std::int64_t>(cycles), totalSteps))
        return 0;
    std::int64_t ticksNumerator = 0;
    if (!multiplyChecked(totalSteps, patternStepNumerator, ticksNumerator))
        return 0;
    if (!multiplyChecked(ticksNumerator, ticksPerSecond, ticksNumerator))
        return 0;

    const auto rounding = milliBpm / 2;
    const auto rounded = addChecked(ticksNumerator, rounding);
    if (rounded < 0)
        return 0;
    return rounded / milliBpm;
}

bool Tempo::setMilliBpm(std::int64_t milliBpm) noexcept
{
    if (!isValidMilliBpm(milliBpm))
        return false;
    milliBpmValue = milliBpm;
    return true;
}

bool Tempo::setBpm(double bpm) noexcept
{
    return setMilliBpm(bpmToMilliBpm(bpm));
}

} // namespace essekstudio::core
