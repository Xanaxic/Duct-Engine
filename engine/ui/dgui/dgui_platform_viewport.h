#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/window_id.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace duct::dgui {

// Opaque, process-local identity for the platform viewport that owns a DGUI surface. The numeric
// payload is backend-defined; consumers may compare or persist it only for the current process.
struct DguiPlatformViewportId {
    constexpr DguiPlatformViewportId() noexcept = default;
    explicit constexpr DguiPlatformViewportId(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator<=>(DguiPlatformViewportId,
                                      DguiPlatformViewportId) noexcept = default;

  private:
    std::uint64_t value_ = 0;
};

enum class DguiPlatformViewportKind : std::uint8_t {
    Primary,
    Auxiliary,
};

// Native-free viewport facts projected by the product UI host. WindowId is the only platform
// identity exposed above the backend; no SDL, Dear ImGui, or OS handle crosses this contract.
struct DguiPlatformViewportInfo {
    DguiPlatformViewportId id;
    platform::WindowId windowId;
    DguiPlatformViewportKind kind = DguiPlatformViewportKind::Primary;
    std::uint32_t logicalWidth = 0;
    std::uint32_t logicalHeight = 0;
    float dpiScale = 0.0F;
    bool active = false;
    bool focused = false;
    bool maximized = false;
};

[[nodiscard]] auto ValidateDguiPlatformViewportInfo(const DguiPlatformViewportInfo& info)
    -> Result<void>;

} // namespace duct::dgui

template <> struct std::hash<duct::dgui::DguiPlatformViewportId> {
    [[nodiscard]] auto operator()(duct::dgui::DguiPlatformViewportId id) const noexcept
        -> std::size_t {
        return std::hash<std::uint64_t>{}(id.Value());
    }
};
