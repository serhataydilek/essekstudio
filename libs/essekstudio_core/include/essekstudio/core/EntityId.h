#pragma once

#include <cstdint>
#include <string>

namespace essekstudio::core {

struct EntityId
{
    std::string value;

    [[nodiscard]] bool empty() const noexcept { return value.empty(); }
};

[[nodiscard]] inline bool operator==(const EntityId& left, const EntityId& right) noexcept
{
    return left.value == right.value;
}

[[nodiscard]] inline bool operator!=(const EntityId& left, const EntityId& right) noexcept
{
    return !(left == right);
}

[[nodiscard]] inline bool operator<(const EntityId& left, const EntityId& right) noexcept
{
    return left.value < right.value;
}

[[nodiscard]] EntityId makeEntityId();

}
