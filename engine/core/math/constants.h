#pragma once

#include <limits>

namespace duct {
namespace math {

constexpr float kPi = 3.14159265358979323846F;
constexpr float kTwoPi = 2.0F * kPi;
constexpr float kHalfPi = kPi * 0.5F;
constexpr float kDeg2Rad = kPi / 180.0F;
constexpr float kRad2Deg = 180.0F / kPi;
constexpr float kEpsilon = 1.0e-6F;

constexpr float kSqrt2 = 1.41421356237309504880F;
constexpr float kSqrt3 = 1.73205080756887729353F;
constexpr double kEpsilonD = 1.0e-12;

constexpr float kInfinity = std::numeric_limits<float>::infinity();
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

} // namespace math
} // namespace duct
