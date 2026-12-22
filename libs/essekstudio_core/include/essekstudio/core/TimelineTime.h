#pragma once

#include <concepts>
#include <cstdint>

namespace essekstudio::core {

// Absolute timeline unit: integer ticks at 28,224,000 per second.
// This rate is an integer multiple of 44.1/88.2/176.4 kHz and 48/96/192 kHz,
// so sample conversions at those device rates are exact with 64-bit integer math.
inline constexpr std::int64_t ticksPerSecond = 28'224'000;

[[nodiscard]] std::int64_t secondsToTicks(double seconds) noexcept;
[[nodiscard]] double ticksToSeconds(std::int64_t ticks) noexcept;
[[nodiscard]] std::int64_t samplesToTicks(std::int64_t samples, std::int64_t sampleRate) noexcept;
[[nodiscard]] std::int64_t ticksToSamples(std::int64_t ticks, std::int64_t sampleRate) noexcept;
[[nodiscard]] std::int64_t samplesToTicks(std::int64_t samples, double sampleRate) noexcept;
[[nodiscard]] std::int64_t ticksToSamples(std::int64_t ticks, double sampleRate) noexcept;

// std::int64_t is long long on MSVC but long on 64-bit Linux. Route every other integer
// type to the integer overload so calls such as samplesToTicks(n, 48000LL) are not ambiguous.
template <std::integral Rate>
    requires(!std::same_as<Rate, std::int64_t>)
[[nodiscard]] std::int64_t samplesToTicks(std::int64_t samples, Rate sampleRate) noexcept
{
    return samplesToTicks(samples, static_cast<std::int64_t>(sampleRate));
}

template <std::integral Rate>
    requires(!std::same_as<Rate, std::int64_t>)
[[nodiscard]] std::int64_t ticksToSamples(std::int64_t ticks, Rate sampleRate) noexcept
{
    return ticksToSamples(ticks, static_cast<std::int64_t>(sampleRate));
}

}
