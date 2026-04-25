#pragma once

// NOLINTBEGIN(readability-identifier-naming)
namespace duct {
namespace math {

constexpr float kPi = 3.14159265358979323846F;
constexpr float kTwoPi = 2.0F * kPi;
constexpr float kHalfPi = kPi * 0.5F;
constexpr float kDeg2Rad = kPi / 180.0F;
constexpr float kRad2Deg = 180.0F / kPi;
constexpr float kEpsilon = 1.0e-6F;

struct float2 {
    float x = 0.0F;
    float y = 0.0F;
};

struct float3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
};

struct float4 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    float w = 0.0F;
};

} // namespace math
} // namespace duct
// NOLINTEND(readability-identifier-naming)
