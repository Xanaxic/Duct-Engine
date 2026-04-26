#pragma once

#include "../error/result.h"
#include "mat4.h"
#include "quat.h"
#include "vec3.h"

#include <string>

namespace duct {
namespace math {

// High-level TRS transform — safer than raw float4x4 for position/rotation/scale.
// Does NOT support shear or reflection; use float4x4 directly for those.
struct Transform {
    float3 position{};
    Quat rotation = Quat::Identity();
    float3 scale{1.0F, 1.0F, 1.0F};

    [[nodiscard]] static constexpr Transform Identity() {
        return {};
    }

    [[nodiscard]] inline float4x4 ToMat4() const {
        return float4x4::TRS(position, rotation, scale);
    }

    [[nodiscard]] static inline Result<Transform> TryFromMat4(const float4x4& m) {
        auto decomposeResult = m.TryDecompose();
        if (!decomposeResult.IsOk()) {
            return Result<Transform>::Err(decomposeResult.GetError(),
                                          std::string(decomposeResult.GetMessage()));
        }
        const auto& dec = decomposeResult.Unwrap();
        if (dec.hasShear || dec.hasReflection) {
            return Result<Transform>::Err(
                ErrorCode::InvalidData,
                "float4x4 contains shear/reflection and cannot be represented as Transform");
        }
        Transform t;
        t.position = dec.translation;
        t.rotation = dec.rotation;
        t.scale = dec.scale;
        return Result<Transform>::Ok(t);
    }

    [[nodiscard]] static inline Result<Transform> TryCombine(const Transform& parent,
                                                              const Transform& child) {
        // child is applied first, then parent: parent * child
        float4x4 parentMat = parent.ToMat4();
        float4x4 childMat = child.ToMat4();
        float4x4 combined = parentMat * childMat;
        return TryFromMat4(combined);
    }

    [[nodiscard]] static inline Transform Combine(const Transform& parent,
                                                   const Transform& child) {
        return TryCombine(parent, child).Unwrap();
    }

    [[nodiscard]] inline Result<Transform> TryInverse() const {
        auto inverseMatrix = ToMat4().TryInverse();
        if (inverseMatrix.IsErr()) {
            return Result<Transform>::Err(inverseMatrix.GetError(),
                                          std::string(inverseMatrix.GetMessage()));
        }
        return TryFromMat4(inverseMatrix.Unwrap());
    }

    [[nodiscard]] inline Transform Inverse() const {
        return TryInverse().Unwrap();
    }

    [[nodiscard]] inline float3 TransformPoint(float3 p) const {
        // p' = R * (s * p) + t
        float3 scaled{p.x * scale.x, p.y * scale.y, p.z * scale.z};
        float3 rotated = rotation.RotateVector(scaled);
        return rotated + position;
    }

    [[nodiscard]] inline float3 TransformVector(float3 v) const {
        // v' = R * (s * v)
        float3 scaled{v.x * scale.x, v.y * scale.y, v.z * scale.z};
        return rotation.RotateVector(scaled);
    }

    [[nodiscard]] inline float3 TransformDirection(float3 d) const {
        // d' = R * d — rotation only, no scale (for normals/directions)
        return rotation.RotateVector(d);
    }
};

// Operators
[[nodiscard]] constexpr bool operator==(const Transform& lhs, const Transform& rhs) {
    return lhs.position == rhs.position && lhs.rotation == rhs.rotation &&
           lhs.scale == rhs.scale;
}

[[nodiscard]] constexpr bool operator!=(const Transform& lhs, const Transform& rhs) {
    return !(lhs == rhs);
}

} // namespace math
} // namespace duct
