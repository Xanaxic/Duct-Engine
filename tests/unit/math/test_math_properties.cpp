#include "engine/core/math/math.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <gtest/gtest.h>

namespace {
bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) <= epsilon;
}

uint64_t ParseSeedText(const char* seedText, uint64_t defaultSeed) {
    if (seedText == nullptr || seedText[0] == '\0') {
        return defaultSeed;
    }

    char* end = nullptr;
    const unsigned long long parsed = std::strtoull(seedText, &end, 0);
    if (end == seedText || *end != '\0') {
        return defaultSeed;
    }
    return static_cast<uint64_t>(parsed);
}

uint64_t PropertySeed() {
    constexpr uint64_t kDefaultSeed = 0xD0C7E5EED1234ULL;
#if defined(_MSC_VER)
    char* seedText = nullptr;
    size_t seedTextLength = 0;
    if (_dupenv_s(&seedText, &seedTextLength, "DUCT_MATH_PROPERTY_SEED") != 0) {
        return kDefaultSeed;
    }
    const uint64_t seed = ParseSeedText(seedText, kDefaultSeed);
    std::free(seedText);
    return seed;
#else
    return ParseSeedText(std::getenv("DUCT_MATH_PROPERTY_SEED"), kDefaultSeed);
#endif
}

void PrintVec3(const char* label, duct::math::float3 value) {
    std::printf("%s=(%0.6f,%0.6f,%0.6f)", label, value.x, value.y, value.z);
}

void FlushBeforeEXPECT_TRUE() {
    std::fflush(stdout);
}
} // namespace

