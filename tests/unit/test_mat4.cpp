#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

namespace {

bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-4F) {
    return std::abs(lhs - rhs) <= epsilon;
}

} // namespace

int main() {
    using duct::math::Quat;
    using duct::math::float3;
    using duct::math::float4;
    using duct::math::float4x4;

    const float4x4 identity = float4x4::Identity();
    const float4 identityResult = identity * float4{1.0F, 2.0F, 3.0F, 1.0F};
    assert(AlmostEqual(identityResult.x, 1.0F));
    assert(AlmostEqual(identityResult.y, 2.0F));
    assert(AlmostEqual(identityResult.z, 3.0F));

    const Quat rotation = Quat::FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, duct::math::kHalfPi);
    const float4x4 trs = float4x4::TRS(float3{3.0F, 4.0F, 5.0F}, rotation, float3{2.0F, 3.0F, 4.0F});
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

    const float4x4 perspective = float4x4::Perspective(duct::math::kHalfPi, 1.0F, 0.1F, 100.0F);
    assert(perspective.m[1][1] < 0.0F);
    const float4 nearClip = perspective * float4{0.0F, 0.0F, -0.1F, 1.0F};
    const float4 farClip = perspective * float4{0.0F, 0.0F, -100.0F, 1.0F};
    assert(AlmostEqual(nearClip.z / nearClip.w, 0.0F, 1.0e-3F));
    assert(AlmostEqual(farClip.z / farClip.w, 1.0F, 1.0e-3F));

    const float4x4 view = float4x4::LookAt(
        float3{1.0F, 2.0F, 3.0F}, float3{1.0F, 2.0F, 2.0F}, float3{0.0F, 1.0F, 0.0F});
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
    assert(AlmostEqual(Dot(decomp.rotation, rotation), 1.0F, 1.0e-3F));

    // FromColumns
    const float4x4 fromCols = float4x4::FromColumns(
        float4{1,0,0,0}, float4{0,2,0,0}, float4{0,0,3,0}, float4{0,0,0,1});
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
