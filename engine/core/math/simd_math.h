#pragma once

#include "../error/result.h"
#include "mat4.h"
#include "simd.h"
#include "vec3.h"
#include "vec4.h"

#include <cstdint>
#include <span>

#if defined(__SSE4_1__) ||                                                                         \
    (defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || defined(_M_IX86)))
#include <smmintrin.h>
#define DUCT_HAS_SSE41 1
#else
#define DUCT_HAS_SSE41 0
#endif

namespace duct::math::simd {

// Function pointer types for dispatch
using Mat4MulFunc = float4x4 (*)(const float4x4&, const float4x4&);
using Mat4Vec4MulFunc = float4 (*)(const float4x4&, float4);
using Vec4DotFunc = float (*)(float4, float4);
using Vec3DotFunc = float (*)(float3, float3);
using Vec3CrossFunc = float3 (*)(float3, float3);

// Dispatch table — initialized by InitSIMD()
extern Mat4MulFunc g_Mat4Multiply;
extern Mat4Vec4MulFunc g_Mat4Vec4Multiply;
extern Vec4DotFunc g_Vec4Dot;
extern Vec3DotFunc g_Vec3Dot;
extern Vec3CrossFunc g_Vec3Cross;
extern Backend g_SelectedBackend;

namespace detail {

[[nodiscard]] inline bool HasPartialOverlap(std::span<const float3> input,
                                            std::span<float3> output) {
    if (input.empty() || output.empty() || input.data() == output.data()) {
        return false;
    }

    const auto inputBegin = reinterpret_cast<std::uintptr_t>(input.data());
    const auto inputEnd = inputBegin + input.size_bytes();
    const auto outputBegin = reinterpret_cast<std::uintptr_t>(output.data());
    const auto outputEnd = outputBegin + input.size() * sizeof(float3);
    return inputBegin < outputEnd && outputBegin < inputEnd;
}

} // namespace detail

[[nodiscard]] constexpr bool IsBackendImplemented(Backend backend) {
    if (backend == Backend::Scalar) {
        return true;
    }

#if DUCT_HAS_SSE41
    if (backend == Backend::SSE4_1) {
        return true;
    }
#endif

    return false;
}

[[nodiscard]] constexpr Backend ResolveBackend([[maybe_unused]] Backend detectedBackend) {
#if DUCT_HAS_SSE41
    if (detectedBackend == Backend::AVX2 || detectedBackend == Backend::SSE4_1) {
        return Backend::SSE4_1;
    }
#endif

    return Backend::Scalar;
}

[[nodiscard]] inline Backend GetSelectedBackend() {
    return g_SelectedBackend;
}

// Accelerated entry points (use these in hot paths)
[[nodiscard]] inline float4x4 Multiply(const float4x4& lhs, const float4x4& rhs) {
    return g_Mat4Multiply(lhs, rhs);
}
[[nodiscard]] inline float4 Multiply(const float4x4& m, float4 v) {
    return g_Mat4Vec4Multiply(m, v);
}
[[nodiscard]] inline float Dot4(float4 a, float4 b) {
    return g_Vec4Dot(a, b);
}
[[nodiscard]] inline float Dot3(float3 a, float3 b) {
    return g_Vec3Dot(a, b);
}
[[nodiscard]] inline float3 Cross3(float3 a, float3 b) {
    return g_Vec3Cross(a, b);
}

// === Scalar fallback implementations ===

namespace scalar {
[[nodiscard]] inline float4x4 Mat4Mul(const float4x4& lhs, const float4x4& rhs) {
    float4x4 result{};
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
            result.m[col][row] = lhs.m[0][row] * rhs.m[col][0] + lhs.m[1][row] * rhs.m[col][1] +
                                 lhs.m[2][row] * rhs.m[col][2] + lhs.m[3][row] * rhs.m[col][3];
    return result;
}

[[nodiscard]] inline float4 Mat4Vec4Mul(const float4x4& m, float4 v) {
    return {
        m.m[0][0] * v.x + m.m[1][0] * v.y + m.m[2][0] * v.z + m.m[3][0] * v.w,
        m.m[0][1] * v.x + m.m[1][1] * v.y + m.m[2][1] * v.z + m.m[3][1] * v.w,
        m.m[0][2] * v.x + m.m[1][2] * v.y + m.m[2][2] * v.z + m.m[3][2] * v.w,
        m.m[0][3] * v.x + m.m[1][3] * v.y + m.m[2][3] * v.z + m.m[3][3] * v.w,
    };
}

[[nodiscard]] inline float Vec4Dot(float4 a, float4 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

[[nodiscard]] inline float Vec3Dot(float3 a, float3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] inline float3 Vec3Cross(float3 a, float3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline void TransformPoints(const float4x4& matrix, std::span<const float3> points,
                            std::span<float3> outPoints) {
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float4 transformed =
            Mat4Vec4Mul(matrix, {points[i].x, points[i].y, points[i].z, 1.0F});
        outPoints[i] = {transformed.x, transformed.y, transformed.z};
    }
}

inline void TransformVectors(const float4x4& matrix, std::span<const float3> vectors,
                             std::span<float3> outVectors) {
    for (std::size_t i = 0; i < vectors.size(); ++i) {
        const float4 transformed =
            Mat4Vec4Mul(matrix, {vectors[i].x, vectors[i].y, vectors[i].z, 0.0F});
        outVectors[i] = {transformed.x, transformed.y, transformed.z};
    }
}

inline void Normalize3Batch(std::span<const float3> values, std::span<float3> outValues) {
    for (std::size_t i = 0; i < values.size(); ++i) {
        outValues[i] = Normalize(values[i]);
    }
}
} // namespace scalar

// === SSE4.1 implementations ===

#if DUCT_HAS_SSE41

namespace sse41 {
[[nodiscard]] inline float4x4 Mat4Mul(const float4x4& lhs, const float4x4& rhs) {
    float4x4 result;

    // Load all 4 columns of lhs
    __m128 l0 = _mm_load_ps(&lhs.m[0][0]);
    __m128 l1 = _mm_load_ps(&lhs.m[1][0]);
    __m128 l2 = _mm_load_ps(&lhs.m[2][0]);
    __m128 l3 = _mm_load_ps(&lhs.m[3][0]);

    // Compute each result column
    for (int col = 0; col < 4; ++col) {
        __m128 b = _mm_load_ps(&rhs.m[col][0]);
        __m128 b0 = _mm_shuffle_ps(b, b, _MM_SHUFFLE(0, 0, 0, 0));
        __m128 b1 = _mm_shuffle_ps(b, b, _MM_SHUFFLE(1, 1, 1, 1));
        __m128 b2 = _mm_shuffle_ps(b, b, _MM_SHUFFLE(2, 2, 2, 2));
        __m128 b3 = _mm_shuffle_ps(b, b, _MM_SHUFFLE(3, 3, 3, 3));
        __m128 res = _mm_add_ps(_mm_add_ps(_mm_mul_ps(b0, l0), _mm_mul_ps(b1, l1)),
                                _mm_add_ps(_mm_mul_ps(b2, l2), _mm_mul_ps(b3, l3)));
        _mm_store_ps(&result.m[col][0], res);
    }
    return result;
}

[[nodiscard]] inline float4 Mat4Vec4Mul(const float4x4& m, float4 v) {
    __m128 vec = _mm_load_ps(&v.x);
    __m128 c0 = _mm_load_ps(&m.m[0][0]);
    __m128 c1 = _mm_load_ps(&m.m[1][0]);
    __m128 c2 = _mm_load_ps(&m.m[2][0]);
    __m128 c3 = _mm_load_ps(&m.m[3][0]);

    __m128 res = _mm_mul_ps(_mm_shuffle_ps(vec, vec, _MM_SHUFFLE(0, 0, 0, 0)), c0);
    res = _mm_add_ps(res, _mm_mul_ps(_mm_shuffle_ps(vec, vec, _MM_SHUFFLE(1, 1, 1, 1)), c1));
    res = _mm_add_ps(res, _mm_mul_ps(_mm_shuffle_ps(vec, vec, _MM_SHUFFLE(2, 2, 2, 2)), c2));
    res = _mm_add_ps(res, _mm_mul_ps(_mm_shuffle_ps(vec, vec, _MM_SHUFFLE(3, 3, 3, 3)), c3));

    float4 result;
    _mm_store_ps(&result.x, res);
    return result;
}

[[nodiscard]] inline float Vec4Dot(float4 a, float4 b) {
    __m128 va = _mm_load_ps(&a.x);
    __m128 vb = _mm_load_ps(&b.x);
    __m128 dp = _mm_dp_ps(va, vb, 0xFF);
    return _mm_cvtss_f32(dp);
}

[[nodiscard]] inline float Vec3Dot(float3 a, float3 b) {
    __m128 va = _mm_set_ps(0, a.z, a.y, a.x);
    __m128 vb = _mm_set_ps(0, b.z, b.y, b.x);
    __m128 dp = _mm_dp_ps(va, vb, 0x77);
    return _mm_cvtss_f32(dp);
}

[[nodiscard]] inline float3 Vec3Cross(float3 a, float3 b) {
    __m128 va = _mm_set_ps(0, a.z, a.y, a.x);
    __m128 vb = _mm_set_ps(0, b.z, b.y, b.x);
    __m128 r = _mm_sub_ps(_mm_mul_ps(_mm_shuffle_ps(va, va, _MM_SHUFFLE(3, 0, 2, 1)),
                                     _mm_shuffle_ps(vb, vb, _MM_SHUFFLE(3, 1, 0, 2))),
                          _mm_mul_ps(_mm_shuffle_ps(va, va, _MM_SHUFFLE(3, 1, 0, 2)),
                                     _mm_shuffle_ps(vb, vb, _MM_SHUFFLE(3, 0, 2, 1))));
    float3 result;
    _mm_store_ss(&result.x, r);
    _mm_store_ss(&result.y, _mm_shuffle_ps(r, r, _MM_SHUFFLE(0, 3, 2, 1)));
    _mm_store_ss(&result.z, _mm_shuffle_ps(r, r, _MM_SHUFFLE(0, 3, 1, 2)));
    return result;
}

[[nodiscard]] inline __m128 TransformXYZ(const float4x4& matrix, float3 value, float w) {
    const __m128 c0 = _mm_load_ps(&matrix.m[0][0]);
    const __m128 c1 = _mm_load_ps(&matrix.m[1][0]);
    const __m128 c2 = _mm_load_ps(&matrix.m[2][0]);
    const __m128 c3 = _mm_load_ps(&matrix.m[3][0]);

    __m128 result = _mm_mul_ps(_mm_set1_ps(value.x), c0);
    result = _mm_add_ps(result, _mm_mul_ps(_mm_set1_ps(value.y), c1));
    result = _mm_add_ps(result, _mm_mul_ps(_mm_set1_ps(value.z), c2));
    result = _mm_add_ps(result, _mm_mul_ps(_mm_set1_ps(w), c3));
    return result;
}

[[nodiscard]] inline float3 StoreXYZ(__m128 value) {
    alignas(16) float lanes[4] = {};
    _mm_store_ps(lanes, value);
    return {lanes[0], lanes[1], lanes[2]};
}

inline void TransformPoints(const float4x4& matrix, std::span<const float3> points,
                            std::span<float3> outPoints) {
    for (std::size_t i = 0; i < points.size(); ++i) {
        outPoints[i] = StoreXYZ(TransformXYZ(matrix, points[i], 1.0F));
    }
}

inline void TransformVectors(const float4x4& matrix, std::span<const float3> vectors,
                             std::span<float3> outVectors) {
    for (std::size_t i = 0; i < vectors.size(); ++i) {
        outVectors[i] = StoreXYZ(TransformXYZ(matrix, vectors[i], 0.0F));
    }
}

inline void Normalize3Batch(std::span<const float3> values, std::span<float3> outValues) {
    for (std::size_t i = 0; i < values.size(); ++i) {
        const __m128 value = _mm_set_ps(0.0F, values[i].z, values[i].y, values[i].x);
        const __m128 dot = _mm_dp_ps(value, value, 0x77);
        const float length = _mm_cvtss_f32(_mm_sqrt_ss(dot));
        if (length <= kEpsilon) {
            outValues[i] = {};
            continue;
        }

        outValues[i] = StoreXYZ(_mm_mul_ps(value, _mm_set1_ps(1.0F / length)));
    }
}
} // namespace sse41

#endif // DUCT_HAS_SSE41

// Initialize SIMD dispatch — call once at startup
inline void InitSIMD() {
    g_SelectedBackend = ResolveBackend(DetectBackend());

#if DUCT_HAS_SSE41
    if (g_SelectedBackend == Backend::SSE4_1) {
        g_Mat4Multiply = sse41::Mat4Mul;
        g_Mat4Vec4Multiply = sse41::Mat4Vec4Mul;
        g_Vec4Dot = sse41::Vec4Dot;
        g_Vec3Dot = sse41::Vec3Dot;
        g_Vec3Cross = sse41::Vec3Cross;
        return;
    }
#endif

    g_Mat4Multiply = scalar::Mat4Mul;
    g_Mat4Vec4Multiply = scalar::Mat4Vec4Mul;
    g_Vec4Dot = scalar::Vec4Dot;
    g_Vec3Dot = scalar::Vec3Dot;
    g_Vec3Cross = scalar::Vec3Cross;
    g_SelectedBackend = Backend::Scalar;
}

// Batch transforms are affine/homogeneous xyz helpers; they do not perform perspective divide.
// Exact in-place spans are allowed; partially overlapping spans are rejected.
[[nodiscard]] inline Result<void> TryTransformPoints(const float4x4& matrix,
                                                     std::span<const float3> points,
                                                     std::span<float3> outPoints) {
    if (outPoints.size() < points.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransformPoints output span is smaller than input span",
                                 duct::ErrorSubsystem::Core);
    }
    if (detail::HasPartialOverlap(points, outPoints)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransformPoints input/output spans partially overlap",
                                 duct::ErrorSubsystem::Core);
    }

#if DUCT_HAS_SSE41
    if (g_SelectedBackend == Backend::SSE4_1) {
        sse41::TransformPoints(matrix, points, outPoints);
        return Result<void>::Ok();
    }
#endif

