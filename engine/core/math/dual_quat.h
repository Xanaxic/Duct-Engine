#pragma once

#include "../error/result.h"
#include "mat4.h"
#include "math_utils.h"
#include "quat.h"
#include "vec3.h"

#include <cmath>
#include <span>
#include <string>

namespace duct::math {

// Dual Quaternion: rigid transformation (rotation + translation)
// DQ = q_real + ε * q_dual where ε² = 0
// q_real stores rotation, q_dual = 0.5 * t * q_real (t = translation as pure quat)
struct DualQuat {
    Quat real = Quat::Identity();
    Quat dual{0.0F, 0.0F, 0.0F, 0.0F};

    [[nodiscard]] static constexpr DualQuat Identity() {
        return {Quat::Identity(), Quat{0.0F, 0.0F, 0.0F, 0.0F}};
    }

    // From translation + rotation (uniform scale = 1)
    [[nodiscard]] static inline DualQuat FromTRS(float3 translation, Quat rotation) {
        Quat r = rotation.Normalized();
        Quat tq{translation.x, translation.y, translation.z, 0.0F};
        // dual = 0.5 * t * r
        Quat d = tq * r * 0.5F;
        return {r, d};
    }

    [[nodiscard]] static inline Result<DualQuat> TryFromTRS(float3 translation, Quat rotation,
                                                            float3 scale) {
        if (std::abs(scale.x - 1.0F) > kEpsilon || std::abs(scale.y - 1.0F) > kEpsilon ||
            std::abs(scale.z - 1.0F) > kEpsilon) {
            return Result<DualQuat>::Err(
                ErrorCode::InvalidData, "DualQuat can only encode rigid transforms with unit scale",
                duct::ErrorSubsystem::Core);
        }
        return Result<DualQuat>::Ok(FromTRS(translation, rotation));
    }

    // Convenience wrapper around TryFromTRS. Non-unit scale is a fatal misuse in debug builds.
    [[nodiscard]] static inline DualQuat FromTRS(float3 translation, Quat rotation, float3 scale) {
        return TryFromTRS(translation, rotation, scale).Unwrap();
    }

    [[nodiscard]] static inline Result<DualQuat> TryFromMatrix(const float4x4& m) {
        auto decomposeResult = m.TryDecompose();
        if (decomposeResult.IsErr()) {
            return Result<DualQuat>::Err(std::move(decomposeResult).TakeError());
        }

        const TRSDecomposition& decomposition = decomposeResult.Unwrap();
        if (decomposition.hasShear || decomposition.hasReflection) {
            return Result<DualQuat>::Err(ErrorCode::InvalidData,
                                         "DualQuat cannot encode matrices with shear or reflection",
                                         duct::ErrorSubsystem::Core);
        }
        return TryFromTRS(decomposition.translation, decomposition.rotation, decomposition.scale);
    }

    // Convenience wrapper around TryFromMatrix. Only rigid matrices are accepted.
    [[nodiscard]] static inline DualQuat FromMatrix(const float4x4& m) {
        return TryFromMatrix(m).Unwrap();
    }

    [[nodiscard]] inline DualQuat Normalized() const {
        float realLen = Sqrt(Dot(real, real));
        if (realLen <= kEpsilon) {
            return Identity();
        }
        float invLen = 1.0F / realLen;
        return {real * invLen, dual * invLen};
    }

    [[nodiscard]] constexpr DualQuat Conjugate() const {
        return {real.Conjugate(), dual.Conjugate()};
    }

    // Transform a point (applies rotation + translation)
    [[nodiscard]] inline float3 TransformPoint(float3 p) const {
        // p' = real * p * real* + 2 * dual * real*
        // where real* is conjugate of real
        DualQuat n = Normalized();
        Quat rInv = n.real.Conjugate();
        Quat pureP{p.x, p.y, p.z, 0.0F};
        Quat rotated = n.real * pureP * rInv;
        Quat transPart = n.dual * rInv * 2.0F;
        return {rotated.x + transPart.x, rotated.y + transPart.y, rotated.z + transPart.z};
    }

    // Transform a direction (rotation only, no translation)
    [[nodiscard]] inline float3 TransformVector(float3 v) const {
        Quat rInv = real.Conjugate();
        Quat pureV{v.x, v.y, v.z, 0.0F};
        Quat rotated = real * pureV * rInv;
        return {rotated.x, rotated.y, rotated.z};
    }

