#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

namespace {
bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) <= epsilon;
}
}

int main() {
    using duct::math::CatmullRom;
    using duct::math::CubicBezier;
    using duct::math::CubicBezierDerivative;
    using duct::math::Hermite;
    using duct::math::float3;

    // Catmull-Rom: at t=0 result is p1, at t=1 result is p2
    assert(AlmostEqual(CatmullRom(0.0f, 1.0f, 2.0f, 3.0f, 0.0f), 1.0f));
    assert(AlmostEqual(CatmullRom(0.0f, 1.0f, 2.0f, 3.0f, 1.0f), 2.0f));

    // Catmull-Rom float3
    float3 cm0 = CatmullRom(
        float3{0,0,0}, float3{1,1,1}, float3{2,2,2}, float3{3,3,3}, 0.0f);
    assert(AlmostEqual(cm0.x, 1.0f));

    // Cubic Bezier: at t=0 result is p0, at t=1 result is p3
    assert(AlmostEqual(CubicBezier(0.0f, 1.0f, 2.0f, 3.0f, 0.0f), 0.0f));
    assert(AlmostEqual(CubicBezier(0.0f, 1.0f, 2.0f, 3.0f, 1.0f), 3.0f));

    // Cubic Bezier float3
    float3 bz = CubicBezier(
        float3{0,0,0}, float3{1,0,0}, float3{1,1,0}, float3{1,1,1}, 0.5f);
    assert(bz.x > 0.0f && bz.z > 0.0f);

    // Bezier derivative
    float deriv = CubicBezierDerivative(0.0f, 1.0f, 2.0f, 3.0f, 0.0f);
    assert(AlmostEqual(deriv, 3.0f * (1.0f - 0.0f))); // at t=0, derivative = 3*(p1-p0)

    // Hermite: at t=0 result is p0
    assert(AlmostEqual(Hermite(0.0f, 1.0f, 1.0f, 0.0f, 0.0f), 0.0f));
    // Hermite: at t=1 result is p1
    assert(AlmostEqual(Hermite(0.0f, 1.0f, 1.0f, 0.0f, 1.0f), 1.0f));
    // Hermite: midpoint interpolation
    float hm = Hermite(0.0f, 1.0f, 1.0f, 0.0f, 0.5f);
    assert(hm > 0.0f && hm < 1.0f);

    return 0;
}