    scalar::TransformPoints(matrix, points, outPoints);
    return Result<void>::Ok();
}

inline void TransformPoints(const float4x4& matrix, std::span<const float3> points,
                            std::span<float3> outPoints) {
    TryTransformPoints(matrix, points, outPoints).Unwrap();
}

[[nodiscard]] inline Result<void> TryTransformVectors(const float4x4& matrix,
                                                      std::span<const float3> vectors,
                                                      std::span<float3> outVectors) {
    if (outVectors.size() < vectors.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransformVectors output span is smaller than input span",
                                 duct::ErrorSubsystem::Core);
    }
    if (detail::HasPartialOverlap(vectors, outVectors)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransformVectors input/output spans partially overlap",
                                 duct::ErrorSubsystem::Core);
    }

#if DUCT_HAS_SSE41
    if (g_SelectedBackend == Backend::SSE4_1) {
        sse41::TransformVectors(matrix, vectors, outVectors);
        return Result<void>::Ok();
    }
#endif

    scalar::TransformVectors(matrix, vectors, outVectors);
    return Result<void>::Ok();
}

inline void TransformVectors(const float4x4& matrix, std::span<const float3> vectors,
                             std::span<float3> outVectors) {
    TryTransformVectors(matrix, vectors, outVectors).Unwrap();
}

[[nodiscard]] inline Result<void> TryNormalize3Batch(std::span<const float3> values,
                                                     std::span<float3> outValues) {
    if (outValues.size() < values.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Normalize3Batch output span is smaller than input span",
                                 duct::ErrorSubsystem::Core);
    }
    if (detail::HasPartialOverlap(values, outValues)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Normalize3Batch input/output spans partially overlap",
                                 duct::ErrorSubsystem::Core);
    }

#if DUCT_HAS_SSE41
    if (g_SelectedBackend == Backend::SSE4_1) {
        sse41::Normalize3Batch(values, outValues);
        return Result<void>::Ok();
    }
#endif

    scalar::Normalize3Batch(values, outValues);
    return Result<void>::Ok();
}

inline void Normalize3Batch(std::span<const float3> values, std::span<float3> outValues) {
    TryNormalize3Batch(values, outValues).Unwrap();
}

} // namespace duct::math::simd
