#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>

namespace {

bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-4F) {
    return std::abs(lhs - rhs) <= epsilon;
}

} // namespace

TEST(Mat4, CoversBehavior) {
    using duct::math::float3;
    using duct::math::float3x3;
    using duct::math::float4;
    using duct::math::float4x4;
    using duct::math::Quat;

    const float4x4 identity = float4x4::Identity();
    const float4 identityResult = identity * float4{1.0F, 2.0F, 3.0F, 1.0F};
    EXPECT_TRUE(AlmostEqual(identityResult.x, 1.0F));
    EXPECT_TRUE(AlmostEqual(identityResult.y, 2.0F));
    EXPECT_TRUE(AlmostEqual(identityResult.z, 3.0F));

    const Quat rotation = Quat::FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, duct::math::kHalfPi);
    const float4x4 trs =
        float4x4::TRS(float3{3.0F, 4.0F, 5.0F}, rotation, float3{2.0F, 3.0F, 4.0F});
    const float3 translation = trs.GetTranslation();
    EXPECT_TRUE(AlmostEqual(translation.x, 3.0F));
    EXPECT_TRUE(AlmostEqual(translation.y, 4.0F));
    EXPECT_TRUE(AlmostEqual(translation.z, 5.0F));

    const float3 scale = trs.TryDecompose().Unwrap().scale;
    EXPECT_TRUE(AlmostEqual(scale.x, 2.0F));
    EXPECT_TRUE(AlmostEqual(scale.y, 3.0F));
    EXPECT_TRUE(AlmostEqual(scale.z, 4.0F));

    const float4x4 inverseTrs = trs.TryInverse().Unwrap();
    const float4x4 identityFromInverse = trs * inverseTrs;
    EXPECT_TRUE(AlmostEqual(identityFromInverse.m[0][0], 1.0F));
    EXPECT_TRUE(AlmostEqual(identityFromInverse.m[1][1], 1.0F));
    EXPECT_TRUE(AlmostEqual(identityFromInverse.m[2][2], 1.0F));
    EXPECT_TRUE(AlmostEqual(identityFromInverse.m[3][3], 1.0F));

    const auto tryInverse = trs.TryInverse();
    ASSERT_TRUE(tryInverse.IsOk());
    EXPECT_TRUE(AlmostEqual((trs * tryInverse.Unwrap()).m[0][0], 1.0F));

    float4x4 singular = float4x4::Identity();
    singular.m[1][0] = singular.m[0][0];
    singular.m[1][1] = singular.m[0][1];
    singular.m[1][2] = singular.m[0][2];
    singular.m[1][3] = singular.m[0][3];
    EXPECT_TRUE(singular.TryInverse().IsErr());

    const float4x4 perspective =
        float4x4::TryPerspective(duct::math::kHalfPi, 1.0F, 0.1F, 100.0F).Unwrap();
    EXPECT_TRUE(float4x4::TryPerspective(duct::math::kHalfPi, 1.0F, 0.1F, 100.0F).IsOk());
    EXPECT_TRUE(float4x4::TryPerspective(0.0F, 1.0F, 0.1F, 100.0F).IsErr());
    EXPECT_TRUE(float4x4::TryPerspective(duct::math::kHalfPi, 0.0F, 0.1F, 100.0F).IsErr());
    EXPECT_TRUE(float4x4::TryPerspective(duct::math::kHalfPi, 1.0F, 100.0F, 0.1F).IsErr());
    EXPECT_TRUE(perspective.m[1][1] < 0.0F);
    const float4 nearClip = perspective * float4{0.0F, 0.0F, -0.1F, 1.0F};
    const float4 farClip = perspective * float4{0.0F, 0.0F, -100.0F, 1.0F};
    EXPECT_TRUE(AlmostEqual(nearClip.z / nearClip.w, 0.0F, 1.0e-3F));
    EXPECT_TRUE(AlmostEqual(farClip.z / farClip.w, 1.0F, 1.0e-3F));

    const float4x4 view = float4x4::TryLookAt(float3{1.0F, 2.0F, 3.0F}, float3{1.0F, 2.0F, 2.0F},
                                              float3{0.0F, 1.0F, 0.0F})
                              .Unwrap();
    EXPECT_TRUE(float4x4::TryLookAt(float3{0.0F, 0.0F, 0.0F}, float3{0.0F, 0.0F, 0.0F},
                                    float3{0.0F, 1.0F, 0.0F})
                    .IsErr());
    EXPECT_TRUE(float4x4::TryLookAt(float3{0.0F, 0.0F, 0.0F}, float3{0.0F, 1.0F, 0.0F},
                                    float3{0.0F, 1.0F, 0.0F})
                    .IsErr());
    const float4 eyeInView = view * float4{1.0F, 2.0F, 3.0F, 1.0F};
    EXPECT_TRUE(AlmostEqual(eyeInView.x, 0.0F));
    EXPECT_TRUE(AlmostEqual(eyeInView.y, 0.0F));
    EXPECT_TRUE(AlmostEqual(eyeInView.z, 0.0F));

    // Decompose — round-trip TRS
    const auto decomp = trs.TryDecompose().Unwrap();
    EXPECT_TRUE(AlmostEqual(decomp.translation.x, 3.0F));
    EXPECT_TRUE(AlmostEqual(decomp.translation.y, 4.0F));
    EXPECT_TRUE(AlmostEqual(decomp.translation.z, 5.0F));
    EXPECT_TRUE(AlmostEqual(decomp.scale.x, 2.0F));
    EXPECT_TRUE(AlmostEqual(decomp.scale.y, 3.0F));
    EXPECT_TRUE(AlmostEqual(decomp.scale.z, 4.0F));
    EXPECT_TRUE(AlmostEqual(decomp.shear.x, 0.0F));
    EXPECT_TRUE(AlmostEqual(decomp.shear.y, 0.0F));
    EXPECT_TRUE(AlmostEqual(decomp.shear.z, 0.0F));
    EXPECT_TRUE(!decomp.hasShear);
    EXPECT_TRUE(!decomp.hasReflection);
    EXPECT_TRUE(AlmostEqual(Dot(decomp.rotation, rotation), 1.0F, 1.0e-3F));

    const float4x4 mirrored =
        float4x4::TRS(float3{1.0F, 2.0F, 3.0F}, Quat::Identity(), float3{-2.0F, 3.0F, 4.0F});
    const auto mirroredDecomp = mirrored.TryDecompose();
    ASSERT_TRUE(mirroredDecomp.IsOk());
    EXPECT_TRUE(mirroredDecomp.Unwrap().hasReflection);
    EXPECT_TRUE(AlmostEqual(std::abs(mirroredDecomp.Unwrap().scale.x), 2.0F));

    const float3 shear{0.25F, -0.5F, 0.125F};
    const float3 scaleWithShear{2.0F, 3.0F, 4.0F};
    const float3x3 rotationBasis = duct::math::ToMat3(rotation);
    const float3x3 shearBasis = float3x3::FromColumns(
        float3{rotationBasis.m[0][0], rotationBasis.m[0][1], rotationBasis.m[0][2]} *
            scaleWithShear.x,
        (float3{rotationBasis.m[0][0], rotationBasis.m[0][1], rotationBasis.m[0][2]} * shear.x +
         float3{rotationBasis.m[1][0], rotationBasis.m[1][1], rotationBasis.m[1][2]}) *
            scaleWithShear.y,
        (float3{rotationBasis.m[0][0], rotationBasis.m[0][1], rotationBasis.m[0][2]} * shear.y +
         float3{rotationBasis.m[1][0], rotationBasis.m[1][1], rotationBasis.m[1][2]} * shear.z +
         float3{rotationBasis.m[2][0], rotationBasis.m[2][1], rotationBasis.m[2][2]}) *
            scaleWithShear.z);
    const float4x4 sheared = float4x4::FromColumns(
        float4{shearBasis.m[0][0], shearBasis.m[0][1], shearBasis.m[0][2], 0.0F},
        float4{shearBasis.m[1][0], shearBasis.m[1][1], shearBasis.m[1][2], 0.0F},
        float4{shearBasis.m[2][0], shearBasis.m[2][1], shearBasis.m[2][2], 0.0F},
        float4{3.0F, 4.0F, 5.0F, 1.0F});
    const auto shearedDecomp = sheared.TryDecompose();
    ASSERT_TRUE(shearedDecomp.IsOk());
    EXPECT_TRUE(shearedDecomp.Unwrap().hasShear);
    EXPECT_TRUE(AlmostEqual(shearedDecomp.Unwrap().shear.x, shear.x, 1.0e-3F));
    EXPECT_TRUE(AlmostEqual(shearedDecomp.Unwrap().shear.y, shear.y, 1.0e-3F));
    EXPECT_TRUE(AlmostEqual(shearedDecomp.Unwrap().shear.z, shear.z, 1.0e-3F));

    const float4x4 zeroScale =
        float4x4::TRS(float3{0.0F, 0.0F, 0.0F}, Quat::Identity(), float3{0.0F, 1.0F, 1.0F});
    EXPECT_TRUE(zeroScale.TryDecompose().IsErr());

    // FromColumns
    const float4x4 fromCols = float4x4::FromColumns(float4{1, 0, 0, 0}, float4{0, 2, 0, 0},
                                                    float4{0, 0, 3, 0}, float4{0, 0, 0, 1});
    EXPECT_TRUE(AlmostEqual(fromCols.m[0][0], 1.0F));
    EXPECT_TRUE(AlmostEqual(fromCols.m[1][1], 2.0F));
    EXPECT_TRUE(AlmostEqual(fromCols.m[2][2], 3.0F));
    EXPECT_TRUE(AlmostEqual(fromCols.m[3][3], 1.0F));

    // Equality
    EXPECT_TRUE(float4x4::Identity() == float4x4::Identity());

    // Inequality
    float4x4 different{};
    different.m[0][0] = 2.0F;
    EXPECT_TRUE(!(float4x4::Identity() == different));
    EXPECT_TRUE(float4x4::Identity() != different);
}
