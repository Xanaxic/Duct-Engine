#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

namespace {

bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-4F) {
    return std::abs(lhs - rhs) <= epsilon;
}

} // namespace

int main() {
    using duct::math::float3;
    using duct::math::float3x3;
    using duct::math::float4;
    using duct::math::float4x4;
    using duct::math::Quat;

    const float4x4 identity = float4x4::Identity();
    const float4 identityResult = identity * float4{1.0F, 2.0F, 3.0F, 1.0F};
    assert(AlmostEqual(identityResult.x, 1.0F));
    assert(AlmostEqual(identityResult.y, 2.0F));
    assert(AlmostEqual(identityResult.z, 3.0F));

    const Quat rotation = Quat::FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, duct::math::kHalfPi);
    const float4x4 trs =
        float4x4::TRS(float3{3.0F, 4.0F, 5.0F}, rotation, float3{2.0F, 3.0F, 4.0F});
    const float3 translation = trs.GetTranslation();
    assert(AlmostEqual(translation.x, 3.0F));
    assert(AlmostEqual(translation.y, 4.0F));
    assert(AlmostEqual(translation.z, 5.0F));

    const float3 scale = trs.GetScale();
    assert(AlmostEqual(scale.x, 2.0F));
    assert(AlmostEqual(scale.y, 3.0F));
    assert(AlmostEqual(scale.z, 4.0F));

    const float4x4 inverseTrs = trs.Inverse();
    const float4x4 identityFromInverse = trs * inverseTrs;
    assert(AlmostEqual(identityFromInverse.m[0][0], 1.0F));
    assert(AlmostEqual(identityFromInverse.m[1][1], 1.0F));
    assert(AlmostEqual(identityFromInverse.m[2][2], 1.0F));
    assert(AlmostEqual(identityFromInverse.m[3][3], 1.0F));

    const auto tryInverse = trs.TryInverse();
    assert(tryInverse.IsOk());
    assert(AlmostEqual((trs * tryInverse.Unwrap()).m[0][0], 1.0F));

    float4x4 singular = float4x4::Identity();
    singular.m[1][0] = singular.m[0][0];
    singular.m[1][1] = singular.m[0][1];
    singular.m[1][2] = singular.m[0][2];
    singular.m[1][3] = singular.m[0][3];
    assert(singular.TryInverse().IsErr());

    const float4x4 perspective = float4x4::Perspective(duct::math::kHalfPi, 1.0F, 0.1F, 100.0F);
    assert(float4x4::TryPerspective(duct::math::kHalfPi, 1.0F, 0.1F, 100.0F).IsOk());
    assert(float4x4::TryPerspective(0.0F, 1.0F, 0.1F, 100.0F).IsErr());
    assert(float4x4::TryPerspective(duct::math::kHalfPi, 0.0F, 0.1F, 100.0F).IsErr());
    assert(float4x4::TryPerspective(duct::math::kHalfPi, 1.0F, 100.0F, 0.1F).IsErr());
    assert(perspective.m[1][1] < 0.0F);
    const float4 nearClip = perspective * float4{0.0F, 0.0F, -0.1F, 1.0F};
    const float4 farClip = perspective * float4{0.0F, 0.0F, -100.0F, 1.0F};
    assert(AlmostEqual(nearClip.z / nearClip.w, 0.0F, 1.0e-3F));
    assert(AlmostEqual(farClip.z / farClip.w, 1.0F, 1.0e-3F));

    const float4x4 view = float4x4::LookAt(float3{1.0F, 2.0F, 3.0F}, float3{1.0F, 2.0F, 2.0F},
                                           float3{0.0F, 1.0F, 0.0F});
    assert(float4x4::TryLookAt(float3{0.0F, 0.0F, 0.0F}, float3{0.0F, 0.0F, 0.0F},
                               float3{0.0F, 1.0F, 0.0F})
               .IsErr());
    assert(float4x4::TryLookAt(float3{0.0F, 0.0F, 0.0F}, float3{0.0F, 1.0F, 0.0F},
                               float3{0.0F, 1.0F, 0.0F})
               .IsErr());
    const float4 eyeInView = view * float4{1.0F, 2.0F, 3.0F, 1.0F};
    assert(AlmostEqual(eyeInView.x, 0.0F));
    assert(AlmostEqual(eyeInView.y, 0.0F));
    assert(AlmostEqual(eyeInView.z, 0.0F));

    // Decompose — round-trip TRS
    const auto decomp = trs.Decompose();
    assert(AlmostEqual(decomp.translation.x, 3.0F));
    assert(AlmostEqual(decomp.translation.y, 4.0F));
    assert(AlmostEqual(decomp.translation.z, 5.0F));
    assert(AlmostEqual(decomp.scale.x, 2.0F));
    assert(AlmostEqual(decomp.scale.y, 3.0F));
    assert(AlmostEqual(decomp.scale.z, 4.0F));
    assert(AlmostEqual(decomp.shear.x, 0.0F));
    assert(AlmostEqual(decomp.shear.y, 0.0F));
    assert(AlmostEqual(decomp.shear.z, 0.0F));
    assert(!decomp.hasShear);
    assert(!decomp.hasReflection);
    assert(AlmostEqual(Dot(decomp.rotation, rotation), 1.0F, 1.0e-3F));

    const float4x4 mirrored =
        float4x4::TRS(float3{1.0F, 2.0F, 3.0F}, Quat::Identity(), float3{-2.0F, 3.0F, 4.0F});
    const auto mirroredDecomp = mirrored.TryDecompose();
    assert(mirroredDecomp.IsOk());
    assert(mirroredDecomp.Unwrap().hasReflection);
    assert(AlmostEqual(std::abs(mirroredDecomp.Unwrap().scale.x), 2.0F));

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
    assert(shearedDecomp.IsOk());
    assert(shearedDecomp.Unwrap().hasShear);
    assert(AlmostEqual(shearedDecomp.Unwrap().shear.x, shear.x, 1.0e-3F));
    assert(AlmostEqual(shearedDecomp.Unwrap().shear.y, shear.y, 1.0e-3F));
    assert(AlmostEqual(shearedDecomp.Unwrap().shear.z, shear.z, 1.0e-3F));

    const float4x4 zeroScale =
        float4x4::TRS(float3{0.0F, 0.0F, 0.0F}, Quat::Identity(), float3{0.0F, 1.0F, 1.0F});
    assert(zeroScale.TryDecompose().IsErr());

    // FromColumns
    const float4x4 fromCols = float4x4::FromColumns(float4{1, 0, 0, 0}, float4{0, 2, 0, 0},
                                                    float4{0, 0, 3, 0}, float4{0, 0, 0, 1});
    assert(AlmostEqual(fromCols.m[0][0], 1.0F));
    assert(AlmostEqual(fromCols.m[1][1], 2.0F));
    assert(AlmostEqual(fromCols.m[2][2], 3.0F));
    assert(AlmostEqual(fromCols.m[3][3], 1.0F));

    // Equality
    assert(float4x4::Identity() == float4x4::Identity());

    // Inequality
    float4x4 different{};
    different.m[0][0] = 2.0F;
    assert(!(float4x4::Identity() == different));
    assert(float4x4::Identity() != different);

    return 0;
}
