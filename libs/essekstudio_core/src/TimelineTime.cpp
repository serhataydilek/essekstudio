#include <essekstudio/core/TimelineTime.h>

#include <cmath>

namespace essekstudio::core {
namespace {

[[nodiscard]] std::int64_t saturateNonNegative(std::int64_t value) noexcept
{
    return value < 0 ? 0 : value;
}

[[nodiscard]] std::int64_t roundedIntegerRate(double sampleRate) noexcept
{
    if (!(sampleRate > 0.0) || !std::isfinite(sampleRate))
        return 0;

    const auto rounded = std::llround(sampleRate);
    return rounded > 0 ? rounded : 0;
}

} // namespace

std::int64_t secondsToTicks(double seconds) noexcept
{
    if (!(seconds > 0.0) || !std::isfinite(seconds))
        return 0;

    const auto ticks = std::llround(seconds * static_cast<double>(ticksPerSecond));
    return ticks < 0 ? 0 : ticks;
}

double ticksToSeconds(std::int64_t ticks) noexcept
{
    if (ticks <= 0)
        return 0.0;

    return static_cast<double>(ticks) / static_cast<double>(ticksPerSecond);
}

std::int64_t samplesToTicks(std::int64_t samples, std::int64_t sampleRate) noexcept
{
    if (samples <= 0 || sampleRate <= 0)
        return 0;

    return saturateNonNegative((samples * ticksPerSecond + sampleRate / 2) / sampleRate);
}

std::int64_t ticksToSamples(std::int64_t ticks, std::int64_t sampleRate) noexcept
{
    if (ticks <= 0 || sampleRate <= 0)
        return 0;

    return saturateNonNegative((ticks * sampleRate + ticksPerSecond / 2) / ticksPerSecond);
}

std::int64_t samplesToTicks(std::int64_t samples, double sampleRate) noexcept
{
    return samplesToTicks(samples, roundedIntegerRate(sampleRate));
}

std::int64_t ticksToSamples(std::int64_t ticks, double sampleRate) noexcept
{
    return ticksToSamples(ticks, roundedIntegerRate(sampleRate));
}

}
