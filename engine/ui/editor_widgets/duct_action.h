#pragma once

#include <cstdint>

namespace duct::editor_widgets {

enum class ActionRole : std::uint8_t {
    Primary,
    Secondary,
    Utility,
};

enum class ActionEffect : std::uint8_t {
    Normal,
    DestructiveEntry,
    DestructiveCommit,
};

struct ActionSemantics {
    ActionRole role = ActionRole::Secondary;
    ActionEffect effect = ActionEffect::Normal;
};

[[nodiscard]] constexpr auto IsValid(ActionRole role) noexcept -> bool {
    switch (role) {
    case ActionRole::Primary:
    case ActionRole::Secondary:
    case ActionRole::Utility:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr auto IsValid(ActionEffect effect) noexcept -> bool {
    switch (effect) {
    case ActionEffect::Normal:
    case ActionEffect::DestructiveEntry:
    case ActionEffect::DestructiveCommit:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr auto IsValid(ActionSemantics semantics) noexcept -> bool {
    return IsValid(semantics.role) && IsValid(semantics.effect);
}

} // namespace duct::editor_widgets
