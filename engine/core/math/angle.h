#pragma once

#include "constants.h"
#include "elementary.h"

namespace duct::math {

// Convert degrees to radians.
[[nodiscard]] constexpr float DegreesToRadians(float degrees) {
    return degrees * kDeg2Rad;
}

[[nodiscard]] constexpr double DegreesToRadians(double degrees) {
    return degrees * kDeg2RadD;
}

// Convert radians to degrees.
[[nodiscard]] constexpr float RadiansToDegrees(float radians) {
    return radians * kRad2Deg;
}

[[nodiscard]] constexpr double RadiansToDegrees(double radians) {
    return radians * kRad2DegD;
}

// Compute sine and cosine of an angle (radians) in a single call.
// Implementations may optimize this via CPU instructions (e.g., fsincos).
inline void SinCos(float radians, float& sinOut, float& cosOut) {
    sinOut = Sin(radians);
    cosOut = Cos(radians);
}

inline void SinCos(double radians, double& sinOut, double& cosOut) {
    sinOut = Sin(radians);
    cosOut = Cos(radians);
}

} // namespace duct::math
