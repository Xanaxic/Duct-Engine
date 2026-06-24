#include "engine/scene/transform_utils.h"

#include "engine/core/error/error_code.h"

namespace duct::scene {

auto ComposeWorldMatrix(const Transform& localTransform, const math::float4x4& parentWorld)
    -> Result<math::float4x4> {
    // Build the local matrix.  float4x4::TRS is a pure function that cannot fail
    // for finite inputs, but we keep the call explicit so static analysis sees it.
    const math::float4x4 localMatrix =
        math::float4x4::TRS(localTransform.position, localTransform.rotation, localTransform.scale);

    // Left-multiply by parent: worldMatrix = parentWorld * localMatrix.
    const math::float4x4 worldMatrix = parentWorld * localMatrix;
    return Result<math::float4x4>::Ok(worldMatrix);
}

auto DecomposeWorldMatrixToLocal(const math::float4x4& worldMatrix,
                                 const math::float4x4& parentWorld)
    -> Result<Transform> {
    // Invert the parent to transform world → local space.
    auto inverseResult = parentWorld.TryInverse();
    if (inverseResult.IsErr()) {
        return Result<Transform>::Err(
            inverseResult.GetError(),
            "DecomposeWorldMatrixToLocal: parentWorld is singular and cannot be inverted — "
            "ensure the parent entity has non-zero, non-degenerate scale");
    }

    const math::float4x4 parentInverse = std::move(inverseResult).Unwrap();
    const math::float4x4 localMatrix   = parentInverse * worldMatrix;

    // Decompose local matrix into TRS.  Reject shear/reflection: the gizmo
    // operates in TRS space and must not produce such matrices.
    auto decomposeResult = localMatrix.TryDecompose();
    if (decomposeResult.IsErr()) {
        return Result<Transform>::Err(
            decomposeResult.GetError(),
            "DecomposeWorldMatrixToLocal: local matrix decomposition failed: " +
                std::string(decomposeResult.GetMessage()));
    }

    const auto& dec = decomposeResult.Unwrap();
    if (dec.hasShear || dec.hasReflection) {
        return Result<Transform>::Err(
            ErrorCode::InvalidData,
            "DecomposeWorldMatrixToLocal: local matrix contains shear or reflection "
            "and cannot be represented as a TRS Transform");
    }

    Transform t;
    t.position = dec.translation;
    t.rotation = dec.rotation;
    t.scale    = dec.scale;
    return Result<Transform>::Ok(t);
}

} // namespace duct::scene
