#pragma once

#include <cstdint>

namespace duct::ui_runtime {

// Stable Duct-owned texture identity. The backend owns the native resource
// and validates this index/generation pair before binding it for a frame.
// Value zero is reserved and can never describe a live texture.
struct UiTextureHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return index != 0; }

    [[nodiscard]] constexpr auto Pack() const noexcept -> std::uint64_t {
        return (static_cast<std::uint64_t>(generation) << 32) |
               static_cast<std::uint64_t>(index);
    }

    [[nodiscard]] static constexpr auto Unpack(std::uint64_t packed) noexcept -> UiTextureHandle {
        return UiTextureHandle{static_cast<std::uint32_t>(packed & 0xFFFFFFFFu),
                               static_cast<std::uint32_t>(packed >> 32)};
    }

    friend constexpr auto operator==(UiTextureHandle, UiTextureHandle) noexcept -> bool = default;
};

} // namespace duct::ui_runtime
