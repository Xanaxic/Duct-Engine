#pragma once

#include <limits>

namespace duct::math {

constexpr float kPi = 3.14159265358979323846F;
constexpr float kTwoPi = 2.0F * kPi;
constexpr float kHalfPi = kPi * 0.5F;
constexpr float kDeg2Rad = kPi / 180.0F;
constexpr float kRad2Deg = 180.0F / kPi;
constexpr float kEpsilon = 1.0e-6F;

constexpr double kPiD = 3.141592653589793238462643383279502884;
constexpr double kTwoPiD = 2.0 * kPiD;
constexpr double kHalfPiD = kPiD * 0.5;
constexpr double kDeg2RadD = kPiD / 180.0;
constexpr double kRad2DegD = 180.0 / kPiD;
constexpr double kEpsilonD = 1.0e-12;

constexpr float kSqrt2 = 1.41421356237309504880F;
constexpr float kSqrt3 = 1.73205080756887729353F;

constexpr float kInfinity = std::numeric_limits<float>::infinity();
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr double kInfinityD = std::numeric_limits<double>::infinity();
constexpr double kNaND = std::numeric_limits<double>::quiet_NaN();

} // namespace duct::math
