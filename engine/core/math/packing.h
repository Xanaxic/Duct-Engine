#pragma once

#include "epsilon.h"
#include "vec2.h"
#include "vec3.h"
#include "vec4.h"

#include <cstdint>
#include <cmath>
#include <cstring>

namespace duct {
namespace math {

// Pack four normalized floats [0,1] into an 8-bit-per-channel RGBA uint32_t.
[[nodiscard]] inline uint32_t PackUnorm4x8(float4 rgba) {
    uint32_t result = 0;
    result |= static_cast<uint32_t>(std::lround(Saturate(rgba.x) * 255.0F));
    result |= static_cast<uint32_t>(std::lround(Saturate(rgba.y) * 255.0F)) << 8;
    result |= static_cast<uint32_t>(std::lround(Saturate(rgba.z) * 255.0F)) << 16;
    result |= static_cast<uint32_t>(std::lround(Saturate(rgba.w) * 255.0F)) << 24;
    return result;
}

// Unpack a uint32_t into four normalized floats [0,1].
[[nodiscard]] inline float4 UnpackUnorm4x8(uint32_t packed) {
    return float4{
        static_cast<float>(packed & 0xFFU) / 255.0F,
        static_cast<float>((packed >> 8) & 0xFFU) / 255.0F,
        static_cast<float>((packed >> 16) & 0xFFU) / 255.0F,
        static_cast<float>((packed >> 24) & 0xFFU) / 255.0F,
    };
}

// Convert a float to a 16-bit half-precision value (IEEE 754 binary16).
[[nodiscard]] inline uint16_t FloatToHalfBits(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    uint32_t sign = (bits >> 16) & 0x8000;
    int32_t exponent = static_cast<int32_t>((bits >> 23) & 0xFF) - 127 + 15;
    uint32_t mantissa = bits & 0x7FFFFF;

    if (exponent <= 0) {
        // Subnormal or zero
        if (exponent < -10) return static_cast<uint16_t>(sign); // too small → zero
        mantissa = (mantissa | 0x800000) >> (1 - exponent);
        return static_cast<uint16_t>(sign | (mantissa >> 13));
    }
    if (exponent >= 31) {
        // Inf or NaN
        return static_cast<uint16_t>(sign | 0x7C00 | ((mantissa != 0) ? 0x0200 : 0));
    }

    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exponent) << 10) |
                                 ((mantissa >> 13) & 0x3FF));
}

// Convert a 16-bit half-precision value back to float.
[[nodiscard]] inline float HalfBitsToFloat(uint16_t halfBits) {
    uint32_t sign = (halfBits & 0x8000) << 16;
    uint32_t exponent = (halfBits >> 10) & 0x1F;
    uint32_t mantissa = halfBits & 0x3FF;

    uint32_t result = 0;
    if (exponent == 0) {
        // Zero or subnormal
        if (mantissa == 0) {
            result = sign;
        } else {
            // Normalize binary16 subnormal: mantissa * 2^-24.
            int32_t normalizedExponent = -14;
            while ((mantissa & 0x400) == 0) {
                mantissa <<= 1;
                --normalizedExponent;
            }
            mantissa &= 0x3FF;
            result = sign | (static_cast<uint32_t>(normalizedExponent + 127) << 23) |
                     (mantissa << 13);
        }
    } else if (exponent == 31) {
        // Inf or NaN
        result = sign | 0x7F800000 | (mantissa << 13);
    } else {
        result = sign | ((static_cast<uint32_t>(exponent - 15 + 127)) << 23) | (mantissa << 13);
    }

    float value = 0.0F;
    std::memcpy(&value, &result, sizeof(value));
    return value;
}

// Octahedral encoding of a unit normal into 2 normalized components.
// Returns packed normal in [0,1]²; the Z component is recovered on decode.
// Reference: Cigolle 2014, "A Survey of Efficient Representations for Independent Unit Vectors"
[[nodiscard]] inline float2 PackNormalOctahedral(float3 normal) {
    float3 n = Normalize(normal);
    float absSum = std::abs(n.x) + std::abs(n.y) + std::abs(n.z);
    if (absSum <= kEpsilon) return {0.5F, 0.5F};
    float2 oct{n.x / absSum, n.y / absSum};
    if (n.z < 0.0F) {
        float tx = (1.0F - std::abs(oct.y)) * (oct.x >= 0.0F ? 1.0F : -1.0F);
        float ty = (1.0F - std::abs(oct.x)) * (oct.y >= 0.0F ? 1.0F : -1.0F);
        oct = {tx, ty};
    }
    return {oct.x * 0.5F + 0.5F, oct.y * 0.5F + 0.5F};
}

// Decode an octahedral-encoded normal from [0,1]² to a unit vector.
[[nodiscard]] inline float3 UnpackNormalOctahedral(float2 packed) {
    float2 oct{packed.x * 2.0F - 1.0F, packed.y * 2.0F - 1.0F};
    float3 n{oct.x, oct.y, 1.0F - std::abs(oct.x) - std::abs(oct.y)};
    if (n.z < 0.0F) {
        float tx = (1.0F - std::abs(oct.y)) * (oct.x >= 0.0F ? 1.0F : -1.0F);
        float ty = (1.0F - std::abs(oct.x)) * (oct.y >= 0.0F ? 1.0F : -1.0F);
        n = {tx, ty, n.z};
    }
    return Normalize(n);
}

} // namespace math
} // namespace duct
