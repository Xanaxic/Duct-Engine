#pragma once

#include <cstdint>
#include <string>

namespace duct::editor {

struct EditorPaneStableKey {
    std::string value;

    friend auto operator==(const EditorPaneStableKey&, const EditorPaneStableKey&)
        -> bool = default;
};

enum class EditorPaneCategory : std::uint8_t {
    Utility,
    Panel,
};

enum class EditorPaneCapabilities : std::uint8_t {
    None = 0,
    Close = 1U << 0U,
    Tab = 1U << 1U,
    Split = 1U << 2U,
    Float = 1U << 3U,
};

[[nodiscard]] constexpr auto operator|(EditorPaneCapabilities lhs,
                                       EditorPaneCapabilities rhs) noexcept
    -> EditorPaneCapabilities {
    return static_cast<EditorPaneCapabilities>(static_cast<std::uint8_t>(lhs) |
                                               static_cast<std::uint8_t>(rhs));
}

struct EditorPaneLogicalExtent {
    float width = 0.0F;
    float height = 0.0F;
};

struct EditorPaneSizeContract {
    EditorPaneLogicalExtent ideal;
    EditorPaneLogicalExtent usableMinimum;
    EditorPaneLogicalExtent emergencyMinimum;
};

} // namespace duct::editor
