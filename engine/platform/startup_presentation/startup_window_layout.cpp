#include "engine/platform/startup_presentation/startup_window_layout.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/startup_presentation/startup_window_internal.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>

namespace duct::startup_presentation::detail {
namespace {

inline constexpr std::uint64_t kDefaultDpi = 96;
inline constexpr std::uint64_t kDesignGridWidth = 16;
inline constexpr std::uint64_t kDesignGridHeight = 9;
inline constexpr std::uint64_t kSafeMarginDip = 32;
inline constexpr std::uint64_t kMaximumDesignGridQ = 200;

template <typename Value>
[[nodiscard]] auto LayoutError(ErrorCode code, std::string message) -> Result<Value> {
    return Result<Value>::Err(code, std::move(message), ErrorSubsystem::Platform);
}

[[nodiscard]] auto RoundDpiScaled(std::uint64_t designValue, std::uint32_t dpi) noexcept
    -> std::uint64_t {
    return (designValue * static_cast<std::uint64_t>(dpi) + (kDefaultDpi / 2U)) / kDefaultDpi;
}

} // namespace

auto ResolveStartupPhysicalLayout(const StartupSplashSpec& spec, StartupMonitorWorkArea workArea,
                                  std::uint32_t dpi) -> Result<StartupPhysicalLayout> {
    auto validation = ValidateStartupSplashSpec(spec);
    if (validation.IsErr()) {
        return Result<StartupPhysicalLayout>::Err(std::move(validation).TakeError());
    }
    if (dpi == 0) {
        return LayoutError<StartupPhysicalLayout>(ErrorCode::InvalidData,
                                                  "Startup monitor DPI must be non-zero");
    }

    const std::int64_t workWidth = static_cast<std::int64_t>(workArea.right) - workArea.left;
    const std::int64_t workHeight = static_cast<std::int64_t>(workArea.bottom) - workArea.top;
    if (workWidth <= 0 || workHeight <= 0) {
        return LayoutError<StartupPhysicalLayout>(
            ErrorCode::InvalidData, "Startup monitor work area must have positive physical extent");
    }

    const std::uint64_t margin = RoundDpiScaled(kSafeMarginDip, dpi);
    const std::int64_t availableWidth = workWidth - static_cast<std::int64_t>(margin * 2U);
    const std::int64_t availableHeight = workHeight - static_cast<std::int64_t>(margin * 2U);
    if (availableWidth <= 0 || availableHeight <= 0) {
        return LayoutError<StartupPhysicalLayout>(
            ErrorCode::PlatformFailure,
            "Startup monitor work area cannot fit the required DPI-scaled safety margin");
    }

    const std::uint64_t preferredQ = RoundDpiScaled(kStartupBaseDesignGridQ, dpi);
    const std::uint64_t fitQ =
        std::min(static_cast<std::uint64_t>(availableWidth) / kDesignGridWidth,
                 static_cast<std::uint64_t>(availableHeight) / kDesignGridHeight);
    // Integer-only form of the 70% work-area cap.
    const std::uint64_t smallQ = std::min((7U * static_cast<std::uint64_t>(workWidth)) / 160U,
                                          (7U * static_cast<std::uint64_t>(workHeight)) / 90U);
    const std::uint64_t q = std::min({preferredQ, fitQ, smallQ, kMaximumDesignGridQ});
    if (fitQ == 0 || q == 0) {
        return LayoutError<StartupPhysicalLayout>(
            ErrorCode::PlatformFailure,
            "Startup monitor work area cannot fit a non-empty 16:9 presentation");
    }

    const std::uint64_t requiredScalePercent =
        (q * 100U + kStartupBaseDesignGridQ - 1U) / kStartupBaseDesignGridQ;
    const auto selected = std::find_if(
        spec.assets.backgrounds.begin(), spec.assets.backgrounds.end(),
        [requiredScalePercent](const StartupImageVariant& variant) {
            return static_cast<std::uint64_t>(variant.scalePercent) >= requiredScalePercent;
        });
    if (selected == spec.assets.backgrounds.end()) {
        return LayoutError<StartupPhysicalLayout>(
            ErrorCode::InvalidData,
            "Startup background catalog has no tier large enough for the physical client size");
    }

    const std::uint64_t clientWidth = kDesignGridWidth * q;
    const std::uint64_t clientHeight = kDesignGridHeight * q;
    if (clientWidth > selected->expectedPixels.width ||
        clientHeight > selected->expectedPixels.height ||
        clientWidth > std::numeric_limits<std::uint32_t>::max() ||
        clientHeight > std::numeric_limits<std::uint32_t>::max()) {
        return LayoutError<StartupPhysicalLayout>(
            ErrorCode::InvalidData,
            "Selected startup background tier cannot cover the resolved physical client size");
    }

    const std::int64_t windowLeft = static_cast<std::int64_t>(workArea.left) +
                                    (workWidth - static_cast<std::int64_t>(clientWidth)) / 2;
    const std::int64_t windowTop = static_cast<std::int64_t>(workArea.top) +
                                   (workHeight - static_cast<std::int64_t>(clientHeight)) / 2;
    if (windowLeft < std::numeric_limits<std::int32_t>::min() ||
        windowLeft > std::numeric_limits<std::int32_t>::max() ||
        windowTop < std::numeric_limits<std::int32_t>::min() ||
        windowTop > std::numeric_limits<std::int32_t>::max()) {
        return LayoutError<StartupPhysicalLayout>(
            ErrorCode::PlatformFailure,
            "Resolved startup window origin is outside the physical desktop coordinate range");
    }

    return Result<StartupPhysicalLayout>::Ok(StartupPhysicalLayout{
        .windowLeft = static_cast<std::int32_t>(windowLeft),
        .windowTop = static_cast<std::int32_t>(windowTop),
        .clientSize = PixelSize{.width = static_cast<std::uint32_t>(clientWidth),
                                .height = static_cast<std::uint32_t>(clientHeight)},
        .designScaleGridQ = static_cast<std::uint32_t>(q),
        .backgroundScalePercent = selected->scalePercent,
    });
}

auto TransformStartupDipRect(const DipRect& rect, const StartupPhysicalLayout& layout) noexcept
    -> StartupPhysicalRect {
    const float scale =
        static_cast<float>(layout.designScaleGridQ) / static_cast<float>(kStartupBaseDesignGridQ);
    return StartupPhysicalRect{
        .x = rect.x * scale,
        .y = rect.y * scale,
        .width = rect.width * scale,
        .height = rect.height * scale,
    };
}

auto ResolveStartupClientHitRegion(const StartupSplashLayout& designLayout,
                                   const StartupPhysicalLayout& physicalLayout,
                                   std::int32_t clientX, std::int32_t clientY) noexcept
    -> StartupClientHitRegion {
    if (clientX < 0 || clientY < 0 ||
        static_cast<std::uint32_t>(clientX) >= physicalLayout.clientSize.width ||
        static_cast<std::uint32_t>(clientY) >= physicalLayout.clientSize.height) {
        return StartupClientHitRegion::OutsideClient;
    }

    const std::array<const DipRect*, 6> overlaySlots = {
        &designLayout.brand,  &designLayout.action,  &designLayout.subject,
        &designLayout.status, &designLayout.version, &designLayout.progress,
    };
    const float pointX = static_cast<float>(clientX);
    const float pointY = static_cast<float>(clientY);
    for (const DipRect* slot : overlaySlots) {
        const StartupPhysicalRect physical = TransformStartupDipRect(*slot, physicalLayout);
        if (pointX >= physical.x && pointX < physical.x + physical.width && pointY >= physical.y &&
            pointY < physical.y + physical.height) {
            return StartupClientHitRegion::Overlay;
        }
    }
    return StartupClientHitRegion::BackgroundDrag;
}

auto ResolveStartupMovedLayout(const StartupPhysicalLayout& currentLayout,
                               const StartupPhysicalLayout& targetPolicyLayout,
                               std::int32_t nativeWindowLeft, std::int32_t nativeWindowTop,
                               PixelSize nativeClientSize) -> Result<StartupMovedLayoutDecision> {
    if (currentLayout.clientSize.width == 0 || currentLayout.clientSize.height == 0 ||
        targetPolicyLayout.clientSize.width == 0 || targetPolicyLayout.clientSize.height == 0 ||
        currentLayout.designScaleGridQ == 0 || targetPolicyLayout.designScaleGridQ == 0) {
        return LayoutError<StartupMovedLayoutDecision>(
            ErrorCode::InvalidData, "Startup move layout decision received an invalid policy");
    }
    if (nativeClientSize != currentLayout.clientSize) {
        return LayoutError<StartupMovedLayoutDecision>(
            ErrorCode::InvalidState,
            "Native startup move changed the fixed presentation client size");
    }

    const bool sizingPolicyUnchanged =
        currentLayout.clientSize == targetPolicyLayout.clientSize &&
        currentLayout.designScaleGridQ == targetPolicyLayout.designScaleGridQ &&
        currentLayout.backgroundScalePercent == targetPolicyLayout.backgroundScalePercent;
    if (!sizingPolicyUnchanged) {
        return Result<StartupMovedLayoutDecision>::Ok(StartupMovedLayoutDecision{
            .layout = targetPolicyLayout,
            .action = StartupMovedLayoutAction::Reconfigure,
        });
    }

    StartupPhysicalLayout adopted = currentLayout;
    adopted.windowLeft = nativeWindowLeft;
    adopted.windowTop = nativeWindowTop;
    return Result<StartupMovedLayoutDecision>::Ok(StartupMovedLayoutDecision{
        .layout = adopted,
        .action = StartupMovedLayoutAction::AdoptNativeOrigin,
    });
}

} // namespace duct::startup_presentation::detail
