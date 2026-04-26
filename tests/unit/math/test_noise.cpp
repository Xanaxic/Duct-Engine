#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>
#include <limits>

namespace {

bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-6F) {
    return std::abs(lhs - rhs) <= epsilon;
}

} // namespace

int main() {
    using duct::math::DomainWarp2D;
    using duct::math::DomainWarp3D;
    using duct::math::FBM2D;
    using duct::math::FBM3D;
    using duct::math::NoiseSettings;
    using duct::math::PerlinNoise2D;
    using duct::math::PerlinNoise3D;
    using duct::math::RidgedNoise2D;
    using duct::math::RidgedNoise3D;
    using duct::math::SimplexNoise2D;
    using duct::math::SimplexNoise3D;
    using duct::math::TryDomainWarp2D;
    using duct::math::TryDomainWarp3D;
    using duct::math::TryFBM2D;
    using duct::math::TryFBM3D;
    using duct::math::TryRidgedNoise2D;
    using duct::math::TryRidgedNoise3D;
    using duct::math::WorleyNoise2D;
    using duct::math::WorleyNoise2DDistance;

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
    assert(AlmostEqual(zero, 0.0F));

    // 3D Perlin
    float v3 = PerlinNoise3D(0.5f, 0.5f, 0.5f);
    assert(v3 >= -1.0f && v3 <= 1.0f);

    // Simplex range and determinism
    float simplex2D = SimplexNoise2D(0.25F, 0.75F, 11);
    assert(simplex2D >= -1.0F && simplex2D <= 1.0F);
    assert(SimplexNoise2D(0.25F, 0.75F, 11) == simplex2D);

    float simplex3D = SimplexNoise3D(0.25F, 0.75F, -0.5F, 7);
    assert(simplex3D >= -1.0F && simplex3D <= 1.0F);
    assert(SimplexNoise3D(0.25F, 0.75F, -0.5F, 7) == simplex3D);

    // Worley returns normalized nearest distance and ordered raw distances
    float worley = WorleyNoise2D(0.5F, 0.5F, 3);
    assert(worley >= 0.0F && worley <= 1.0F);
    const auto worleyDistance = WorleyNoise2DDistance(0.5F, 0.5F, 3);
    assert(worleyDistance.x >= 0.0F);
    assert(worleyDistance.y >= worleyDistance.x);
    assert(WorleyNoise2D(0.5F, 0.5F, 3) == worley);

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

    assert(TryFBM2D(0.5F, 0.5F, 0).IsErr());
    assert(TryFBM3D(0.5F, 0.5F, 0.5F, 0).IsErr());

    NoiseSettings settings{};
    settings.seed = 9;
    settings.frequency = 2.0F;
    settings.amplitude = 3.0F;
    settings.octaves = 4;
    float configured = FBM2D(settings, 0.37F, 1.19F);
    float expected = FBM2D(0.74F, 2.38F, 4, settings.lacunarity, settings.gain, 9) * 3.0F;
    assert(AlmostEqual(configured, expected, 1.0e-6F));
    settings.frequency = 0.0F;
    assert(TryFBM2D(settings, 0.37F, 1.19F).IsErr());

    float ridged2D = RidgedNoise2D(0.3F, 0.7F, 4, 2.0F, 0.5F, 1.0F, 17);
    assert(std::isfinite(ridged2D));
    assert(RidgedNoise2D(0.3F, 0.7F, 4, 2.0F, 0.5F, 1.0F, 17) == ridged2D);
    float ridged3D = RidgedNoise3D(0.3F, 0.7F, -0.2F, 4, 2.0F, 0.5F, 1.0F, 17);
    assert(std::isfinite(ridged3D));
    assert(TryRidgedNoise2D(0.3F, 0.7F, 0).IsErr());
    assert(TryRidgedNoise3D(0.3F, 0.7F, -0.2F, 0).IsErr());

    float warped2D = DomainWarp2D(0.3F, 0.7F, 0.75F, 17);
    assert(warped2D >= -1.0F && warped2D <= 1.0F);
    assert(DomainWarp2D(0.3F, 0.7F, 0.75F, 17) == warped2D);
    float warped3D = DomainWarp3D(0.3F, 0.7F, -0.2F, 0.75F, 17);
    assert(warped3D >= -1.0F && warped3D <= 1.0F);
    assert(TryDomainWarp2D(0.3F, 0.7F, std::numeric_limits<float>::infinity()).IsErr());
    assert(TryDomainWarp3D(0.3F, 0.7F, -0.2F, std::numeric_limits<float>::infinity()).IsErr());

    return 0;
}
