#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/startup_presentation/startup_window.h"

#include <cstdint>

namespace duct::startup_presentation::detail {

inline constexpr DipSize kStartupPreferredClientSize{.width = 800.0F, .height = 450.0F};
inline constexpr std::uint32_t kStartupBaseDesignGridQ = 50;

// Physical monitor work area in desktop coordinates. Right and bottom are exclusive, matching the
// Win32 RECT contract; signed coordinates preserve monitors placed left or above the primary.
struct StartupMonitorWorkArea final {
    std::int32_t left = 0;
    std::int32_t top = 0;
    std::int32_t right = 0;
    std::int32_t bottom = 0;

    auto operator==(const StartupMonitorWorkArea&) const noexcept -> bool = default;
};

struct StartupPhysicalRect final {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;

    auto operator==(const StartupPhysicalRect&) const noexcept -> bool = default;
};

// Exact integer result of the startup sizing policy. designScaleGridQ / 50 is the sole transform
// from the frozen 800 x 450 DIP design surface to physical client pixels.
struct StartupPhysicalLayout final {
    std::int32_t windowLeft = 0;
    std::int32_t windowTop = 0;
    PixelSize clientSize{};
    std::uint32_t designScaleGridQ = 0;
    std::uint16_t backgroundScalePercent = 0;

    auto operator==(const StartupPhysicalLayout&) const noexcept -> bool = default;
};

enum class StartupClientHitRegion : std::uint8_t {
    OutsideClient,
    Overlay,
    BackgroundDrag,
};

enum class StartupMovedLayoutAction : std::uint8_t {
    AdoptNativeOrigin,
    Reconfigure,
};

struct StartupMovedLayoutDecision final {
    StartupPhysicalLayout layout{};
    StartupMovedLayoutAction action = StartupMovedLayoutAction::AdoptNativeOrigin;
};

[[nodiscard]] auto ResolveStartupPhysicalLayout(const StartupSplashSpec& spec,
                                                StartupMonitorWorkArea workArea, std::uint32_t dpi)
    -> Result<StartupPhysicalLayout>;

[[nodiscard]] auto TransformStartupDipRect(const DipRect& rect,
                                           const StartupPhysicalLayout& layout) noexcept
    -> StartupPhysicalRect;

[[nodiscard]] auto ResolveStartupClientHitRegion(const StartupSplashLayout& designLayout,
                                                 const StartupPhysicalLayout& physicalLayout,
                                                 std::int32_t clientX,
                                                 std::int32_t clientY) noexcept
    -> StartupClientHitRegion;

[[nodiscard]] auto ResolveStartupMovedLayout(const StartupPhysicalLayout& currentLayout,
                                             const StartupPhysicalLayout& targetPolicyLayout,
                                             std::int32_t nativeWindowLeft,
                                             std::int32_t nativeWindowTop,
                                             PixelSize nativeClientSize)
    -> Result<StartupMovedLayoutDecision>;

} // namespace duct::startup_presentation::detail
