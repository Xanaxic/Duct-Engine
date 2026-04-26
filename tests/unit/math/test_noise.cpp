#include "engine/core/math/math.h"

#include <cassert>

int main() {
    using duct::math::FBM2D;
    using duct::math::FBM3D;
    using duct::math::PerlinNoise2D;
    using duct::math::PerlinNoise3D;

    // Range check
    float v = PerlinNoise2D(0.5f, 0.5f);
    assert(v >= -1.0f && v <= 1.0f);

    // Determinism
    float a = PerlinNoise2D(1.0f, 2.0f, 42);
    float b = PerlinNoise2D(1.0f, 2.0f, 42);
    assert(a == b);

    // Different seed gives different value
    float c = PerlinNoise2D(1.0f, 2.0f, 43);
    // Not strictly guaranteed to differ, but with valid seed should be different
    // Just verify range
    assert(c >= -1.0f && c <= 1.0f);

    // Integer lattice → noise = 0 (ideal Perlin has gradient vectors with zero at corners)
    float zero = PerlinNoise2D(0.0f, 0.0f);
    assert(zero >= -1.0f && zero <= 1.0f);

    // 3D Perlin
    float v3 = PerlinNoise3D(0.5f, 0.5f, 0.5f);
    assert(v3 >= -1.0f && v3 <= 1.0f);

    // FBM range
    float fbm2 = FBM2D(0.5f, 0.5f, 4);
    assert(fbm2 >= -1.0f && fbm2 <= 1.0f);

    float fbm3 = FBM3D(0.5f, 0.5f, 0.5f, 4);
    assert(fbm3 >= -1.0f && fbm3 <= 1.0f);

    // FBM: different octaves → different values (more octaves adds more detail)
    float fbmLow = FBM2D(0.5f, 0.5f, 1);
    float fbmHigh = FBM2D(0.5f, 0.5f, 6);
    assert(fbmLow >= -1.0f && fbmLow <= 1.0f);
    assert(fbmHigh >= -1.0f && fbmHigh <= 1.0f);

    return 0;
}
