#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>

TEST(QuatEuler, RoundTripPreservesOrientationAtYawSingularities) {
    using namespace duct::math;
    for (const float yaw : {-kHalfPi, kHalfPi}) {
        for (const float pitch : {0.35F, 0.78539816F, 1.05F}) {
            for (const float roll : {-0.4F, 0.0F, 0.3F}) {
                SCOPED_TRACE(testing::Message() << pitch << ", " << yaw << ", " << roll);
                const auto original = Quat::FromEuler(pitch, yaw, roll);
                float x = 0, y = 0, z = 0;
                ToEuler(original, x, y, z);
                const auto roundTrip = Quat::FromEuler(x, y, z);
                for (const auto axis : {float3{1, 0, 0}, float3{0, 1, 0}, float3{0, 0, 1}}) {
                    const auto expected = original.RotateVector(axis);
                    const auto actual = roundTrip.RotateVector(axis);
                    EXPECT_NEAR(actual.x, expected.x, 1.0e-5F);
                    EXPECT_NEAR(actual.y, expected.y, 1.0e-5F);
                    EXPECT_NEAR(actual.z, expected.z, 1.0e-5F);
                }
            }
        }
    }
}

namespace {

bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-4F) {
    return std::abs(lhs - rhs) <= epsilon;
}

} // namespace