TEST(MathProperties, CoversBehavior) {
    using duct::math::Cross;
    using duct::math::Dot;
    using duct::math::float3;
    using duct::math::float3x3;
    using duct::math::float4x4;
    using duct::math::Length;
    using duct::math::NearlyEqual;
    using duct::math::Normalize;
    using duct::math::Quat;

    // M * Inverse(M) ≈ Identity
    {
        float4x4 m =
            float4x4::TRS(float3{1, 2, 3}, Quat::FromAxisAngle(Normalize(float3{1, 1, 1}), 1.2F),
                          float3{2, 1, 0.5F});
        float4x4 inv = m.TryInverse().Unwrap();
        float4x4 product = m * inv;
        EXPECT_TRUE(NearlyEqual(product, float4x4::Identity(), 1e-3F));
    }

    // float3x3 * Inverse ≈ Identity
    {
        float3x3 m = float3x3::Identity();
        m.m[0][0] = 2.0F;
        m.m[1][1] = 3.0F;
        m.m[2][2] = 1.0F;
        float3x3 inv = m.TryInverse().Unwrap();
        float3x3 product = m * inv;
        EXPECT_TRUE(NearlyEqual(product, float3x3::Identity(), 1e-3F));
    }

    // Normalize(v) → length == 1 or degenerate
    {
        float3 v = Normalize(float3{3, 4, 5});
        float len = Length(v);
        EXPECT_TRUE(AlmostEqual(len, 1.0F));
    }
    {
        float3 zero = Normalize(float3{0, 0, 0});
        EXPECT_TRUE(Length(zero) < 1e-6F);
    }

    // Quat → Mat3 → Quat preserves rotation equivalence
    {
        Quat q = Quat::FromAxisAngle(Normalize(float3{0, 1, 0}), 0.75F);
        float3x3 m = ToMat3(q);
        Quat recovered = Quat::FromMat3(m);
        float dot = Dot(q.Normalized(), recovered.Normalized());
        EXPECT_TRUE(std::abs(dot) > 0.9999F); // same or antipodal
    }

    // Cross(a,b) is orthogonal to both a and b
    {
        float3 a{1, 0, 0};
        float3 b{0, 1, 0};
        float3 c = Cross(a, b);
        EXPECT_TRUE(std::abs(Dot(c, a)) < 1e-6F);
        EXPECT_TRUE(std::abs(Dot(c, b)) < 1e-6F);
    }

    // Dot(a,b) = |a||b|cos(theta) — range check
    {
        float3 a{1, 2, 3};
        float3 b{4, 5, 6};
        float d = Dot(a, b);
        float la = Length(a);
        float lb = Length(b);
        EXPECT_TRUE(d >= -la * lb - 1e-6F && d <= la * lb + 1e-6F);
    }

    // --- Seed-based random property testing ---
    // Set DUCT_MATH_PROPERTY_SEED to replay a failure with the printed seed.
    {
        uint64_t seed = PropertySeed();
        std::printf("  [property] random seed = %llu\n", static_cast<unsigned long long>(seed));

        duct::math::PCG32 rng(seed);

        // Property: M * Inverse(M) ≈ Identity for random TRS matrices
        for (int i = 0; i < 200; ++i) {
            float3 pos{UniformFloat(rng, -100.0F, 100.0F), UniformFloat(rng, -100.0F, 100.0F),
                       UniformFloat(rng, -100.0F, 100.0F)};
            float3 axis =
                Normalize(float3{UniformFloat(rng, -1.0F, 1.0F), UniformFloat(rng, -1.0F, 1.0F),
                                 UniformFloat(rng, -1.0F, 1.0F)});
            float angle = UniformFloat(rng, 0.0F, 2.0F * duct::math::kPi);
            float3 scale{UniformFloat(rng, 0.1F, 5.0F), UniformFloat(rng, 0.1F, 5.0F),
                         UniformFloat(rng, 0.1F, 5.0F)};

            float4x4 m = float4x4::TRS(pos, Quat::FromAxisAngle(axis, angle), scale);
            float4x4 inv = m.TryInverse().Unwrap();
            float4x4 product = m * inv;
            if (!NearlyEqual(product, float4x4::Identity(), 1e-2F)) {
                std::printf("  FAIL: M * Inv(M) != I seed=%llu iteration=%d ",
                            static_cast<unsigned long long>(seed), i);
                PrintVec3("pos", pos);
                std::printf(" ");
                PrintVec3("axis", axis);
                std::printf(" angle=%0.6f ", angle);
                PrintVec3("scale", scale);
                std::printf("\n");
                FlushBeforeEXPECT_TRUE();
                EXPECT_TRUE(false);
            }
        }

        // Property: Normalize produces unit vectors for non-zero inputs
        for (int i = 0; i < 200; ++i) {
            float3 v{UniformFloat(rng, -10.0F, 10.0F), UniformFloat(rng, -10.0F, 10.0F),
                     UniformFloat(rng, -10.0F, 10.0F)};
            if (LengthSquared(v) < 1e-6F)
                continue;
            float3 norm = Normalize(v);
            if (!AlmostEqual(Length(norm), 1.0F, 1e-4F)) {
                std::printf("  FAIL: Normalize seed=%llu iteration=%d ",
                            static_cast<unsigned long long>(seed), i);
                PrintVec3("input", v);
                std::printf(" length=%0.6f\n", Length(norm));
                FlushBeforeEXPECT_TRUE();
                EXPECT_TRUE(false);
            }
        }

        // Property: Cross product is orthogonal to inputs
        for (int i = 0; i < 200; ++i) {
            float3 a{UniformFloat(rng, -1.0F, 1.0F), UniformFloat(rng, -1.0F, 1.0F),
                     UniformFloat(rng, -1.0F, 1.0F)};
            float3 b{UniformFloat(rng, -1.0F, 1.0F), UniformFloat(rng, -1.0F, 1.0F),
                     UniformFloat(rng, -1.0F, 1.0F)};
            if (LengthSquared(Cross(a, b)) < 1e-8F)
                continue;
            float3 c = Cross(a, b);
            if (std::abs(Dot(c, a)) > 1e-4F || std::abs(Dot(c, b)) > 1e-4F) {
                std::printf("  FAIL: Cross orthogonality seed=%llu iteration=%d ",
                            static_cast<unsigned long long>(seed), i);
                PrintVec3("a", a);
                std::printf(" ");
                PrintVec3("b", b);
                std::printf(" ");
                PrintVec3("cross", c);
                std::printf(" dotA=%0.6f dotB=%0.6f\n", Dot(c, a), Dot(c, b));
                FlushBeforeEXPECT_TRUE();
                EXPECT_TRUE(false);
            }
        }
    }
}
