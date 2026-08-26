#pragma once

#include <cstdint>

namespace essekstudio::core {

inline constexpr std::int64_t milliPercentPerPercent = 1000;
inline constexpr std::int64_t defaultMilliPercent = 50000;
inline constexpr std::int64_t minMilliPercent = 50000;
inline constexpr std::int64_t maxMilliPercent = 75000;
inline constexpr std::int64_t swingRatioDenominator = 100000;

[[nodiscard]] bool isValidMilliPercent(std::int64_t milliPercent) noexcept;
[[nodiscard]] bool isValidSwingPercent(double percent) noexcept;
[[nodiscard]] std::int64_t percentToMilliPercent(double percent) noexcept;
[[nodiscard]] double milliPercentToPercent(std::int64_t milliPercent) noexcept;

class Swing
{
public:
    Swing() = default;

    [[nodiscard]] std::int64_t milliPercent() const noexcept { return milliPercentValue; }
    [[nodiscard]] double percent() const noexcept { return milliPercentToPercent(milliPercentValue); }

    bool setMilliPercent(std::int64_t milliPercent) noexcept;
    bool setPercent(double percent) noexcept;

private:
    std::int64_t milliPercentValue {defaultMilliPercent};
};

} // namespace essekstudio::core
