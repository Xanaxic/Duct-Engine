#include "engine/ui/dgui/dgui_dock_constraints.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>

namespace duct::dgui {

namespace {

[[nodiscard]] auto ValidateLimits(const DguiDockExtentLimits& limits) noexcept -> bool {
    return std::isfinite(limits.minimum) && limits.minimum >= 0.0F &&
           (!limits.maximum.has_value() ||
            (std::isfinite(*limits.maximum) && *limits.maximum >= 0.0F &&
             *limits.maximum >= limits.minimum));
}

} // namespace

auto ValidateDguiDockPaneSizeConstraints(const DguiDockPaneSizeConstraints& constraints)
    -> Result<void> {
    if (!ValidateLimits(constraints.width) || !ValidateLimits(constraints.height)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI dock pane limits require finite non-negative minimums and maximums with "
            "minimum <= maximum",
            ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ResolveDguiDockSplitExtents(float availableExtent, const DguiDockExtentLimits& first,
                                 const DguiDockExtentLimits& second)
    -> Result<DguiDockResolvedSplitExtents> {
    if (!ValidateLimits(first) || !ValidateLimits(second)) {
        return Result<DguiDockResolvedSplitExtents>::Err(
            ErrorCode::InvalidData,
            "DGUI dock split limits require finite non-negative minimums and maximums with "
            "minimum <= maximum",
            ErrorSubsystem::Editor);
    }

    const float available =
        std::isfinite(availableExtent) && availableExtent > 0.0F ? availableExtent : 0.0F;
    const double minimumSum =
        static_cast<double>(first.minimum) + static_cast<double>(second.minimum);
    const bool compressed = static_cast<double>(available) < minimumSum;

    float firstMinimum = first.minimum;
    float secondMinimum = second.minimum;
    if (compressed) {
        const double scale = minimumSum > 0.0 ? static_cast<double>(available) / minimumSum : 0.0;
        firstMinimum = static_cast<float>(static_cast<double>(first.minimum) * scale);
        secondMinimum = static_cast<float>(static_cast<double>(second.minimum) * scale);
    }

    const float firstMaximum = compressed ? available
                                          : std::min(first.maximum.value_or(available),
                                                     std::max(0.0F, available - secondMinimum));
    const float secondMaximum = compressed ? available
                                           : std::min(second.maximum.value_or(available),
                                                      std::max(0.0F, available - firstMinimum));

    return Result<DguiDockResolvedSplitExtents>::Ok({
        .availableExtent = available,
        .firstMinimum = firstMinimum,
        .secondMinimum = secondMinimum,
        .firstMaximum = firstMaximum,
        .secondMaximum = secondMaximum,
        .minimumsCompressed = compressed,
    });
}

} // namespace duct::dgui
