#pragma once

#include <cstdint>

namespace duct::platform {

/// Process-local identity for a display while it remains connected.
///
/// DisplayId is intentionally non-persistent. Consumers must rebuild their owned display state
/// from Platform::GetDisplays() after topology changes instead of retaining backend pointers.
struct DisplayId {
    std::uint32_t value = 0;

    [[nodiscard]] constexpr bool IsValid() const noexcept { return value != 0; }
    [[nodiscard]] explicit constexpr operator bool() const noexcept { return IsValid(); }

    friend constexpr auto operator==(DisplayId, DisplayId) noexcept -> bool = default;
};

/// Rectangle in virtual-desktop logical coordinates. Origins may be negative; valid snapshots
/// have positive extents.
struct DesktopLogicalRect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    auto operator==(const DesktopLogicalRect&) const noexcept -> bool = default;
};

/// Pointer position in virtual-desktop logical coordinates. Fractional coordinates and negative
/// origins are valid.
struct DesktopLogicalPosition {
    float x = 0.0F;
    float y = 0.0F;

    auto operator==(const DesktopLogicalPosition&) const noexcept -> bool = default;
};

/// Owned display state captured by one Platform::GetDisplays() query.
struct DisplaySnapshot {
    DisplayId id{};
    DesktopLogicalRect bounds{};
    DesktopLogicalRect usableBounds{};
    float dpiScale = 1.0F;
    bool primary = false;

    auto operator==(const DisplaySnapshot&) const noexcept -> bool = default;
};

/// Runtime capabilities of the active SDL video backend for the multi-window contract.
///
/// A false bit is authoritative: callers requiring that operation must fail closed rather than
/// inventing coordinates, identities, or fallback behavior.
struct MultiWindowCapabilities {
    bool topLevelWindows = false;
    bool absoluteWindowPosition = false;
    bool globalMousePosition = false;
    bool hoveredWindowIdentity = false;
    bool crossWindowPointerCapture = false;
    bool relativePointerMode = false;
    bool pointerInputPassthrough = false;
    bool perWindowDpi = false;
    bool utilityWindows = false;
    bool parentWindows = false;
    bool borderlessWindows = false;

    auto operator==(const MultiWindowCapabilities&) const noexcept -> bool = default;
};

} // namespace duct::platform
