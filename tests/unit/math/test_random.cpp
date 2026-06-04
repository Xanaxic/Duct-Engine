#include "engine/core/math/random.h"

#include <cmath>
#include <gtest/gtest.h>

TEST(Random, CoversBehavior) {
    using duct::math::Dot;
    using duct::math::float3;
    using duct::math::NormalFloat;
    using duct::math::PCG32;
    using duct::math::UniformFloat;
    using duct::math::UniformInDisk;
    using duct::math::UniformInHemisphere;
    using duct::math::UniformInSphere;
    using duct::math::UniformOnHemisphere;
    using duct::math::UniformOnSphere;
    using duct::math::Xoshiro256Plus;

    // Determinism: same seed → same sequence
    PCG32 rng1(42);
    PCG32 rng2(42);
    EXPECT_TRUE(rng1() == rng2());
    EXPECT_TRUE(rng1() == rng2());

    // Golden sequence: locks PCG32 algorithm changes across platforms.
    PCG32 goldenPcg(42);
    const uint32_t pcgExpected[] = {1085446021U, 176895750U, 789123591U, 1684778745U, 4229066268U};
    for (uint32_t expected : pcgExpected) {
        EXPECT_TRUE(goldenPcg() == expected);
    }

    // Float output in [0, 1)
    PCG32 rng(12345);
    bool allInRange = true;
    for (int i = 0; i < 10000; ++i) {
        float f = rng.Float();
        if (f < 0.0f || f >= 1.0f)
            allInRange = false;
    }
    EXPECT_TRUE(allInRange);

    float mean = 0.0F;
    for (int i = 0; i < 100000; ++i) {
        mean += rng.Float();
    }
    mean /= 100000.0F;
    EXPECT_TRUE(mean > 0.49F && mean < 0.51F);

    // Float(min, max) range
    allInRange = true;
    for (int i = 0; i < 10000; ++i) {
        float f = rng.Float(5.0f, 10.0f);
        if (f < 5.0f || f > 10.0f)
            allInRange = false;
    }
    EXPECT_TRUE(allInRange);

    // UniformFloat helper
    float u = UniformFloat(rng, -1.0f, 1.0f);
    EXPECT_TRUE(u >= -1.0f && u <= 1.0f);

    // UniformInSphere: all points inside unit sphere
    bool allInside = true;
    for (int i = 0; i < 1000; ++i) {
        float3 p = UniformInSphere(rng);
        if (duct::math::LengthSquared(p) > 1.0f)
            allInside = false;
    }
    EXPECT_TRUE(allInside);

    // UniformOnSphere: all points on unit sphere surface
    bool allOnSurface = true;
    for (int i = 0; i < 1000; ++i) {
        float3 p = UniformOnSphere(rng);
        float len2 = duct::math::LengthSquared(p);
        if (len2 < 0.99f || len2 > 1.01f)
            allOnSurface = false;
    }
    EXPECT_TRUE(allOnSurface);

    // UniformInHemisphere: all point up relative to normal
    float3 up{0, 1, 0};
    bool allUp = true;
    for (int i = 0; i < 1000; ++i) {
        float3 dir = UniformInHemisphere(rng, up);
        if (Dot(dir, up) < 0.0f)
            allUp = false;
    }
    EXPECT_TRUE(allUp);

    bool allOnHemisphere = true;
    for (int i = 0; i < 1000; ++i) {
        float3 dir = UniformOnHemisphere(rng, up);
        const float len2 = duct::math::LengthSquared(dir);
        if (Dot(dir, up) < 0.0F || len2 < 0.99F || len2 > 1.01F) {
            allOnHemisphere = false;
        }
    }
    EXPECT_TRUE(allOnHemisphere);

    // UniformInDisk: all in unit disk
    bool allInDisk = true;
    for (int i = 0; i < 1000; ++i) {
        auto p = UniformInDisk(rng);
        if (p.x * p.x + p.y * p.y > 1.0f)
            allInDisk = false;
    }
    EXPECT_TRUE(allInDisk);

    float normalMean = 0.0F;
    for (int i = 0; i < 10000; ++i) {
        normalMean += NormalFloat(rng);
    }
    normalMean /= 10000.0F;
    EXPECT_TRUE(std::abs(normalMean) < 0.05F);

    // Different seeds → different sequences
    PCG32 rng3(1);
    PCG32 rng4(2);
    bool different = false;
    for (int i = 0; i < 10; ++i) {
        if (rng3() != rng4())
            different = true;
    }
    EXPECT_TRUE(different);

    Xoshiro256Plus xoshiro1(42);
    Xoshiro256Plus xoshiro2(42);
    EXPECT_TRUE(xoshiro1() == xoshiro2());
    EXPECT_TRUE(std::abs(xoshiro1.Double() - xoshiro2.Double()) < 1.0e-12);

    Xoshiro256Plus goldenXoshiro(42);
    const uint64_t xoshiroExpected[] = {1581911519303979561ULL, 5726079574540882823ULL,
                                        1154208747244521758ULL, 5653213587482834094ULL,
                                        792451082057025ULL};
    for (uint64_t expected : xoshiroExpected) {
        EXPECT_TRUE(goldenXoshiro() == expected);
    }

    Xoshiro256Plus jumped(42);
    const uint64_t beforeJump = jumped();
    jumped.Jump();
    const uint64_t afterJump = jumped();
    EXPECT_TRUE(beforeJump != afterJump);

    // PCG32 Advance: advancing n steps = calling operator() n times
    PCG32 rngA(42);
    PCG32 rngB(42);
    rngB.Advance(100);
    for (int i = 0; i < 100; ++i)
        rngA();
    EXPECT_TRUE(rngA() == rngB());

    // Advance by 0 is a no-op
    PCG32 rngC(42);
    PCG32 rngD(42);
    rngC.Advance(0);
    EXPECT_TRUE(rngC() == rngD());

    // Determinism: two PCG32 seeded identically produce identical long sequences
    {
        PCG32 a(42);
        PCG32 b(42);
        for (int i = 0; i < 1000; ++i) {
            EXPECT_TRUE(a() == b());
            EXPECT_TRUE(a.Float() == b.Float());
        }
    }

    // Determinism: Xoshiro256+ same seed → same sequence
    {
        Xoshiro256Plus a(12345);
        Xoshiro256Plus b(12345);
        for (int i = 0; i < 500; ++i) {
            EXPECT_TRUE(a() == b());
        }
    }

    // Different algorithms produce different outputs (sanity check)
    {
        PCG32 pcg(42);
        Xoshiro256Plus xoshiro(42);
        EXPECT_TRUE(pcg() != static_cast<uint32_t>(xoshiro()));
    }
}
