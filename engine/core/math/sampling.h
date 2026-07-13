#pragma once

#include "../error/result.h"
#include "constants.h"
#include "elementary.h"
#include "math_utils.h"
#include "vec2.h"
#include "vec3.h"

#include <cstdint>
#include <string>

namespace duct::math {

namespace detail {

[[nodiscard]] constexpr float ClampUnitExclusive(double value) {
    constexpr float kUpper = 0x1.fffffep-1F;
    if (value <= 0.0) {
        return 0.0F;
    }
    if (value >= 1.0) {
        return kUpper;
    }

    const float rounded = static_cast<float>(value);
    return rounded >= 1.0F ? kUpper : rounded;
}

[[nodiscard]] constexpr std::uint32_t ReverseBits32(std::uint32_t value) {
    value = ((value & 0x55555555U) << 1U) | ((value >> 1U) & 0x55555555U);
    value = ((value & 0x33333333U) << 2U) | ((value >> 2U) & 0x33333333U);
    value = ((value & 0x0F0F0F0FU) << 4U) | ((value >> 4U) & 0x0F0F0F0FU);
    value = ((value & 0x00FF00FFU) << 8U) | ((value >> 8U) & 0x00FF00FFU);
    return (value << 16U) | (value >> 16U);
}

} // namespace detail

[[nodiscard]] constexpr float RadicalInverseBase2(std::uint32_t index) {
    // Keep low-discrepancy samples in [0, 1) after float rounding.
    return detail::ClampUnitExclusive(static_cast<double>(detail::ReverseBits32(index)) *
                                      2.3283064365386962890625e-10);
}

[[nodiscard]] inline Result<float> TryRadicalInverse(std::uint32_t index, std::uint32_t base) {
    if (base <= 1U) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "RadicalInverse base must be greater than 1",
                                  duct::ErrorSubsystem::Core);
    }

    const double inverseBase = 1.0 / static_cast<double>(base);
    double inverse = inverseBase;
    double result = 0.0;
    while (index > 0U) {
        const std::uint32_t digit = index % base;
        result += static_cast<double>(digit) * inverse;
        index /= base;
        inverse *= inverseBase;
    }
    return Result<float>::Ok(detail::ClampUnitExclusive(result));
}

[[nodiscard]] inline float RadicalInverse(std::uint32_t index, std::uint32_t base) {
    return TryRadicalInverse(index, base).Unwrap();
}

[[nodiscard]] inline Result<float2> TryHalton2D(std::uint32_t index, std::uint32_t baseX,
                                                std::uint32_t baseY) {
    auto x = TryRadicalInverse(index, baseX);
    if (x.IsErr()) {
        return Result<float2>::Err(std::move(x).TakeError());
    }

    auto y = TryRadicalInverse(index, baseY);
    if (y.IsErr()) {
        return Result<float2>::Err(std::move(y).TakeError());
    }

    return Result<float2>::Ok(float2{x.Unwrap(), y.Unwrap()});
}

[[nodiscard]] inline float2 Halton2D(std::uint32_t index, std::uint32_t baseX = 2U,
                                     std::uint32_t baseY = 3U) {
    return TryHalton2D(index, baseX, baseY).Unwrap();
}

[[nodiscard]] inline Result<float2> TryHammersley2D(std::uint32_t index, std::uint32_t count) {
    if (count == 0U || index >= count) {
        return Result<float2>::Err(ErrorCode::InvalidData,
                                   "Hammersley index must be inside a non-empty sequence",
                                   duct::ErrorSubsystem::Core);
    }

    return Result<float2>::Ok(float2{
        detail::ClampUnitExclusive(static_cast<double>(index) / static_cast<double>(count)),
        RadicalInverseBase2(index),
    });
}

[[nodiscard]] inline float2 Hammersley2D(std::uint32_t index, std::uint32_t count) {
    return TryHammersley2D(index, count).Unwrap();
}

// Concentric disk mapping for a sample in [0, 1]^2; inputs outside that domain are not clamped.
[[nodiscard]] inline float2 SampleUniformDiskConcentric(float2 sample) {
    const float2 offset = sample * 2.0F - float2{1.0F, 1.0F};
    if (offset.x == 0.0F && offset.y == 0.0F) {
        return {};
    }

    float radius = 0.0F;
    float theta = 0.0F;
    const float absX = offset.x < 0.0F ? -offset.x : offset.x;
    const float absY = offset.y < 0.0F ? -offset.y : offset.y;
    if (absX > absY) {
        radius = offset.x;
        theta = kPi * 0.25F * (offset.y / offset.x);
    } else {
        radius = offset.y;
        theta = kHalfPi - kPi * 0.25F * (offset.x / offset.y);
    }
    return {radius * Cos(theta), radius * Sin(theta)};
}

// Canonical +Z hemisphere sample for a sample in [0, 1]^2; inputs outside that domain are not
// clamped.
[[nodiscard]] inline float3 SampleCosineHemisphere(float2 sample) {
    const float2 disk = SampleUniformDiskConcentric(sample);
    const float z = Sqrt(Clamp(1.0F - Dot(disk, disk), 0.0F, 1.0F));
    return {disk.x, disk.y, z};
}

// Canonical sphere sample for a sample in [0, 1]^2; inputs outside that domain are not clamped.
[[nodiscard]] inline float3 SampleUniformSphere(float2 sample) {
    const float z = 1.0F - 2.0F * sample.x;
    const float radius = Sqrt(Clamp(1.0F - z * z, 0.0F, 1.0F));
    const float phi = kTwoPi * sample.y;
    return {radius * Cos(phi), radius * Sin(phi), z};
}

// Canonical +Z hemisphere sample for a sample in [0, 1]^2; inputs outside that domain are not
// clamped.
[[nodiscard]] inline float3 SampleUniformHemisphere(float2 sample) {
    const float z = sample.x;
    const float radius = Sqrt(Clamp(1.0F - z * z, 0.0F, 1.0F));
    const float phi = kTwoPi * sample.y;
    return {radius * Cos(phi), radius * Sin(phi), z};
}

} // namespace duct::math
