#include "engine/core/math/dual_quat.h"

#include <cmath>
#include <gtest/gtest.h>
#include <span>

static bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) < epsilon;
}

TEST(DualQuat, CoversBehavior) {
    using duct::math::Dot;
    using duct::math::DualQuat;
    using duct::math::float3;
    using duct::math::float4x4;
    using duct::math::kHalfPi;
    using duct::math::Quat;

    // Identity
    DualQuat id = DualQuat::Identity();
    float3 p = id.TransformPoint(float3{1.0F, 2.0F, 3.0F});
    EXPECT_TRUE(AlmostEqual(p.x, 1.0F) && AlmostEqual(p.y, 2.0F) && AlmostEqual(p.z, 3.0F));

    // FromTRS: translate by (5, 0, 0)
    DualQuat dq = DualQuat::FromTRS(float3{5.0F, 0.0F, 0.0F}, Quat::Identity());
    float3 tp = dq.TransformPoint(float3{1.0F, 2.0F, 3.0F});
    EXPECT_TRUE(AlmostEqual(tp.x, 6.0F) && AlmostEqual(tp.y, 2.0F) && AlmostEqual(tp.z, 3.0F));
    auto matrix = dq.ToMatrix();
    EXPECT_TRUE(AlmostEqual(matrix.GetTranslation().x, 5.0F));

    // FromTRS: rotate 90° around Z
    Quat rotZ = Quat::FromAxisAngle(float3{0.0F, 0.0F, 1.0F}, kHalfPi);
    dq = DualQuat::FromTRS(float3{0.0F, 0.0F, 0.0F}, rotZ);
    float3 rp = dq.TransformPoint(float3{1.0F, 0.0F, 0.0F});
    EXPECT_TRUE(AlmostEqual(rp.x, 0.0F, 1e-3F));
    EXPECT_TRUE(AlmostEqual(rp.y, 1.0F, 1e-3F));
    EXPECT_TRUE(AlmostEqual(rp.z, 0.0F));

    // TransformVector (no translation)
    float3 rv = dq.TransformVector(float3{1.0F, 0.0F, 0.0F});
    EXPECT_TRUE(AlmostEqual(rv.x, 0.0F, 1e-3F));
    EXPECT_TRUE(AlmostEqual(rv.y, 1.0F, 1e-3F));

    // Conjugate: applying conjugate gives inverse transform
    DualQuat conj = dq.Conjugate();
    float3 back = conj.TransformPoint(rp);
    EXPECT_TRUE(AlmostEqual(back.x, 1.0F, 1e-3F));
    EXPECT_TRUE(AlmostEqual(back.y, 0.0F, 1e-3F));

    // DLB: blend identity and 90° Z rotation equally → ~45°
    DualQuat a = DualQuat::Identity();
    DualQuat b = DualQuat::FromTRS(float3{0, 0, 0}, rotZ);
    const float weights[] = {0.5F, 0.5F};
    DualQuat dqs[] = {a, b};
    DualQuat blended = DualQuat::TryDLB(dqs, weights, 2).Unwrap();
    float3 bp = blended.TransformPoint(float3{1.0F, 0.0F, 0.0F});
    // Should be ~45°: (0.707, 0.707, 0)
    EXPECT_TRUE(bp.x > 0.6F && bp.x < 0.8F);
    EXPECT_TRUE(bp.y > 0.6F && bp.y < 0.8F);
    EXPECT_TRUE(DualQuat::TryDLB(dqs, weights, 2).IsOk());

    const float badWeights[] = {0.0F, 0.0F};
    EXPECT_TRUE(DualQuat::TryDLB(dqs, badWeights, 2).IsErr());
    EXPECT_TRUE(DualQuat::TryDLB(nullptr, weights, 2).IsErr());
    EXPECT_TRUE(DualQuat::TryDLB(dqs, nullptr, 2).IsErr());
    EXPECT_TRUE(DualQuat::TryDLB(dqs, weights, 0).IsErr());

    auto spanBlend = DualQuat::TryBlendNormalized(std::span<const DualQuat>(dqs, 2),
                                                  std::span<const float>(weights, 2));
    EXPECT_TRUE(spanBlend.IsOk());
    EXPECT_TRUE(DualQuat::TryBlendNormalized(std::span<const DualQuat>(dqs, 2),
                                             std::span<const float>(weights, 1))
                    .IsErr());

    // Operators
    DualQuat da = DualQuat::FromTRS(float3{1, 0, 0}, Quat::Identity());
    DualQuat db = DualQuat::FromTRS(float3{2, 0, 0}, Quat::Identity());
    DualQuat sum = da + db;
    EXPECT_TRUE(AlmostEqual(sum.real.w, 2.0F));        // identity rotations sum
    EXPECT_TRUE(AlmostEqual(sum.dual.x, 0.5F + 1.0F)); // dual parts sum

    // Dual quaternions encode rigid transforms only; scale must be rejected explicitly.
    EXPECT_TRUE(
        DualQuat::TryFromTRS(float3{5, 0, 0}, Quat::Identity(), float3{2, 1, 0.5F}).IsErr());
    auto dqUnitScale = DualQuat::TryFromTRS(float3{5, 0, 0}, Quat::Identity(), float3{1, 1, 1});
    ASSERT_TRUE(dqUnitScale.IsOk());
    float3 sp = dqUnitScale.Unwrap().TransformPoint(float3{1, 0, 0});
    EXPECT_TRUE(AlmostEqual(sp.x, 6.0F) && AlmostEqual(sp.y, 0.0F) && AlmostEqual(sp.z, 0.0F));

    // FromMatrix: extract translation + rotation from float4x4
    float3 t{10, 20, 30};
    Quat r = Quat::FromAxisAngle(float3{0, 1, 0}, kHalfPi);
    float4x4 mat = float4x4::TRS(t, r, float3{1, 1, 1});
    DualQuat dqFromMat = DualQuat::TryFromMatrix(mat).Unwrap();
    float3 mp = dqFromMat.TransformPoint(float3{0, 0, 0});
    EXPECT_TRUE(AlmostEqual(mp.x, 10.0F, 1e-3F));
    EXPECT_TRUE(AlmostEqual(mp.y, 20.0F, 1e-3F));
    EXPECT_TRUE(AlmostEqual(mp.z, 30.0F, 1e-3F));

    float4x4 scaledMat = float4x4::TRS(t, r, float3{2, 1, 1});
    EXPECT_TRUE(DualQuat::TryFromMatrix(scaledMat).IsErr());
}
