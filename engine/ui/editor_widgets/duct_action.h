#pragma once

#include <cstdint>

namespace duct::editor_widgets {

enum class DuctActionRole : std::uint8_t {
    Primary,
    Secondary,
    Utility,
};

enum class DuctActionEffect : std::uint8_t {
    Normal,
    DestructiveEntry,
    DestructiveCommit,
};

struct DuctActionSemantics {
    DuctActionRole role = DuctActionRole::Secondary;
    DuctActionEffect effect = DuctActionEffect::Normal;
};

[[nodiscard]] constexpr auto IsValid(DuctActionRole role) noexcept -> bool {
    switch (role) {
    case DuctActionRole::Primary:
    case DuctActionRole::Secondary:
    case DuctActionRole::Utility:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr auto IsValid(DuctActionEffect effect) noexcept -> bool {
    switch (effect) {
    case DuctActionEffect::Normal:
    case DuctActionEffect::DestructiveEntry:
    case DuctActionEffect::DestructiveCommit:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr auto IsValid(DuctActionSemantics semantics) noexcept -> bool {
    return IsValid(semantics.role) && IsValid(semantics.effect);
}

} // namespace duct::editor_widgets
