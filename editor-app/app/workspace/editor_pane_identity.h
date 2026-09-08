#pragma once

#include "editor_workspace_size.h"

#include <cstdint>
#include <string>

namespace duct::editor {

struct PaneStableKey {
    std::string value{};

    friend auto operator==(const PaneStableKey&, const PaneStableKey&)
        -> bool = default;
};

enum class PaneCategory : std::uint8_t {
    Utility,
    Panel,
};

enum class PaneCapabilities : std::uint8_t {
    None = 0,
    Close = 1U << 0U,
    Tab = 1U << 1U,
    Split = 1U << 2U,
    Float = 1U << 3U,
};

[[nodiscard]] constexpr auto operator|(PaneCapabilities lhs,
                                       PaneCapabilities rhs) noexcept
    -> PaneCapabilities {
    return static_cast<PaneCapabilities>(static_cast<std::uint8_t>(lhs) |
                                               static_cast<std::uint8_t>(rhs));
}

} // namespace duct::editor
