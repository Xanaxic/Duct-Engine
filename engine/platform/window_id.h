#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace duct::platform {

/// Process-local, non-owning identity for a native product window.
///
/// WindowId is deliberately not a persistent identifier. Its generation prevents a released
/// registry slot from aliasing a stale runtime handle.
struct WindowId {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFFU;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;

    [[nodiscard]] constexpr bool IsValid() const noexcept {
        return index != kInvalidIndex && generation != 0;
    }

    [[nodiscard]] explicit constexpr operator bool() const noexcept { return IsValid(); }

    friend constexpr auto operator==(WindowId, WindowId) noexcept -> bool = default;
};

[[nodiscard]] inline auto Hash(WindowId id) noexcept -> std::size_t {
    const auto packed =
        (static_cast<std::uint64_t>(id.generation) << 32U) | static_cast<std::uint64_t>(id.index);
    return std::hash<std::uint64_t>{}(packed);
}

} // namespace duct::platform
