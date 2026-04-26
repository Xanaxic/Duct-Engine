#pragma once

#include "constants.h"
#include "vec3.h"

#include <cmath>
#include <cstdint>

namespace duct {
namespace math {

// PCG32: fast, high-quality random number generator (Permuted Congruential Generator)
class PCG32 {
public:
    using result_type = uint32_t;

    explicit PCG32(uint64_t seed = 0x853C49E6748FEA9BULL) {
        Seed(seed);
    }

    void Seed(uint64_t seed) {
        state_ = 0U;
        inc_ = (seed << 1U) | 1U;
        operator()();
        state_ += seed;
        operator()();
    }

    uint32_t operator()() {
        uint64_t oldState = state_;
        state_ = oldState * 6364136223846793005ULL + (inc_ | 1U);
        uint32_t xorShifted = static_cast<uint32_t>(((oldState >> 18U) ^ oldState) >> 27U);
        uint32_t rot = static_cast<uint32_t>(oldState >> 59U);
        return (xorShifted >> rot) | (xorShifted << ((-static_cast<int>(rot)) & 31));
    }

    float Float() {
        return static_cast<float>(operator()()) / 4294967296.0f; // [0, 1)
    }

    float Float(float min, float max) {
        return min + Float() * (max - min);
    }

    static constexpr uint32_t min() { return 0; }
    static constexpr uint32_t max() { return 0xFFFFFFFF; }

private:
    uint64_t state_ = 0;
    uint64_t inc_ = 0;
};

// Distribution functions — work with any RNG
template <typename RNG>
float UniformFloat(RNG& rng, float min, float max) {
    return min + rng.Float() * (max - min);
}

template <typename RNG>
float3 UniformInSphere(RNG& rng) {
    // Rejection sampling
    for (;;) {
        float3 v{UniformFloat(rng, -1.0f, 1.0f),
                 UniformFloat(rng, -1.0f, 1.0f),
                 UniformFloat(rng, -1.0f, 1.0f)};
        if (LengthSquared(v) <= 1.0f) {
            return v;
        }
    }
}

template <typename RNG>
float3 UniformOnSphere(RNG& rng) {
    return Normalize(UniformInSphere(rng));
}

template <typename RNG>
float3 UniformInHemisphere(RNG& rng, float3 normal) {
    float3 v = UniformOnSphere(rng);
    return Dot(v, normal) >= 0.0f ? v : -v;
}

template <typename RNG>
float2 UniformInDisk(RNG& rng) {
    // Concentric disk mapping (no rejection)
    float u = UniformFloat(rng, -1.0f, 1.0f);
    float v = UniformFloat(rng, -1.0f, 1.0f);
    if (u == 0.0f && v == 0.0f) return {0, 0};
    float r, theta;
    if (std::abs(u) >= std::abs(v)) {
        r = u;
        theta = (kPi / 4.0f) * (v / u);
    } else {
        r = v;
        theta = (kPi / 2.0f) - (kPi / 4.0f) * (u / v);
    }
    return {r * std::cos(theta), r * std::sin(theta)};
}

} // namespace math
} // namespace duct
