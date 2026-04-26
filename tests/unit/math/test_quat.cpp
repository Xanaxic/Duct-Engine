#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

namespace {

bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-4F) {
    return std::abs(lhs - rhs) <= epsilon;
}

} // namespace

int main() {
    using duct::math::AngleAxis;
    using duct::math::AngularDistance;
    using duct::math::Dot;
    using duct::math::float3;
    using duct::math::FromToRotation;
    using duct::math::LookRotation;
    using duct::math::Nlerp;
    using duct::math::Quat;
    using duct::math::SwingTwistDecompose;
    using duct::math::ToEuler;
    using duct::math::TryFromToRotation;
    using duct::math::TryLookRotation;
    using duct::math::TrySwingTwistDecompose;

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

    // Nlerp keeps rotations normalized and handles antipodal quaternions.
    const Quat nlerped = Nlerp(identity, -identity, 0.5F);
    assert(AlmostEqual(Dot(nlerped, nlerped), 1.0F));

    // LookRotation points +Z toward the requested forward vector.
    const Quat lookForward = LookRotation(float3{0.0F, 0.0F, 1.0F});
    const float3 lookVector = lookForward.RotateVector(float3{0.0F, 0.0F, 1.0F});
    assert(AlmostEqual(lookVector.z, 1.0F, 1.0e-3F));
    assert(TryLookRotation(float3{0.0F, 0.0F, 0.0F}).IsErr());
    assert(TryLookRotation(float3{0.0F, 1.0F, 0.0F}, float3{0.0F, 1.0F, 0.0F}).IsErr());

    // FromToRotation covers parallel, anti-parallel and invalid zero-vector cases.
    const Quat xToZ = FromToRotation(float3{1.0F, 0.0F, 0.0F}, float3{0.0F, 0.0F, 1.0F});
    const float3 mapped = xToZ.RotateVector(float3{1.0F, 0.0F, 0.0F});
    assert(AlmostEqual(mapped.z, 1.0F, 1.0e-3F));
    const Quat xToNegativeX = FromToRotation(float3{1.0F, 0.0F, 0.0F}, float3{-1.0F, 0.0F, 0.0F});
    const float3 antiMapped = xToNegativeX.RotateVector(float3{1.0F, 0.0F, 0.0F});
    assert(AlmostEqual(antiMapped.x, -1.0F, 1.0e-3F));
    assert(TryFromToRotation(float3{0.0F, 0.0F, 0.0F}, float3{1.0F, 0.0F, 0.0F}).IsErr());

    // Euler extraction matches FromEuler for simple single-axis rotations.
    float pitch = 0.0F;
    float yaw = 0.0F;
    float roll = 0.0F;
    ToEuler(Quat::FromEuler(0.0F, 0.5F, 0.0F), pitch, yaw, roll);
    assert(AlmostEqual(pitch, 0.0F, 1.0e-3F));
    assert(AlmostEqual(yaw, 0.5F, 1.0e-3F));
    assert(AlmostEqual(roll, 0.0F, 1.0e-3F));

    // Swing-twist decomposition around Y preserves a pure Y twist.
    Quat swing;
    Quat twist;
    SwingTwistDecompose(Quat::FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, 0.5F),
                        float3{0.0F, 1.0F, 0.0F}, swing, twist);
    assert(AlmostEqual(AngularDistance(swing, Quat::Identity()), 0.0F, 1.0e-3F));
    assert(TrySwingTwistDecompose(identity, float3{0.0F, 0.0F, 0.0F}, swing, twist).IsErr());

    float angle = 0.0F;
    const float3 axis = AngleAxis(z90, angle);
    assert(AlmostEqual(axis.z, 1.0F, 1.0e-3F));
    assert(AlmostEqual(angle, duct::math::kHalfPi, 1.0e-3F));
    assert(AlmostEqual(AngularDistance(identity, z90), duct::math::kHalfPi, 1.0e-3F));

    return 0;
}
