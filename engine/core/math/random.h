#pragma once

#include "constants.h"
#include "vec2.h"
#include "vec3.h"

#include <cmath>
#include <cstdint>

namespace duct {
namespace math {

namespace detail {

[[nodiscard]] inline uint64_t RotateLeft64(uint64_t value, int shift) {
    return (value << shift) | (value >> (64 - shift));
}

[[nodiscard]] inline uint64_t SplitMix64(uint64_t& state) {
    uint64_t value = (state += 0x9E3779B97F4A7C15ULL);
    value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31U);
}

[[nodiscard]] inline float3 BuildTangent(float3 normal) {
    const float3 reference =
        std::abs(normal.z) < 0.999F ? float3{0.0F, 0.0F, 1.0F} : float3{0.0F, 1.0F, 0.0F};
    return Normalize(Cross(reference, normal));
}

[[nodiscard]] inline float3 TransformFromHemisphereBasis(float2 diskPoint, float z, float3 normal) {
    float3 safeNormal = Normalize(normal);
    if (LengthSquared(safeNormal) <= kEpsilon) {
        safeNormal = float3{0.0F, 1.0F, 0.0F};
    }

    const float3 tangent = BuildTangent(safeNormal);
    const float3 bitangent = Cross(safeNormal, tangent);
    return tangent * diskPoint.x + bitangent * diskPoint.y + safeNormal * z;
}

} // namespace detail

// PCG32: fast, high-quality random number generator (Permuted Congruential Generator)
class PCG32 {
  public:
    using result_type = uint32_t;

    explicit PCG32(uint64_t seed = 0x853C49E6748FEA9BULL) { Seed(seed); }

    void Seed(uint64_t seed) {
        state_ = 0U;
        inc_ = (seed << 1U) | 1U;
        operator()();
        state_ += seed;
        operator()();
    }

    // Fast-forward the generator by `delta` steps without computing intermediate values.
    // Equivalent to calling operator() delta times but O(log delta) via jump-ahead.
    void Advance(uint64_t delta) {
        // Linear congruential generators support efficient jump-ahead:
        // state = a^n * state + (a^n-1)/(a-1) * c   (mod 2^64)
        // For PCG, advance the underlying LCG state, leaving inc_ unchanged.
        uint64_t curMult = 6364136223846793005ULL;
        uint64_t curAdd = (inc_ | 1U);
        uint64_t accMult = 1ULL;
        uint64_t accAdd = 0ULL;

        while (delta > 0) {
            if (delta & 1U) {
                accMult = accMult * curMult;
                accAdd = accAdd * curMult + curAdd;
            }
            curAdd = curAdd * (curMult + 1ULL);
            curMult = curMult * curMult;
            delta >>= 1U;
        }

        state_ = accMult * state_ + accAdd;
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

    float Float(float min, float max) { return min + Float() * (max - min); }

    static constexpr uint32_t min() { return 0; }
    static constexpr uint32_t max() { return 0xFFFFFFFF; }

  private:
    uint64_t state_ = 0;
    uint64_t inc_ = 0;
};

// Xoshiro256+: long-period RNG suitable for procedural generation.
class Xoshiro256Plus {
  public:
    using result_type = uint64_t;

    explicit Xoshiro256Plus(uint64_t seed = 0) { Seed(seed); }

    void Seed(uint64_t seed) {
        uint64_t state = seed;
        for (uint64_t& word : state_) {
            word = detail::SplitMix64(state);
        }
    }

    uint64_t operator()() {
        const uint64_t result = state_[0] + state_[3];

        const uint64_t t = state_[1] << 17U;

        state_[2] ^= state_[0];
        state_[3] ^= state_[1];
        state_[1] ^= state_[2];
        state_[0] ^= state_[3];

        state_[2] ^= t;
        state_[3] = detail::RotateLeft64(state_[3], 45);
        return result;
    }

    [[nodiscard]] double Double() {
        return static_cast<double>(operator()() >> 11U) * (1.0 / 9007199254740992.0);
    }

