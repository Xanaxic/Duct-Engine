#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

namespace {

bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-5F) {
    return std::abs(lhs - rhs) <= epsilon;
}

} // namespace

int main() {
    using duct::math::float3;
    using duct::math::float3x3;

    const float3x3 identity = float3x3::Identity();
    const float3 transformed = identity * float3{2.0F, 3.0F, 4.0F};
    assert(AlmostEqual(transformed.x, 2.0F));
    assert(AlmostEqual(transformed.y, 3.0F));
    assert(AlmostEqual(transformed.z, 4.0F));

    const float3x3 scale = float3x3::FromColumns(
        float3{2.0F, 0.0F, 0.0F}, float3{0.0F, 3.0F, 0.0F}, float3{0.0F, 0.0F, 4.0F});
    assert(AlmostEqual(scale.Determinant(), 24.0F));

    const float3x3 scaleInverse = scale.Inverse();
    const float3x3 product = scale * scaleInverse;
    assert(AlmostEqual(product.m[0][0], 1.0F));
    assert(AlmostEqual(product.m[1][1], 1.0F));
    assert(AlmostEqual(product.m[2][2], 1.0F));

    const auto tryScaleInverse = scale.TryInverse();
    assert(tryScaleInverse.IsOk());
    assert(AlmostEqual(tryScaleInverse.Unwrap().m[0][0], 0.5F));

    const float3x3 singular = float3x3::FromColumns(
        float3{1.0F, 0.0F, 0.0F}, float3{2.0F, 0.0F, 0.0F}, float3{0.0F, 0.0F, 1.0F});
    const auto singularInverse = singular.TryInverse();
    assert(singularInverse.IsErr());

    const float3x3 transposed = scale.Transposed();
    assert(AlmostEqual(transposed.m[0][1], scale.m[1][0]));
    assert(AlmostEqual(transposed.m[1][2], scale.m[2][1]));

    // Equality
    assert(float3x3::Identity() == float3x3::Identity());

    // Negation
    const float3x3 negated = -float3x3::Identity();
    assert(AlmostEqual(negated.m[0][0], -1.0F));
    assert(AlmostEqual(negated.m[1][1], -1.0F));
    assert(AlmostEqual(negated.m[2][2], -1.0F));
    assert(AlmostEqual(negated.m[0][1], 0.0F));

    // Inequality
    assert(!(float3x3::Identity() == negated));
    assert(float3x3::Identity() != negated);

    // FromRows
    const float3x3 fromRows = float3x3::FromRows(
        float3{1.0F, 0.0F, 0.0F}, float3{0.0F, 2.0F, 0.0F}, float3{0.0F, 0.0F, 3.0F});
    assert(AlmostEqual(fromRows.m[0][0], 1.0F));
    assert(AlmostEqual(fromRows.m[1][1], 2.0F));
    assert(AlmostEqual(fromRows.m[2][2], 3.0F));

    return 0;
}
