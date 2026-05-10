#pragma once

#include "constants.h"
#include "elementary.h"
#include "vec2.h"
#include "vec3.h"
#include "vec4.h"

#include <bit>
#include <cstdint>

namespace duct::math::fast {

namespace detail {

[[nodiscard]] inline float AbsFast(float value) {
    return value < 0.0F ? -value : value;
}

[[nodiscard]] inline float ReduceRadians(float radians) {
    float reduced = FMod(radians + kPi, kTwoPi);
    if (reduced < 0.0F) {
        reduced += kTwoPi;
    }
    return reduced - kPi;
}

// 7th-order sine polynomial on [-pi/2, pi/2].
[[nodiscard]] inline float SinPolynomial(float radians) {
    const float x2 = radians * radians;
    return radians * (1.0F + x2 * (-1.0F / 6.0F + x2 * (1.0F / 120.0F + x2 * (-1.0F / 5040.0F))));
}

[[nodiscard]] inline float AtanUnit(float value) {
    const float absValue = AbsFast(value);
    return value * (kPi * 0.25F + 0.273F * (1.0F - absValue));
}

} // namespace detail

// Explicit approximate trigonometry for hot paths. Error is tested against <cmath>;
// keep default duct::math elementary functions for numerically sensitive code.
[[nodiscard]] inline float FastSin(float radians) {
    const float x = detail::ReduceRadians(radians);
    if (x > kHalfPi) {
        return detail::SinPolynomial(kPi - x);
    }
    if (x < -kHalfPi) {
        return -detail::SinPolynomial(kPi + x);
    }
    return detail::SinPolynomial(x);
}

[[nodiscard]] inline float FastCos(float radians) {
    return FastSin(kHalfPi - radians);
}

inline void FastSinCos(float radians, float& sinOut, float& cosOut) {
    sinOut = FastSin(radians);
    cosOut = FastCos(radians);
}

[[nodiscard]] inline float FastTan(float radians) {
    const float sinValue = FastSin(radians);
    const float cosValue = FastCos(radians);
    if (detail::AbsFast(cosValue) <= kEpsilon) {
        return (sinValue < 0.0F) == (cosValue < 0.0F) ? kInfinity : -kInfinity;
    }
    return sinValue / cosValue;
}

[[nodiscard]] inline float FastAtan(float value) {
    if (detail::AbsFast(value) <= 1.0F) {
        return detail::AtanUnit(value);
    }

    const float reduced = detail::AtanUnit(1.0F / value);
    return value > 0.0F ? kHalfPi - reduced : -kHalfPi - reduced;
}

[[nodiscard]] inline float FastAtan2(float y, float x) {
    if (x > 0.0F) {
        return FastAtan(y / x);
    }
    if (x < 0.0F && y >= 0.0F) {
        return FastAtan(y / x) + kPi;
    }
    if (x < 0.0F && y < 0.0F) {
        return FastAtan(y / x) - kPi;
    }
    if (x == 0.0F && y > 0.0F) {
        return kHalfPi;
    }
    if (x == 0.0F && y < 0.0F) {
        return -kHalfPi;
    }
    return 0.0F;
}

[[nodiscard]] inline float FastAsin(float value) {
    if (value < -1.0F || value > 1.0F) {
        return kNaN;
    }
    return FastAtan2(value, Sqrt(1.0F - value * value));
}

[[nodiscard]] inline float FastAcos(float value) {
    if (value < -1.0F || value > 1.0F) {
        return kNaN;
    }
    return kHalfPi - FastAsin(value);
}

[[nodiscard]] inline float FastInvSqrt(float value) {
    if (value == 0.0F) {
        return kInfinity;
    }
    if (value < 0.0F) {
        return kNaN;
    }
    if (value != value) {
        return kNaN;
    }
    if (value == kInfinity) {
        return 0.0F;
    }

    float y = value;
    const float half = 0.5F * y;
    std::uint32_t bits = std::bit_cast<std::uint32_t>(y);
    bits = 0x5F3759DFU - (bits >> 1U);
    y = std::bit_cast<float>(bits);
    y = y * (1.5F - half * y * y);
    return y;
}

[[nodiscard]] inline float FastSqrt(float value) {
    if (value < 0.0F) {
        return kNaN;
    }
    if (value == 0.0F) {
        return 0.0F;
    }
    if (value == kInfinity) {
        return kInfinity;
    }
    return value * FastInvSqrt(value);
}

[[nodiscard]] inline float3 FastNormalize(float3 value) {
    const float lengthSquared = Dot(value, value);
    if (lengthSquared <= kEpsilon * kEpsilon) {
        return {};
    }
    return value * FastInvSqrt(lengthSquared);
}

[[nodiscard]] inline float2 FastSin(float2 value) {
    return {FastSin(value.x), FastSin(value.y)};
}

[[nodiscard]] inline float3 FastSin(float3 value) {
    return {FastSin(value.x), FastSin(value.y), FastSin(value.z)};
}

[[nodiscard]] inline float4 FastSin(float4 value) {
    return {FastSin(value.x), FastSin(value.y), FastSin(value.z), FastSin(value.w)};
}

[[nodiscard]] inline float2 FastCos(float2 value) {
    return {FastCos(value.x), FastCos(value.y)};
}

[[nodiscard]] inline float3 FastCos(float3 value) {
    return {FastCos(value.x), FastCos(value.y), FastCos(value.z)};
}

[[nodiscard]] inline float4 FastCos(float4 value) {
    return {FastCos(value.x), FastCos(value.y), FastCos(value.z), FastCos(value.w)};
}

} // namespace duct::math::fast