TEST(Quat, CoversBehavior) {
    using duct::math::AngleAxis;
    using duct::math::AngularDistance;
    using duct::math::Dot;
    using duct::math::float3;
    using duct::math::Nlerp;
    using duct::math::Quat;
    using duct::math::ToEuler;
    using duct::math::TryFromToRotation;
    using duct::math::TryLookRotation;
    using duct::math::TrySwingTwistDecompose;

    const Quat identity = Quat::Identity();
    const float3 unchanged = identity.RotateVector(float3{1.0F, 2.0F, 3.0F});
    EXPECT_TRUE(AlmostEqual(unchanged.x, 1.0F));
    EXPECT_TRUE(AlmostEqual(unchanged.y, 2.0F));
    EXPECT_TRUE(AlmostEqual(unchanged.z, 3.0F));

    const Quat z90 = Quat::FromAxisAngle(float3{0.0F, 0.0F, 1.0F}, duct::math::kHalfPi);
    const float3 rotated = z90.RotateVector(float3{1.0F, 0.0F, 0.0F});
    EXPECT_TRUE(AlmostEqual(rotated.x, 0.0F, 1.0e-3F));
    EXPECT_TRUE(AlmostEqual(rotated.y, 1.0F, 1.0e-3F));

    const Quat z180 = Quat::FromAxisAngle(float3{0.0F, 0.0F, 1.0F}, duct::math::kPi);
    const Quat halfway = Quat::Slerp(identity, z180, 0.5F);
    const float3 halfwayVector = halfway.RotateVector(float3{1.0F, 0.0F, 0.0F});
    EXPECT_TRUE(AlmostEqual(halfwayVector.x, 0.0F, 1.0e-3F));
    EXPECT_TRUE(AlmostEqual(std::abs(halfwayVector.y), 1.0F, 1.0e-3F));

    const Quat unnormalized{0.0F, 0.0F, 0.5F, 0.5F};
    const Quat normalized = unnormalized.Normalized();
    EXPECT_TRUE(AlmostEqual(Dot(normalized, normalized), 1.0F));

    const duct::math::float3x3 matrix = duct::math::ToMat3(z90);
    const Quat reconstructed = Quat::FromMat3(matrix).Normalized();
    EXPECT_TRUE(AlmostEqual(std::abs(Dot(reconstructed, z90.Normalized())), 1.0F, 1.0e-3F));

    // Equality
    EXPECT_TRUE(Quat::Identity() == Quat::Identity());
    const Quat testQ{1.0F, 2.0F, 3.0F, 4.0F};
    EXPECT_TRUE(testQ == testQ);
    EXPECT_TRUE(!(testQ == Quat::Identity()));
    EXPECT_TRUE(testQ != Quat::Identity());

    // Unary negation
    const Quat neg = -Quat{1.0F, -2.0F, 3.0F, -4.0F};
    EXPECT_TRUE(AlmostEqual(neg.x, -1.0F));
    EXPECT_TRUE(AlmostEqual(neg.y, 2.0F));
    EXPECT_TRUE(AlmostEqual(neg.z, -3.0F));
    EXPECT_TRUE(AlmostEqual(neg.w, 4.0F));

    // Nlerp keeps rotations normalized and handles antipodal quaternions.
    const Quat nlerped = Nlerp(identity, -identity, 0.5F);
    EXPECT_TRUE(AlmostEqual(Dot(nlerped, nlerped), 1.0F));

    // LookRotation points +Z toward the requested forward vector.
    const Quat lookForward = TryLookRotation(float3{0.0F, 0.0F, 1.0F}).Unwrap();
    const float3 lookVector = lookForward.RotateVector(float3{0.0F, 0.0F, 1.0F});
    EXPECT_TRUE(AlmostEqual(lookVector.z, 1.0F, 1.0e-3F));
    EXPECT_TRUE(TryLookRotation(float3{0.0F, 0.0F, 0.0F}).IsErr());
    EXPECT_TRUE(TryLookRotation(float3{0.0F, 1.0F, 0.0F}, float3{0.0F, 1.0F, 0.0F}).IsErr());

    // FromToRotation covers parallel, anti-parallel and invalid zero-vector cases.
    const Quat xToZ =
        TryFromToRotation(float3{1.0F, 0.0F, 0.0F}, float3{0.0F, 0.0F, 1.0F}).Unwrap();
    const float3 mapped = xToZ.RotateVector(float3{1.0F, 0.0F, 0.0F});
    EXPECT_TRUE(AlmostEqual(mapped.z, 1.0F, 1.0e-3F));
    const Quat xToNegativeX =
        TryFromToRotation(float3{1.0F, 0.0F, 0.0F}, float3{-1.0F, 0.0F, 0.0F}).Unwrap();
    const float3 antiMapped = xToNegativeX.RotateVector(float3{1.0F, 0.0F, 0.0F});
    EXPECT_TRUE(AlmostEqual(antiMapped.x, -1.0F, 1.0e-3F));
    EXPECT_TRUE(TryFromToRotation(float3{0.0F, 0.0F, 0.0F}, float3{1.0F, 0.0F, 0.0F}).IsErr());

    // Euler extraction matches FromEuler for simple single-axis rotations.
    float pitch = 0.0F;
    float yaw = 0.0F;
    float roll = 0.0F;
    ToEuler(Quat::FromEuler(0.0F, 0.5F, 0.0F), pitch, yaw, roll);
    EXPECT_TRUE(AlmostEqual(pitch, 0.0F, 1.0e-3F));
    EXPECT_TRUE(AlmostEqual(yaw, 0.5F, 1.0e-3F));
    EXPECT_TRUE(AlmostEqual(roll, 0.0F, 1.0e-3F));

    // Swing-twist decomposition around Y preserves a pure Y twist.
    Quat swing;
    Quat twist;
    EXPECT_TRUE(TrySwingTwistDecompose(Quat::FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, 0.5F),
                                       float3{0.0F, 1.0F, 0.0F}, swing, twist)
                    .IsOk());
    EXPECT_TRUE(AlmostEqual(AngularDistance(swing, Quat::Identity()), 0.0F, 1.0e-3F));
    EXPECT_TRUE(TrySwingTwistDecompose(identity, float3{0.0F, 0.0F, 0.0F}, swing, twist).IsErr());

    float angle = 0.0F;
    const float3 axis = AngleAxis(z90, angle);
    EXPECT_TRUE(AlmostEqual(axis.z, 1.0F, 1.0e-3F));
    EXPECT_TRUE(AlmostEqual(angle, duct::math::kHalfPi, 1.0e-3F));
    EXPECT_TRUE(AlmostEqual(AngularDistance(identity, z90), duct::math::kHalfPi, 1.0e-3F));
}
