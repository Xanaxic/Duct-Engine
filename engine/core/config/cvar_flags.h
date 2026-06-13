#pragma once

#include <cstdint>

namespace duct::config {

enum class CVarFlags : std::uint32_t {
    None = 0,
    Archive = 1,
    ReadOnly = 2,
    RequiresRestart = 4,
};

inline constexpr CVarFlags operator|(CVarFlags lhs, CVarFlags rhs) noexcept {
    return static_cast<CVarFlags>(static_cast<std::uint32_t>(lhs) |
                                  static_cast<std::uint32_t>(rhs));
}

inline constexpr CVarFlags operator&(CVarFlags lhs, CVarFlags rhs) noexcept {
    return static_cast<CVarFlags>(static_cast<std::uint32_t>(lhs) &
                                  static_cast<std::uint32_t>(rhs));
}

[[nodiscard]] inline constexpr bool HasFlag(CVarFlags flags, CVarFlags flag) noexcept {
    return (flags & flag) != CVarFlags::None;
}

} // namespace duct::config
