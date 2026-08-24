#pragma once

#include <string_view>

namespace essekstudio::core {

inline constexpr std::string_view applicationName = "essekstudio";
inline constexpr std::string_view bootstrapVersion = "0.1.0";

[[nodiscard]] std::string_view version() noexcept;

}
