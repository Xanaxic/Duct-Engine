#pragma once

#include "constants.h"

#include <cmath>

namespace duct {
namespace math {

// Convert degrees to radians.
[[nodiscard]] constexpr float DegreesToRadians(float degrees) {
    return degrees * kDeg2Rad;
}

// Convert radians to degrees.
[[nodiscard]] constexpr float RadiansToDegrees(float radians) {
    return radians * kRad2Deg;
}

// Compute sine and cosine of an angle (radians) in a single call.
// Implementations may optimize this via CPU instructions (e.g., fsincos).
inline void SinCos(float radians, float& sinOut, float& cosOut) {
    sinOut = std::sin(radians);
    cosOut = std::cos(radians);
}

} // namespace math
} // namespace duct
