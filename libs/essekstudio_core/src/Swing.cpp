#include <essekstudio/core/Swing.h>

#include <cmath>

namespace essekstudio::core {

bool isValidMilliPercent(std::int64_t milliPercent) noexcept
{
    return milliPercent >= minMilliPercent && milliPercent <= maxMilliPercent;
}

bool isValidSwingPercent(double percent) noexcept
{
    if (!std::isfinite(percent))
        return false;
    return isValidMilliPercent(percentToMilliPercent(percent));
}

std::int64_t percentToMilliPercent(double percent) noexcept
{
    if (!std::isfinite(percent))
        return 0;
    const auto rounded = std::llround(percent * static_cast<double>(milliPercentPerPercent));
    return rounded < 0 ? 0 : rounded;
}

double milliPercentToPercent(std::int64_t milliPercent) noexcept
{
    if (milliPercent <= 0)
        return 0.0;
    return static_cast<double>(milliPercent) / static_cast<double>(milliPercentPerPercent);
}

bool Swing::setMilliPercent(std::int64_t milliPercent) noexcept
{
    if (!isValidMilliPercent(milliPercent))
        return false;
    milliPercentValue = milliPercent;
    return true;
}

bool Swing::setPercent(double percent) noexcept
{
    return setMilliPercent(percentToMilliPercent(percent));
}

} // namespace essekstudio::core