    // Dual Quaternion Linear Blending (DLB) for skeletal animation.
    // Blends multiple dual quaternions by weights and returns a normalized result.
    [[nodiscard]] static inline Result<DualQuat> TryDLB(const DualQuat* dq, const float* weights,
                                                        int count) {
        if (count <= 0) {
            return Result<DualQuat>::Err(ErrorCode::InvalidData,
                                         "DLB requires at least one dual quaternion",
                                         duct::ErrorSubsystem::Core);
        }
        if (dq == nullptr || weights == nullptr) {
            return Result<DualQuat>::Err(ErrorCode::InvalidData,
                                         "DLB input arrays must not be null",
                                         duct::ErrorSubsystem::Core);
        }

        if (Dot(dq[0].real, dq[0].real) <= kEpsilon) {
            return Result<DualQuat>::Err(ErrorCode::InvalidData,
                                         "DLB base rotation must be non-degenerate",
                                         duct::ErrorSubsystem::Core);
        }
        Quat baseReal = dq[0].Normalized().real;

        Quat blendedReal{0.0F, 0.0F, 0.0F, 0.0F};
        Quat blendedDual{0.0F, 0.0F, 0.0F, 0.0F};
        float weightSum = 0.0F;

        for (int i = 0; i < count; ++i) {
            if (!std::isfinite(weights[i]) || weights[i] < 0.0F) {
                return Result<DualQuat>::Err(ErrorCode::InvalidData,
                                             "DLB weights must be finite and non-negative",
                                             duct::ErrorSubsystem::Core);
            }
            if (Dot(dq[i].real, dq[i].real) <= kEpsilon) {
                return Result<DualQuat>::Err(ErrorCode::InvalidData,
                                             "DLB rotations must be non-degenerate",
                                             duct::ErrorSubsystem::Core);
            }

            DualQuat current = dq[i].Normalized();
            Quat ri = current.real;
            Quat di = current.dual;

            // Antipodality: flip both real and dual parts to blend the shortest path.
            if (Dot(ri, baseReal) < 0.0F) {
                ri = -ri;
                di = -di;
            }

            blendedReal.x += ri.x * weights[i];
            blendedReal.y += ri.y * weights[i];
            blendedReal.z += ri.z * weights[i];
            blendedReal.w += ri.w * weights[i];
            blendedDual.x += di.x * weights[i];
            blendedDual.y += di.y * weights[i];
            blendedDual.z += di.z * weights[i];
            blendedDual.w += di.w * weights[i];
            weightSum += weights[i];
        }

        if (weightSum <= kEpsilon || Dot(blendedReal, blendedReal) <= kEpsilon) {
            return Result<DualQuat>::Err(ErrorCode::InvalidData,
                                         "DLB weights must produce a non-zero blend",
                                         duct::ErrorSubsystem::Core);
        }

        return Result<DualQuat>::Ok(DualQuat{blendedReal, blendedDual}.Normalized());
    }

    [[nodiscard]] static inline DualQuat DLB(const DualQuat* dq, const float* weights, int count) {
        return TryDLB(dq, weights, count).Unwrap();
    }

    // Span-based blend for modern C++ callers.
    [[nodiscard]] static inline Result<DualQuat>
    TryBlendNormalized(std::span<const DualQuat> dqs, std::span<const float> weights) {
        if (dqs.empty()) {
            return Result<DualQuat>::Err(ErrorCode::InvalidData,
                                         "BlendNormalized requires at least one dual quaternion",
                                         duct::ErrorSubsystem::Core);
        }
        if (dqs.size() != weights.size()) {
            return Result<DualQuat>::Err(ErrorCode::InvalidData,
                                         "BlendNormalized weights must match input count",
                                         duct::ErrorSubsystem::Core);
        }
        return TryDLB(dqs.data(), weights.data(), static_cast<int>(dqs.size()));
    }

    [[nodiscard]] static inline DualQuat BlendNormalized(std::span<const DualQuat> dqs,
                                                         std::span<const float> weights) {
        return TryBlendNormalized(dqs, weights).Unwrap();
    }

    // Extract the translation component (world-space position of the origin after transform).
    [[nodiscard]] inline float3 GetTranslation() const {
        return TransformPoint(float3{0.0F, 0.0F, 0.0F});
    }

    [[nodiscard]] inline float4x4 ToMatrix() const {
        DualQuat n = Normalized();
        return float4x4::TRS(TransformPoint(float3{0.0F, 0.0F, 0.0F}), n.real,
                             float3{1.0F, 1.0F, 1.0F});
    }
};

// Operators
[[nodiscard]] constexpr DualQuat operator+(DualQuat lhs, DualQuat rhs) {
    return {lhs.real + rhs.real, lhs.dual + rhs.dual};
}

[[nodiscard]] constexpr DualQuat operator*(DualQuat dq, float scalar) {
    return {dq.real * scalar, dq.dual * scalar};
}

[[nodiscard]] constexpr DualQuat operator*(float scalar, DualQuat dq) {
    return dq * scalar;
}

[[nodiscard]] constexpr bool operator==(DualQuat lhs, DualQuat rhs) {
    return lhs.real == rhs.real && lhs.dual == rhs.dual;
}

[[nodiscard]] constexpr bool operator!=(DualQuat lhs, DualQuat rhs) {
    return !(lhs == rhs);
}

} // namespace duct::math
