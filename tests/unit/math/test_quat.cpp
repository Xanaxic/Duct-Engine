#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

namespace {

bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-4F) {
    return std::abs(lhs - rhs) <= epsilon;
}

} // namespace

int main() {
    using duct::math::Dot;
    using duct::math::Quat;
    using duct::math::float3;

    const Quat identity = Quat::Identity();
    const float3 unchanged = identity.RotateVector(float3{1.0F, 2.0F, 3.0F});
    assert(AlmostEqual(unchanged.x, 1.0F));
    assert(AlmostEqual(unchanged.y, 2.0F));
    assert(AlmostEqual(unchanged.z, 3.0F));

    const Quat z90 = Quat::FromAxisAngle(float3{0.0F, 0.0F, 1.0F}, duct::math::kHalfPi);
    const float3 rotated = z90.RotateVector(float3{1.0F, 0.0F, 0.0F});
    assert(AlmostEqual(rotated.x, 0.0F, 1.0e-3F));
    assert(AlmostEqual(rotated.y, 1.0F, 1.0e-3F));

    const Quat z180 = Quat::FromAxisAngle(float3{0.0F, 0.0F, 1.0F}, duct::math::kPi);
    const Quat halfway = Quat::Slerp(identity, z180, 0.5F);
    const float3 halfwayVector = halfway.RotateVector(float3{1.0F, 0.0F, 0.0F});
    assert(AlmostEqual(halfwayVector.x, 0.0F, 1.0e-3F));
    assert(AlmostEqual(std::abs(halfwayVector.y), 1.0F, 1.0e-3F));

    const Quat unnormalized{0.0F, 0.0F, 0.5F, 0.5F};
    const Quat normalized = unnormalized.Normalized();
    assert(AlmostEqual(Dot(normalized, normalized), 1.0F));

    const duct::math::float3x3 matrix = duct::math::ToMat3(z90);
    const Quat reconstructed = Quat::FromMat3(matrix).Normalized();
    assert(AlmostEqual(std::abs(Dot(reconstructed, z90.Normalized())), 1.0F, 1.0e-3F));

    // Equality
    assert(Quat::Identity() == Quat::Identity());
    const Quat testQ{1.0F, 2.0F, 3.0F, 4.0F};
    assert(testQ == testQ);
    assert(!(testQ == Quat::Identity()));
    assert(testQ != Quat::Identity());

    // Unary negation
    const Quat neg = -Quat{1.0F, -2.0F, 3.0F, -4.0F};
    assert(AlmostEqual(neg.x, -1.0F));
    assert(AlmostEqual(neg.y, 2.0F));
    assert(AlmostEqual(neg.z, -3.0F));
    assert(AlmostEqual(neg.w, 4.0F));

    return 0;
}
