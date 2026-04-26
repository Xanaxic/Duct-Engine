#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>
#include <vector>

namespace {
bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) <= epsilon;
}
} // namespace

int main() {
    using duct::math::CatmullRom;
    using duct::math::CatmullRomSpline;
    using duct::math::CubicBezier;
    using duct::math::CubicBezierDerivative;
    using duct::math::CubicBezierSegment;
    using duct::math::Distance;
    using duct::math::float3;
    using duct::math::Hermite;
    using duct::math::HermiteSegment;

    // Catmull-Rom: at t=0 result is p1, at t=1 result is p2
    assert(AlmostEqual(CatmullRom(0.0f, 1.0f, 2.0f, 3.0f, 0.0f), 1.0f));
    assert(AlmostEqual(CatmullRom(0.0f, 1.0f, 2.0f, 3.0f, 1.0f), 2.0f));

    // Catmull-Rom float3
    float3 cm0 =
        CatmullRom(float3{0, 0, 0}, float3{1, 1, 1}, float3{2, 2, 2}, float3{3, 3, 3}, 0.0f);
    assert(AlmostEqual(cm0.x, 1.0f));

    // Cubic Bezier: at t=0 result is p0, at t=1 result is p3
    assert(AlmostEqual(CubicBezier(0.0f, 1.0f, 2.0f, 3.0f, 0.0f), 0.0f));
    assert(AlmostEqual(CubicBezier(0.0f, 1.0f, 2.0f, 3.0f, 1.0f), 3.0f));

    // Cubic Bezier float3
    float3 bz =
        CubicBezier(float3{0, 0, 0}, float3{1, 0, 0}, float3{1, 1, 0}, float3{1, 1, 1}, 0.5f);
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

    // Catmull-Rom with alpha=0 (uniform, backward-compatible default)
    assert(AlmostEqual(CatmullRom(0.0f, 1.0f, 2.0f, 3.0f, 0.0f, 0.0F), 1.0f));
    assert(AlmostEqual(CatmullRom(0.0f, 1.0f, 2.0f, 3.0f, 1.0f, 0.0F), 2.0f));

    // Catmull-Rom with alpha=0.5 (centripetal): endpoints still correct
    assert(AlmostEqual(CatmullRom(0.0f, 1.0f, 2.0f, 3.0f, 0.0f, 0.5F), 1.0f));
    assert(AlmostEqual(CatmullRom(0.0f, 1.0f, 2.0f, 3.0f, 1.0f, 0.5F), 2.0f));

    // Catmull-Rom with alpha=1.0 (chordal): endpoints still correct
    assert(AlmostEqual(CatmullRom(0.0f, 1.0f, 2.0f, 3.0f, 0.0f, 1.0F), 1.0f));
    assert(AlmostEqual(CatmullRom(0.0f, 1.0f, 2.0f, 3.0f, 1.0F, 1.0F), 2.0f));

    // Different alphas produce different values for non-uniformly spaced points.
    // Use p0=0, p1=1, p2=3, p3=7 (distances: 1, 2, 4 — clearly non-uniform)
    float v0 = CatmullRom(0.0f, 1.0f, 3.0f, 7.0f, 0.5f, 0.0F);
    float v05 = CatmullRom(0.0f, 1.0f, 3.0f, 7.0f, 0.5f, 0.5F);
    float v1 = CatmullRom(0.0f, 1.0f, 3.0f, 7.0f, 0.5f, 1.0F);
    // All three should differ meaningfully
    bool allDifferent = (std::abs(v0 - v05) > 1e-4F) && (std::abs(v05 - v1) > 1e-4F);
    assert(allDifferent);

    // Catmull-Rom float3 with alpha
    float3 cmAlpha =
        CatmullRom(float3{0, 0, 0}, float3{1, 0, 0}, float3{2, 2, 0}, float3{3, 0, 0}, 0.5f, 0.5F);
    assert(cmAlpha.x > 0.0f && cmAlpha.y > 0.0f);

    CubicBezierSegment bezier{{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {2, 1, 0}};
    assert(bezier.TryApproximateLength(0).IsErr());
    assert(bezier.ApproximateLength(8) > 0.0F);
    assert(bezier.Sample(0.5F).tangent.x > 0.0F);

    HermiteSegment hermite{{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {1, 0, 0}};
    assert(hermite.TryApproximateLength(0).IsErr());
    assert(hermite.ApproximateLength(8) > 0.0F);

    CatmullRomSpline spline{{
        float3{0, 0, 0},
        float3{1, 0, 0},
        float3{2, 1, 0},
        float3{3, 0, 0},
        float3{4, 0, 0},
    }};
    assert(spline.SegmentCount() == 2);
    assert(spline.TryApproximateLength(0).IsErr());
    assert(spline.ApproximateLength(8) > 0.0F);
    assert(spline.TrySampleByDistance(1.0F, 0).IsErr());
    auto splineStart = spline.TrySampleByDistance(-1.0F, 8);
    assert(splineStart.IsOk());
    assert(AlmostEqual(splineStart.Unwrap().position.x, 1.0F));

    assert(spline.TryBuildArcLengthTable(0).IsErr());
    auto tableResult = spline.TryBuildArcLengthTable(32);
    assert(tableResult.IsOk());
    std::vector<float> table = tableResult.Unwrap();
    assert(table.size() == 33);
    assert(table.front() == 0.0F);
    assert(table.back() > 0.0F);
    assert(spline.TrySampleByDistanceTable(1.0F, {}).IsErr());
    std::vector<float> invalidTable{0.0F, 2.0F, 1.0F};
    assert(spline.TrySampleByDistanceTable(1.0F, invalidTable).IsErr());
    std::vector<float> shiftedTable{100.0F, 101.0F};
    assert(spline.TrySampleByDistanceTable(0.5F, shiftedTable).IsErr());
    auto tableSample = spline.TrySampleByDistanceTable(1.0F, table);
    assert(tableSample.IsOk());
    auto directSample = spline.TrySampleByDistance(1.0F, 32);
    assert(directSample.IsOk());
    assert(Distance(tableSample.Unwrap().position, directSample.Unwrap().position) < 0.1F);

    CatmullRomSpline invalidSpline{{float3{0, 0, 0}, float3{1, 0, 0}, float3{2, 0, 0}}};
    assert(invalidSpline.TryBuildArcLengthTable(8).IsErr());
    assert(invalidSpline.TrySampleByDistanceTable(0.0F, table).IsErr());

    return 0;
}
