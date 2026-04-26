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

    // Named constructors
    [[nodiscard]] static constexpr Color Red() { return {1.0F, 0.0F, 0.0F, 1.0F}; }
    [[nodiscard]] static constexpr Color Green() { return {0.0F, 1.0F, 0.0F, 1.0F}; }
    [[nodiscard]] static constexpr Color Blue() { return {0.0F, 0.0F, 1.0F, 1.0F}; }
    [[nodiscard]] static constexpr Color Black() { return {0.0F, 0.0F, 0.0F, 1.0F}; }
    [[nodiscard]] static constexpr Color White() { return {1.0F, 1.0F, 1.0F, 1.0F}; }
    [[nodiscard]] static constexpr Color Transparent() { return {0.0F, 0.0F, 0.0F, 0.0F}; }

    // RGB ↔ HSV
    [[nodiscard]] static inline Color FromHSV(float h, float s, float v, float alpha = 1.0F) {
        h = h - std::floor(h / 360.0F) * 360.0F;
        s = Clamp(s, 0.0F, 1.0F);
        v = Clamp(v, 0.0F, 1.0F);

        const float c = v * s;
        const float x = c * (1.0F - std::abs(std::fmod(h / 60.0F, 2.0F) - 1.0F));
        const float m = v - c;

        float r = 0, g = 0, b = 0;
        if (h < 60.0F)        { r = c; g = x; }
        else if (h < 120.0F)  { r = x; g = c; }
        else if (h < 180.0F)  { g = c; b = x; }
        else if (h < 240.0F)  { g = x; b = c; }
        else if (h < 300.0F)  { r = x; b = c; }
        else                   { r = c; b = x; }

        return {r + m, g + m, b + m, alpha};
    }

    inline void ToHSV(float& h, float& s, float& v) const {
        float minC = r < g ? (r < b ? r : b) : (g < b ? g : b);
        float maxC = r > g ? (r > b ? r : b) : (g > b ? g : b);
        v = maxC;

        float delta = maxC - minC;
        if (delta < 0.00001F) {
            s = 0.0F;
            h = 0.0F;
            return;
        }

        s = delta / maxC;

        if (maxC == r) {
            h = 60.0F * std::fmod((g - b) / delta, 6.0F);
        } else if (maxC == g) {
            h = 60.0F * ((b - r) / delta + 2.0F);
        } else {
            h = 60.0F * ((r - g) / delta + 4.0F);
        }
        if (h < 0.0F) h += 360.0F;
    }

    // Luminance (ITU-R BT.709)
    [[nodiscard]] constexpr float Luminance() const {
        return 0.2126F * r + 0.7152F * g + 0.0722F * b;
    }

    // HDR Tone Mapping
    [[nodiscard]] static inline float ToneMapReinhard(float hdrValue) {
        return hdrValue / (1.0F + hdrValue);
    }

    [[nodiscard]] static inline Color ToneMapReinhard(Color hdrColor) {
        return {ToneMapReinhard(hdrColor.r), ToneMapReinhard(hdrColor.g),
            ToneMapReinhard(hdrColor.b), hdrColor.a};
    }

    [[nodiscard]] static inline float ToneMapACES(float x) {
        const float a = 2.51F;
        const float b = 0.03F;
        const float c = 2.43F;
        const float d = 0.59F;
        const float e = 0.14F;
        return Clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0F, 1.0F);
    }

    [[nodiscard]] static inline Color ToneMapACES(Color hdrColor) {
        return {ToneMapACES(hdrColor.r), ToneMapACES(hdrColor.g),
            ToneMapACES(hdrColor.b), hdrColor.a};
    }
};

// Color operators
[[nodiscard]] constexpr Color operator+(Color lhs, Color rhs) {
    return {lhs.r + rhs.r, lhs.g + rhs.g, lhs.b + rhs.b, lhs.a + rhs.a};
}

[[nodiscard]] constexpr Color operator*(Color lhs, float scalar) {
    return {lhs.r * scalar, lhs.g * scalar, lhs.b * scalar, lhs.a * scalar};
}

[[nodiscard]] constexpr Color operator*(float scalar, Color rhs) {
    return rhs * scalar;
}

[[nodiscard]] constexpr bool operator==(Color lhs, Color rhs) {
    return lhs.r == rhs.r && lhs.g == rhs.g && lhs.b == rhs.b && lhs.a == rhs.a;
}

[[nodiscard]] constexpr bool operator!=(Color lhs, Color rhs) {
    return !(lhs == rhs);
}

} // namespace math
} // namespace duct
