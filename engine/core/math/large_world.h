#pragma once

#include "../error/result.h"
#include "double3.h"
#include "vec3.h"

#include <cmath>

namespace duct::math {

inline constexpr double kMaxRelativeFloatMagnitude = 16777216.0; // 2^24

namespace detail {

[[nodiscard]] inline bool IsFiniteDouble3(double3 value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

[[nodiscard]] inline bool IsFiniteFloat3(float3 value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

} // namespace detail

// A world origin anchor: the global double-precision position that serves as
// the reference point for a local float-precision coordinate frame.
struct WorldOrigin {
    double3 origin{};
};

// Convert a global double-precision world position to a local float-precision
// position relative to the given origin.
[[nodiscard]] inline Result<float3> TryToRelativeFloat(double3 worldPosition,
                                                       const WorldOrigin& origin) {
    if (!detail::IsFiniteDouble3(worldPosition) || !detail::IsFiniteDouble3(origin.origin)) {
        return Result<float3>::Err(ErrorCode::InvalidData,
                                   "ToRelativeFloat requires finite coordinates",
                                   duct::ErrorSubsystem::Core);
    }

    double3 offset = worldPosition - origin.origin;
    if (std::abs(offset.x) > kMaxRelativeFloatMagnitude ||
        std::abs(offset.y) > kMaxRelativeFloatMagnitude ||
        std::abs(offset.z) > kMaxRelativeFloatMagnitude) {
        return Result<float3>::Err(
            ErrorCode::InvalidData,
            "ToRelativeFloat offset is too large; rebase the WorldOrigin first",
            duct::ErrorSubsystem::Core);
    }

    return Result<float3>::Ok(float3{static_cast<float>(offset.x), static_cast<float>(offset.y),
                                     static_cast<float>(offset.z)});
}

[[nodiscard]] inline float3 ToRelativeFloat(double3 worldPosition, const WorldOrigin& origin) {
    return TryToRelativeFloat(worldPosition, origin).Unwrap();
}

// Convert a local float-precision position back to global double-precision
// world coordinates.
[[nodiscard]] inline Result<double3> TryToWorldDouble(float3 relativePosition,
                                                      const WorldOrigin& origin) {
    if (!detail::IsFiniteFloat3(relativePosition) || !detail::IsFiniteDouble3(origin.origin)) {
        return Result<double3>::Err(ErrorCode::InvalidData,
                                    "ToWorldDouble requires finite coordinates",
                                    duct::ErrorSubsystem::Core);
    }

    return Result<double3>::Ok(double3{origin.origin.x + static_cast<double>(relativePosition.x),
                                       origin.origin.y + static_cast<double>(relativePosition.y),
                                       origin.origin.z + static_cast<double>(relativePosition.z)});
}

[[nodiscard]] inline double3 ToWorldDouble(float3 relativePosition, const WorldOrigin& origin) {
    return TryToWorldDouble(relativePosition, origin).Unwrap();
}

// Compute a new origin such that the given world position maps to a local
// position near zero (floating-origin rebasing).
[[nodiscard]] inline Result<WorldOrigin> TryRebaseOrigin(double3 newWorldPosition) {
    if (!detail::IsFiniteDouble3(newWorldPosition)) {
        return Result<WorldOrigin>::Err(ErrorCode::InvalidData,
                                        "RebaseOrigin requires finite coordinates",
                                        duct::ErrorSubsystem::Core);
    }
    return Result<WorldOrigin>::Ok(WorldOrigin{newWorldPosition});
}

[[nodiscard]] inline WorldOrigin RebaseOrigin(double3 newWorldPosition) {
    return TryRebaseOrigin(newWorldPosition).Unwrap();
}

} // namespace duct::math
