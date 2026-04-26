#pragma once

#include "constants.h"

#include <cmath>
#include <cstdint>

namespace duct {
namespace math {

template <typename T>
[[nodiscard]] constexpr T Clamp(T value, T minValue, T maxValue) {
    if (value < minValue) {
        return minValue;
    }
    if (value > maxValue) {
        return maxValue;
    }
    return value;
}

[[nodiscard]] constexpr float Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

[[nodiscard]] constexpr float SmoothStep(float edge0, float edge1, float x) {
    const float t = Clamp((x - edge0) / (edge1 - edge0), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

[[nodiscard]] constexpr bool IsPowerOfTwo(std::uint32_t value) {
    return value != 0U && (value & (value - 1U)) == 0U;
}

[[nodiscard]] constexpr std::uint32_t NextPowerOfTwo(std::uint32_t value) {
    if (value <= 1U) {
        return 1U;
    }

    value -= 1U;
    value |= value >> 1U;
    value |= value >> 2U;
    value |= value >> 4U;
    value |= value >> 8U;
    value |= value >> 16U;
    return value + 1U;
}

template <typename T>
[[nodiscard]] constexpr T Remap(T value, T inMin, T inMax, T outMin, T outMax) {
    return outMin + (value - inMin) * (outMax - outMin) / (inMax - inMin);
}

[[nodiscard]] constexpr float InverseLerp(float a, float b, float value) {
    return (value - a) / (b - a);
}

[[nodiscard]] constexpr float Fract(float value) {
    return value - std::floor(value);
}

[[nodiscard]] constexpr float Wrap(float value, float max) {
    return value - max * std::floor(value / max);
}

[[nodiscard]] constexpr float MoveTowards(float current, float target, float maxDelta) {
    if (target > current) {
        current += maxDelta;
        return current < target ? current : target;
    }
    current -= maxDelta;
    return current > target ? current : target;
}

[[nodiscard]] constexpr float PingPong(float t, float length) {
    float cycles = t / length;
    float frac = cycles - std::floor(cycles);
    bool goingUp = (static_cast<int>(cycles) % 2) == 0;
    return goingUp ? frac * length : (1.0F - frac) * length;
}

} // namespace math
} // namespace duct
