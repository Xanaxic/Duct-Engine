#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

namespace {
bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) <= epsilon;
}
}

int main() {
    using duct::math::Quat;
    using duct::math::float3;
    using duct::math::float4;
    using duct::math::float4x4;
    using duct::math::kHalfPi;
    using duct::math::simd::Backend;
    using duct::math::simd::DetectBackend;
    using duct::math::simd::GetSelectedBackend;
    using duct::math::simd::InitSIMD;
    using duct::math::simd::IsBackendImplemented;
    using duct::math::simd::ResolveBackend;

    // Initialize SIMD (call once — harmless to call again)
    InitSIMD();
    const Backend detectedBackend = DetectBackend();
    const Backend selectedBackend = GetSelectedBackend();
    assert(selectedBackend == ResolveBackend(detectedBackend));
    assert(IsBackendImplemented(selectedBackend));

    // Generate test matrices
    float4x4 a = float4x4::TRS(
        float3{1.0F, 2.0F, 3.0F},
        Quat::FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, kHalfPi),
        float3{2.0F, 1.0F, 0.5F});

    float4x4 b = float4x4::Perspective(kHalfPi, 16.0F / 9.0F, 0.1F, 100.0F);

    // Verify SIMD mat4*mat4 matches scalar
    float4x4 scalarMul = a * b;
    float4x4 simdMul = duct::math::simd::Multiply(a, b);
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
            assert(AlmostEqual(scalarMul.m[col][row], simdMul.m[col][row]));

    // Verify SIMD mat4*vec4 matches scalar
    float4 v{1.0F, 2.0F, 3.0F, 1.0F};
    float4 scalarVec = a * v;
    float4 simdVec = duct::math::simd::Multiply(a, v);
    assert(AlmostEqual(scalarVec.x, simdVec.x));
    assert(AlmostEqual(scalarVec.y, simdVec.y));
    assert(AlmostEqual(scalarVec.z, simdVec.z));
    assert(AlmostEqual(scalarVec.w, simdVec.w));

    // Verify SIMD vec4 dot matches scalar
    float4 va{1, 2, 3, 4};
    float4 vb{5, 6, 7, 8};
    float scalarDot = duct::math::Dot(va, vb);
    float simdDot = duct::math::simd::Dot4(va, vb);
    assert(AlmostEqual(scalarDot, simdDot));

    // Verify SIMD vec3 dot matches scalar
    float3 v3a{1, 2, 3};
    float3 v3b{4, 5, 6};
    float scalarDot3 = duct::math::Dot(v3a, v3b);
    float simdDot3 = duct::math::simd::Dot3(v3a, v3b);
    assert(AlmostEqual(scalarDot3, simdDot3));

    // Verify SIMD vec3 cross matches scalar
    float3 scalarCross = duct::math::Cross(v3a, v3b);
    float3 simdCross = duct::math::simd::Cross3(v3a, v3b);
    assert(AlmostEqual(scalarCross.x, simdCross.x));
    assert(AlmostEqual(scalarCross.y, simdCross.y));
    assert(AlmostEqual(scalarCross.z, simdCross.z));

    return 0;
}