    [[nodiscard]] float Float() { return static_cast<float>(Double()); }

    [[nodiscard]] float Float(float min, float max) { return min + Float() * (max - min); }

    void Jump() {
        constexpr uint64_t kJump[] = {
            0x180EC6D33CFD0ABAULL,
            0xD5A61266F0C9392CULL,
            0xA9582618E03FC9AAULL,
            0x39ABDC4529B1661CULL,
        };

        uint64_t nextState[4] = {};
        for (uint64_t jump : kJump) {
            for (int bit = 0; bit < 64; ++bit) {
                if ((jump & (1ULL << bit)) != 0ULL) {
                    nextState[0] ^= state_[0];
                    nextState[1] ^= state_[1];
                    nextState[2] ^= state_[2];
                    nextState[3] ^= state_[3];
                }
                operator()();
            }
        }

        state_[0] = nextState[0];
        state_[1] = nextState[1];
        state_[2] = nextState[2];
        state_[3] = nextState[3];
    }

    static constexpr uint64_t min() { return 0ULL; }
    static constexpr uint64_t max() { return 0xFFFFFFFFFFFFFFFFULL; }

  private:
    uint64_t state_[4] = {};
};

// Distribution functions — work with any RNG
template <typename RNG> float UniformFloat(RNG& rng, float min, float max) {
    return min + rng.Float() * (max - min);
}

template <typename RNG> float3 UniformInSphere(RNG& rng) {
    // Rejection sampling
    for (;;) {
        float3 v{UniformFloat(rng, -1.0f, 1.0f), UniformFloat(rng, -1.0f, 1.0f),
                 UniformFloat(rng, -1.0f, 1.0f)};
        if (LengthSquared(v) <= 1.0f) {
            return v;
        }
    }
}

template <typename RNG> float3 UniformOnSphere(RNG& rng) {
    return Normalize(UniformInSphere(rng));
}

template <typename RNG> float2 UniformInDisk(RNG& rng) {
    // Concentric disk mapping (no rejection)
    float u = UniformFloat(rng, -1.0f, 1.0f);
    float v = UniformFloat(rng, -1.0f, 1.0f);
    if (u == 0.0f && v == 0.0f)
        return {0, 0};
    float r = 0.0F;
    float theta = 0.0F;
    if (std::abs(u) >= std::abs(v)) {
        r = u;
        theta = (kPi / 4.0f) * (v / u);
    } else {
        r = v;
        theta = (kPi / 2.0f) - (kPi / 4.0f) * (u / v);
    }
    return {r * std::cos(theta), r * std::sin(theta)};
}

template <typename RNG> float3 UniformOnHemisphere(RNG& rng, float3 normal) {
    float3 value = UniformOnSphere(rng);
    return Dot(value, normal) >= 0.0F ? value : -value;
}

template <typename RNG> float3 UniformInHemisphere(RNG& rng, float3 normal) {
    const float2 diskPoint = UniformInDisk(rng);
    const float diskRadiusSquared = LengthSquared(diskPoint);
    const float z = std::sqrt(diskRadiusSquared < 1.0F ? (1.0F - diskRadiusSquared) : 0.0F);
    return detail::TransformFromHemisphereBasis(diskPoint, z, normal);
}

template <typename RNG> float3 CosineWeightedHemisphere(RNG& rng, float3 normal) {
    return UniformInHemisphere(rng, normal);
}

template <typename RNG> float NormalFloat(RNG& rng, float mean = 0.0F, float stddev = 1.0F) {
    float u1 = rng.Float();
    if (u1 < kEpsilon) {
        u1 = kEpsilon;
    } else if (u1 > 1.0F - kEpsilon) {
        u1 = 1.0F - kEpsilon;
    }
    const float u2 = rng.Float();
    const float radius = std::sqrt(-2.0F * std::log(u1));
    const float theta = kTwoPi * u2;
    return mean + stddev * radius * std::cos(theta);
}

} // namespace math
} // namespace duct
