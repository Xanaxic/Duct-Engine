#pragma once

#include <cmath>

namespace duct::math {

// Mirror <cmath> domain behavior: invalid inputs surface as NaN/Inf.
// Use explicit Safe* helpers when clamped or fallback behavior is intended.
[[nodiscard]] inline float Sqrt(float value) {
    return std::sqrt(value);
}

[[nodiscard]] inline double Sqrt(double value) {
    return std::sqrt(value);
}

[[nodiscard]] inline float InvSqrt(float value) {
    return 1.0F / Sqrt(value);
}

[[nodiscard]] inline double InvSqrt(double value) {
    return 1.0 / Sqrt(value);
}

[[nodiscard]] inline float Pow(float base, float exponent) {
    return std::pow(base, exponent);
}

[[nodiscard]] inline double Pow(double base, double exponent) {
    return std::pow(base, exponent);
}

[[nodiscard]] inline float Exp(float value) {
    return std::exp(value);
}

[[nodiscard]] inline double Exp(double value) {
    return std::exp(value);
}

[[nodiscard]] inline float Exp2(float value) {
    return std::exp2(value);
}

[[nodiscard]] inline double Exp2(double value) {
    return std::exp2(value);
}

[[nodiscard]] inline float Log(float value) {
    return std::log(value);
}

[[nodiscard]] inline double Log(double value) {
    return std::log(value);
}

[[nodiscard]] inline float Log2(float value) {
    return std::log2(value);
}

[[nodiscard]] inline double Log2(double value) {
    return std::log2(value);
}

[[nodiscard]] inline float Log10(float value) {
    return std::log10(value);
}

[[nodiscard]] inline double Log10(double value) {
    return std::log10(value);
}

[[nodiscard]] inline float Sin(float radians) {
    return std::sin(radians);
}

[[nodiscard]] inline double Sin(double radians) {
    return std::sin(radians);
}

[[nodiscard]] inline float Cos(float radians) {
    return std::cos(radians);
}

[[nodiscard]] inline double Cos(double radians) {
    return std::cos(radians);
}

[[nodiscard]] inline float Tan(float radians) {
    return std::tan(radians);
}

[[nodiscard]] inline double Tan(double radians) {
    return std::tan(radians);
}

[[nodiscard]] inline float Asin(float value) {
    return std::asin(value);
}

[[nodiscard]] inline double Asin(double value) {
    return std::asin(value);
}

[[nodiscard]] inline float Acos(float value) {
    return std::acos(value);
}

[[nodiscard]] inline double Acos(double value) {
    return std::acos(value);
}

[[nodiscard]] inline float Atan(float value) {
    return std::atan(value);
}

[[nodiscard]] inline double Atan(double value) {
    return std::atan(value);
}

[[nodiscard]] inline float Atan2(float y, float x) {
    return std::atan2(y, x);
}

[[nodiscard]] inline double Atan2(double y, double x) {
    return std::atan2(y, x);
}

[[nodiscard]] inline float Floor(float value) {
    return std::floor(value);
}

[[nodiscard]] inline double Floor(double value) {
    return std::floor(value);
}

[[nodiscard]] inline float Ceil(float value) {
    return std::ceil(value);
}

[[nodiscard]] inline double Ceil(double value) {
    return std::ceil(value);
}

[[nodiscard]] inline float Round(float value) {
    return std::round(value);
}

[[nodiscard]] inline double Round(double value) {
    return std::round(value);
}

[[nodiscard]] inline float Trunc(float value) {
    return std::trunc(value);
}

[[nodiscard]] inline double Trunc(double value) {
    return std::trunc(value);
}

[[nodiscard]] inline float FMod(float numerator, float denominator) {
    return std::fmod(numerator, denominator);
}

[[nodiscard]] inline double FMod(double numerator, double denominator) {
    return std::fmod(numerator, denominator);
}

} // namespace duct::math
