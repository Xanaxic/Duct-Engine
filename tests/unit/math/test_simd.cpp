#include "engine/core/math/math.h"

#include <array>
#include <cmath>
#include <gtest/gtest.h>
#include <span>

namespace {
bool AlmostEqual(float a, float b, float epsilon = 1.0e-4F) {
    return std::abs(a - b) <= epsilon;
}
} // namespace

TEST(Simd, CoversBehavior) {
    using duct::math::float3;
    using duct::math::float4;
    using duct::math::float4x4;
    using duct::math::kHalfPi;
    using duct::math::Quat;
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
    EXPECT_TRUE(selectedBackend == ResolveBackend(detectedBackend));
    EXPECT_TRUE(IsBackendImplemented(selectedBackend));

    // Generate test matrices
    float4x4 a = float4x4::TRS(float3{1.0F, 2.0F, 3.0F},
                               Quat::FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, kHalfPi),
                               float3{2.0F, 1.0F, 0.5F});

    float4x4 b = float4x4::TryPerspective(kHalfPi, 16.0F / 9.0F, 0.1F, 100.0F).Unwrap();

    // Verify SIMD mat4*mat4 matches scalar
    float4x4 scalarMul = a * b;
    float4x4 simdMul = duct::math::simd::Multiply(a, b);
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
            EXPECT_TRUE(AlmostEqual(scalarMul.m[col][row], simdMul.m[col][row]));

    // Verify SIMD mat4*vec4 matches scalar
    float4 v{1.0F, 2.0F, 3.0F, 1.0F};
    float4 scalarVec = a * v;
    float4 simdVec = duct::math::simd::Multiply(a, v);
    EXPECT_TRUE(AlmostEqual(scalarVec.x, simdVec.x));
    EXPECT_TRUE(AlmostEqual(scalarVec.y, simdVec.y));
    EXPECT_TRUE(AlmostEqual(scalarVec.z, simdVec.z));
    EXPECT_TRUE(AlmostEqual(scalarVec.w, simdVec.w));

    // Verify SIMD vec4 dot matches scalar
    float4 va{1, 2, 3, 4};
    float4 vb{5, 6, 7, 8};
    float scalarDot = duct::math::Dot(va, vb);
    float simdDot = duct::math::simd::Dot4(va, vb);
    EXPECT_TRUE(AlmostEqual(scalarDot, simdDot));

    // Verify SIMD vec3 dot matches scalar
    float3 v3a{1, 2, 3};
    float3 v3b{4, 5, 6};
    float scalarDot3 = duct::math::Dot(v3a, v3b);
    float simdDot3 = duct::math::simd::Dot3(v3a, v3b);
    EXPECT_TRUE(AlmostEqual(scalarDot3, simdDot3));

    // Verify SIMD vec3 cross matches scalar
    float3 scalarCross = duct::math::Cross(v3a, v3b);
    float3 simdCross = duct::math::simd::Cross3(v3a, v3b);
    EXPECT_TRUE(AlmostEqual(scalarCross.x, simdCross.x));
    EXPECT_TRUE(AlmostEqual(scalarCross.y, simdCross.y));
    EXPECT_TRUE(AlmostEqual(scalarCross.z, simdCross.z));

    std::array<float3, 4> points = {
        float3{1.0F, 2.0F, 3.0F},
        float3{-1.0F, 0.5F, 2.0F},
        float3{0.0F, 0.0F, 0.0F},
        float3{3.0F, -2.0F, 1.0F},
    };
    std::array<float3, 4> transformedPoints = {};
    EXPECT_TRUE(duct::math::simd::TryTransformPoints(a, points, transformedPoints).IsOk());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float4 expected = a * float4{points[i].x, points[i].y, points[i].z, 1.0F};
        EXPECT_TRUE(AlmostEqual(expected.x, transformedPoints[i].x));
        EXPECT_TRUE(AlmostEqual(expected.y, transformedPoints[i].y));
        EXPECT_TRUE(AlmostEqual(expected.z, transformedPoints[i].z));
    }

    std::array<float3, 4> transformedVectors = {};
    EXPECT_TRUE(duct::math::simd::TryTransformVectors(a, points, transformedVectors).IsOk());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float4 expected = a * float4{points[i].x, points[i].y, points[i].z, 0.0F};
        EXPECT_TRUE(AlmostEqual(expected.x, transformedVectors[i].x));
        EXPECT_TRUE(AlmostEqual(expected.y, transformedVectors[i].y));
        EXPECT_TRUE(AlmostEqual(expected.z, transformedVectors[i].z));
    }

    std::array<float3, 4> normalized = {};
    EXPECT_TRUE(duct::math::simd::TryNormalize3Batch(points, normalized).IsOk());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float3 expected = duct::math::Normalize(points[i]);
        EXPECT_TRUE(AlmostEqual(expected.x, normalized[i].x));
        EXPECT_TRUE(AlmostEqual(expected.y, normalized[i].y));
        EXPECT_TRUE(AlmostEqual(expected.z, normalized[i].z));
    }

    std::array<float3, 1> tooSmall = {};
    EXPECT_TRUE(duct::math::simd::TryTransformPoints(a, points, tooSmall).IsErr());
    EXPECT_TRUE(duct::math::simd::TryTransformVectors(a, points, tooSmall).IsErr());
    EXPECT_TRUE(duct::math::simd::TryNormalize3Batch(points, tooSmall).IsErr());

    std::array<float3, 5> overlap = {
        float3{1.0F, 0.0F, 0.0F}, float3{2.0F, 0.0F, 0.0F}, float3{3.0F, 0.0F, 0.0F},
        float3{4.0F, 0.0F, 0.0F}, float3{5.0F, 0.0F, 0.0F},
    };
    std::span<const float3> overlapInput(overlap.data(), 4);
    std::span<float3> overlapOutput(overlap.data() + 1, 4);
    EXPECT_TRUE(duct::math::simd::TryTransformPoints(a, overlapInput, overlapOutput).IsErr());
    EXPECT_TRUE(duct::math::simd::TryTransformVectors(a, overlapInput, overlapOutput).IsErr());
    EXPECT_TRUE(duct::math::simd::TryNormalize3Batch(overlapInput, overlapOutput).IsErr());

    std::array<float3, 4> inPlacePoints = points;
    EXPECT_TRUE(duct::math::simd::TryTransformPoints(a, inPlacePoints, inPlacePoints).IsOk());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float4 expected = a * float4{points[i].x, points[i].y, points[i].z, 1.0F};
        EXPECT_TRUE(AlmostEqual(expected.x, inPlacePoints[i].x));
        EXPECT_TRUE(AlmostEqual(expected.y, inPlacePoints[i].y));
        EXPECT_TRUE(AlmostEqual(expected.z, inPlacePoints[i].z));
    }

    std::array<float3, 4> inPlaceVectors = points;
    EXPECT_TRUE(duct::math::simd::TryTransformVectors(a, inPlaceVectors, inPlaceVectors).IsOk());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float4 expected = a * float4{points[i].x, points[i].y, points[i].z, 0.0F};
        EXPECT_TRUE(AlmostEqual(expected.x, inPlaceVectors[i].x));
        EXPECT_TRUE(AlmostEqual(expected.y, inPlaceVectors[i].y));
        EXPECT_TRUE(AlmostEqual(expected.z, inPlaceVectors[i].z));
    }

    std::array<float3, 4> inPlace = points;
    EXPECT_TRUE(duct::math::simd::TryNormalize3Batch(inPlace, inPlace).IsOk());
}
