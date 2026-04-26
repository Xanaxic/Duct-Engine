#include "engine/core/math/random.h"

#include <cassert>
#include <cmath>

int main() {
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
    assert(rng1() == rng2());
    assert(rng1() == rng2());

    // Float output in [0, 1)
    PCG32 rng(12345);
    bool allInRange = true;
    for (int i = 0; i < 10000; ++i) {
        float f = rng.Float();
        if (f < 0.0f || f >= 1.0f)
            allInRange = false;
    }
    assert(allInRange);

    float mean = 0.0F;
    for (int i = 0; i < 100000; ++i) {
        mean += rng.Float();
    }
    mean /= 100000.0F;
    assert(mean > 0.49F && mean < 0.51F);

    // Float(min, max) range
    allInRange = true;
    for (int i = 0; i < 10000; ++i) {
        float f = rng.Float(5.0f, 10.0f);
        if (f < 5.0f || f > 10.0f)
            allInRange = false;
    }
    assert(allInRange);

    // UniformFloat helper
    float u = UniformFloat(rng, -1.0f, 1.0f);
    assert(u >= -1.0f && u <= 1.0f);

    // UniformInSphere: all points inside unit sphere
    bool allInside = true;
    for (int i = 0; i < 1000; ++i) {
        float3 p = UniformInSphere(rng);
        if (duct::math::LengthSquared(p) > 1.0f)
            allInside = false;
    }
    assert(allInside);

    // UniformOnSphere: all points on unit sphere surface
    bool allOnSurface = true;
    for (int i = 0; i < 1000; ++i) {
        float3 p = UniformOnSphere(rng);
        float len2 = duct::math::LengthSquared(p);
        if (len2 < 0.99f || len2 > 1.01f)
            allOnSurface = false;
    }
    assert(allOnSurface);

    // UniformInHemisphere: all point up relative to normal
    float3 up{0, 1, 0};
    bool allUp = true;
    for (int i = 0; i < 1000; ++i) {
        float3 dir = UniformInHemisphere(rng, up);
        if (Dot(dir, up) < 0.0f)
            allUp = false;
    }
    assert(allUp);

    bool allOnHemisphere = true;
    for (int i = 0; i < 1000; ++i) {
        float3 dir = UniformOnHemisphere(rng, up);
        const float len2 = duct::math::LengthSquared(dir);
        if (Dot(dir, up) < 0.0F || len2 < 0.99F || len2 > 1.01F) {
            allOnHemisphere = false;
        }
    }
    assert(allOnHemisphere);

    // UniformInDisk: all in unit disk
    bool allInDisk = true;
    for (int i = 0; i < 1000; ++i) {
        auto p = UniformInDisk(rng);
        if (p.x * p.x + p.y * p.y > 1.0f)
            allInDisk = false;
    }
    assert(allInDisk);

    float normalMean = 0.0F;
    for (int i = 0; i < 10000; ++i) {
        normalMean += NormalFloat(rng);
    }
    normalMean /= 10000.0F;
    assert(std::abs(normalMean) < 0.05F);

    // Different seeds → different sequences
    PCG32 rng3(1);
    PCG32 rng4(2);
    bool different = false;
    for (int i = 0; i < 10; ++i) {
        if (rng3() != rng4())
            different = true;
    }
    assert(different);

    Xoshiro256Plus xoshiro1(42);
    Xoshiro256Plus xoshiro2(42);
    assert(xoshiro1() == xoshiro2());
    assert(std::abs(xoshiro1.Double() - xoshiro2.Double()) < 1.0e-12);

    Xoshiro256Plus jumped(42);
    const uint64_t beforeJump = jumped();
    jumped.Jump();
    const uint64_t afterJump = jumped();
    assert(beforeJump != afterJump);

    // PCG32 Advance: advancing n steps = calling operator() n times
    PCG32 rngA(42);
    PCG32 rngB(42);
    rngB.Advance(100);
    for (int i = 0; i < 100; ++i)
        rngA();
    assert(rngA() == rngB());

    // Advance by 0 is a no-op
    PCG32 rngC(42);
    PCG32 rngD(42);
    rngC.Advance(0);
    assert(rngC() == rngD());

    return 0;
}
