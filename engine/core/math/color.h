#pragma once

#include "math_utils.h"

#include <cmath>
#include <cstdint>

namespace duct {
namespace math {

struct Color {
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
    float a = 1.0F;

    [[nodiscard]] static inline Color FromSRGB(float red, float green, float blue, float alpha = 1.0F) {
        return {
            SRGBToLinear(red),
            SRGBToLinear(green),
            SRGBToLinear(blue),
            alpha,
        };
    }

    [[nodiscard]] static constexpr Color FromHex(std::uint32_t hex) {
        const float red = static_cast<float>((hex >> 24U) & 0xFFU) / 255.0F;
        const float green = static_cast<float>((hex >> 16U) & 0xFFU) / 255.0F;
        const float blue = static_cast<float>((hex >> 8U) & 0xFFU) / 255.0F;
        const float alpha = static_cast<float>(hex & 0xFFU) / 255.0F;
        return {red, green, blue, alpha};
    }

    [[nodiscard]] inline Color ToSRGB() const {
        return {
            LinearToSRGB(r),
            LinearToSRGB(g),
            LinearToSRGB(b),
            a,
        };
    }

    [[nodiscard]] static inline float LinearToSRGB(float linear) {
        linear = Clamp(linear, 0.0F, 1.0F);
        if (linear <= 0.0031308F) {
            return linear * 12.92F;
        }
        return 1.055F * std::pow(linear, 1.0F / 2.4F) - 0.055F;
    }

    [[nodiscard]] static inline float SRGBToLinear(float srgb) {
        srgb = Clamp(srgb, 0.0F, 1.0F);
        if (srgb <= 0.04045F) {
            return srgb / 12.92F;
        }
        return std::pow((srgb + 0.055F) / 1.055F, 2.4F);
    }
};

[[nodiscard]] constexpr bool operator==(Color lhs, Color rhs) {
    return lhs.r == rhs.r && lhs.g == rhs.g && lhs.b == rhs.b && lhs.a == rhs.a;
}

[[nodiscard]] constexpr bool operator!=(Color lhs, Color rhs) {
    return !(lhs == rhs);
}

} // namespace math
} // namespace duct
