#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/startup_presentation/startup_window.h"

#include <cstdint>

namespace duct::startup_presentation::detail {

inline constexpr DipSize kPreferredClientSize{.width = 800.0F, .height = 450.0F};
inline constexpr std::uint32_t kBaseDesignGridQ = 50;

// Physical monitor work area in desktop coordinates. Right and bottom are exclusive, matching the
// Win32 RECT contract; signed coordinates preserve monitors placed left or above the primary.
struct MonitorWorkArea final {
    std::int32_t left = 0;
    std::int32_t top = 0;
    std::int32_t right = 0;
    std::int32_t bottom = 0;

    auto operator==(const MonitorWorkArea&) const noexcept -> bool = default;
};

struct PhysicalRect final {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;

    auto operator==(const PhysicalRect&) const noexcept -> bool = default;
};

// Exact integer result of the startup sizing policy. designScaleGridQ / 50 is the sole transform
// from the frozen 800 x 450 DIP design surface to physical client pixels.
struct PhysicalLayout final {
    std::int32_t windowLeft = 0;
    std::int32_t windowTop = 0;
    PixelSize clientSize{};
    std::uint32_t designScaleGridQ = 0;
    std::uint16_t backgroundScalePercent = 0;

    auto operator==(const PhysicalLayout&) const noexcept -> bool = default;
};

enum class ClientHitRegion : std::uint8_t {
    OutsideClient,
    Overlay,
    BackgroundDrag,
};

enum class MovedLayoutAction : std::uint8_t {
    AdoptNativeOrigin,
    Reconfigure,
};

struct MovedLayoutDecision final {
    PhysicalLayout layout{};
    MovedLayoutAction action = MovedLayoutAction::AdoptNativeOrigin;
};

[[nodiscard]] auto ResolvePhysicalLayout(const SplashSpec& spec,
                                                MonitorWorkArea workArea, std::uint32_t dpi)
    -> Result<PhysicalLayout>;

[[nodiscard]] auto TransformDipRect(const DipRect& rect,
                                           const PhysicalLayout& layout) noexcept
    -> PhysicalRect;

[[nodiscard]] auto ResolveClientHitRegion(const SplashLayout& designLayout,
                                                 const PhysicalLayout& physicalLayout,
                                                 std::int32_t clientX,
                                                 std::int32_t clientY) noexcept
    -> ClientHitRegion;

[[nodiscard]] auto ResolveMovedLayout(const PhysicalLayout& currentLayout,
                                             const PhysicalLayout& targetPolicyLayout,
                                             std::int32_t nativeWindowLeft,
                                             std::int32_t nativeWindowTop,
                                             PixelSize nativeClientSize)
    -> Result<MovedLayoutDecision>;

} // namespace duct::startup_presentation::detail
