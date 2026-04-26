#pragma once

#include "../error/result.h"
#include "mat4.h"
#include "quat.h"
#include "vec3.h"

#include <cmath>
#include <string>

namespace duct {
namespace math {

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
                ErrorCode::InvalidData,
                "DualQuat can only encode rigid transforms with unit scale");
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
            return Result<DualQuat>::Err(decomposeResult.GetError(),
                                         std::string(decomposeResult.GetMessage()));
        }

        const TRSDecomposition& decomposition = decomposeResult.Unwrap();
        if (decomposition.hasShear || decomposition.hasReflection) {
            return Result<DualQuat>::Err(
                ErrorCode::InvalidData, "DualQuat cannot encode matrices with shear or reflection");
        }
        return TryFromTRS(decomposition.translation, decomposition.rotation, decomposition.scale);
    }

    // Convenience wrapper around TryFromMatrix. Only rigid matrices are accepted.
    [[nodiscard]] static inline DualQuat FromMatrix(const float4x4& m) {
        return TryFromMatrix(m).Unwrap();
    }

    [[nodiscard]] inline DualQuat Normalized() const {
        float realLen = std::sqrt(Dot(real, real));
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

    // Dual Quaternion Linear Blending (DLB) for skeletal animation
    // Blends multiple dual quaternions by weights, returns normalized result
    [[nodiscard]] static inline DualQuat DLB(const DualQuat* dq, const float* weights, int count) {
        if (count <= 0) {
            return Identity();
        }

        // Ensure shortest-path rotation for blending
        Quat baseReal = dq[0].real;
        if (Dot(baseReal, dq[0].real) < 0.0F) {
            baseReal = -baseReal;
        }

        Quat blendedReal{0.0F, 0.0F, 0.0F, 0.0F};
        Quat blendedDual{0.0F, 0.0F, 0.0F, 0.0F};

        for (int i = 0; i < count; ++i) {
            Quat ri = dq[i].real;
            // Antipodality: flip sign if dot with base is negative
            if (Dot(ri, baseReal) < 0.0F) {
                ri = -ri;
            }
            blendedReal.x += ri.x * weights[i];
            blendedReal.y += ri.y * weights[i];
            blendedReal.z += ri.z * weights[i];
            blendedReal.w += ri.w * weights[i];

            Quat di = dq[i].dual;
            if (Dot(dq[i].real, baseReal) < 0.0F) {
                di = -di;
            }
            blendedDual.x += di.x * weights[i];
            blendedDual.y += di.y * weights[i];
            blendedDual.z += di.z * weights[i];
            blendedDual.w += di.w * weights[i];
        }

        return DualQuat{blendedReal, blendedDual}.Normalized();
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

} // namespace math
} // namespace duct
