#include "engine/core/math/random.h"

#include <cassert>
#include <cmath>

int main() {
    using duct::math::Dot;
    using duct::math::float3;
    using duct::math::PCG32;
    using duct::math::UniformFloat;
    using duct::math::UniformInDisk;
    using duct::math::UniformInHemisphere;
    using duct::math::UniformInSphere;
    using duct::math::UniformOnSphere;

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

    // UniformInDisk: all in unit disk
    bool allInDisk = true;
    for (int i = 0; i < 1000; ++i) {
        auto p = UniformInDisk(rng);
        if (p.x * p.x + p.y * p.y > 1.0f)
            allInDisk = false;
    }
    assert(allInDisk);

    // Different seeds → different sequences
    PCG32 rng3(1);
    PCG32 rng4(2);
    bool different = false;
    for (int i = 0; i < 10; ++i) {
        if (rng3() != rng4())
            different = true;
    }
    assert(different);

    return 0;
}
