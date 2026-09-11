#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>

namespace {
bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) <= epsilon;
}
} // namespace

TEST(Transform, CoversBehavior) {
    using duct::math::Dot;
    using duct::math::float3;
    using duct::math::float4x4;
    using duct::math::kHalfPi;
    using duct::math::Quat;
    using duct::math::Transform;

    // Identity
    Transform id = Transform::Identity();
    EXPECT_TRUE(id.position.x == 0 && id.position.y == 0 && id.position.z == 0);
    EXPECT_TRUE(id.rotation == Quat::Identity());
    EXPECT_TRUE(id.scale.x == 1 && id.scale.y == 1 && id.scale.z == 1);

    // Transform point
    Transform t;
    t.position = float3{10, 20, 30};
    float3 pt = t.TransformPoint(float3{1, 2, 3});
    EXPECT_TRUE(AlmostEqual(pt.x, 11) && AlmostEqual(pt.y, 22) && AlmostEqual(pt.z, 33));

    // Transform point with rotation
    t.rotation = Quat::FromAxisAngle(float3{0, 1, 0}, kHalfPi);
    t.position = float3{0, 0, 0};
    float3 rp = t.TransformPoint(float3{1, 0, 0});
    EXPECT_TRUE(AlmostEqual(rp.z, -1.0F, 1e-3F));
    EXPECT_TRUE(AlmostEqual(rp.x, 0.0F, 1e-3F));

    // Transform vector
    float3 rv = t.TransformVector(float3{1, 0, 0});
    EXPECT_TRUE(AlmostEqual(rv.z, -1.0F, 1e-3F));

    // Transform direction (no scale)
    t.scale = float3{2, 1, 1};
    float3 rd = t.TransformDirection(float3{1, 0, 0});
    EXPECT_TRUE(AlmostEqual(rd.z, -1.0F, 1e-3F)); // rotation only

    // ToMat4 round-trip
    Transform original;
    original.position = float3{5, 10, 15};
    original.rotation = Quat::FromAxisAngle(float3{0, 1, 0}, 0.5F);
    original.scale = float3{2, 2, 2};
    float4x4 mat = original.ToMat4();
    auto roundTrip = Transform::TryFromMat4(mat);
    ASSERT_TRUE(roundTrip.IsOk());
    Transform rt = roundTrip.Unwrap();
    // Uniform scale + rotation: should recover
    EXPECT_TRUE(AlmostEqual(rt.position.x, 5.0F, 1e-3F));
    EXPECT_TRUE(AlmostEqual(rt.position.y, 10.0F, 1e-3F));
    EXPECT_TRUE(AlmostEqual(rt.position.z, 15.0F, 1e-3F));
    EXPECT_TRUE(AlmostEqual(Dot(rt.rotation, original.rotation), 1.0F, 1e-3F));

    // Inverse round-trip
    Transform inv = original.TryInverse().Unwrap();
    float3 p = original.TransformPoint(float3{1, 2, 3});
    float3 back = inv.TransformPoint(p);
    EXPECT_TRUE(AlmostEqual(back.x, 1, 1e-3F));
    EXPECT_TRUE(AlmostEqual(back.y, 2, 1e-3F));
    EXPECT_TRUE(AlmostEqual(back.z, 3, 1e-3F));

    // Combine
    Transform parent;
    parent.position = float3{10, 0, 0};
    Transform child;
    child.position = float3{5, 0, 0};
    Transform combined = Transform::TryCombine(parent, child).Unwrap();
    float3 cp = combined.TransformPoint(float3{0, 0, 0});
    EXPECT_TRUE(AlmostEqual(cp.x, 15));
    EXPECT_TRUE(AlmostEqual(cp.y, 0));
    EXPECT_TRUE(AlmostEqual(cp.z, 0));

    // Explicit shear cannot be represented by Transform and must be rejected.
    float4x4 shear = float4x4::Identity();
    shear.m[1][0] = 0.25F;
    EXPECT_TRUE(Transform::TryFromMat4(shear).IsErr());

    Transform zeroScale;
    zeroScale.scale = float3{0, 1, 1};
    EXPECT_TRUE(zeroScale.TryInverse().IsErr());

    // Equality operators
    EXPECT_TRUE(id == Transform::Identity());
    EXPECT_TRUE(id != original);
}
