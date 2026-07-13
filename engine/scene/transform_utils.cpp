#include "engine/scene/transform_utils.h"

#include "engine/core/error/error_code.h"

namespace duct::scene {

auto ComposeWorldMatrix(const Transform& localTransform, const duct::math::float4x4& parentWorld)
    -> Result<duct::math::float4x4> {
    // Build the local matrix.  float4x4::TRS is a pure function that cannot fail
    // for finite inputs, but we keep the call explicit so static analysis sees it.
    const duct::math::float4x4 localMatrix = duct::math::float4x4::TRS(
        localTransform.position, localTransform.rotation, localTransform.scale);

    // Left-multiply by parent: worldMatrix = parentWorld * localMatrix.
    const duct::math::float4x4 worldMatrix = parentWorld * localMatrix;
    return Result<duct::math::float4x4>::Ok(worldMatrix);
}

auto DecomposeWorldMatrixToLocal(const duct::math::float4x4& worldMatrix,
                                 const duct::math::float4x4& parentWorld) -> Result<Transform> {
    // Invert the parent to transform world → local space.
    auto inverseResult = parentWorld.TryInverse();
    if (inverseResult.IsErr()) {
        return Result<Transform>::Err(
            std::move(inverseResult).TakeError().Code(),
            "DecomposeWorldMatrixToLocal: parentWorld is singular and cannot be inverted — "
            "ensure the parent entity has non-zero, non-degenerate scale",
            duct::ErrorSubsystem::Application);
    }

    const duct::math::float4x4 parentInverse = std::move(inverseResult).Unwrap();
    const duct::math::float4x4 localMatrix = parentInverse * worldMatrix;

    // Decompose local matrix into TRS.  Reject shear/reflection: the gizmo
    // operates in TRS space and must not produce such matrices.
    auto decomposeResult = localMatrix.TryDecompose();
    if (decomposeResult.IsErr()) {
        return duct::PropagateError(
            std::move(decomposeResult).TakeError(),
            "DecomposeWorldMatrixToLocal: local matrix decomposition failed");
    }

    const auto& dec = decomposeResult.Unwrap();
    if (dec.hasShear || dec.hasReflection) {
        return Result<Transform>::Err(
            ErrorCode::InvalidData,
            "DecomposeWorldMatrixToLocal: local matrix contains shear or reflection "
            "and cannot be represented as a TRS Transform",
            duct::ErrorSubsystem::Application);
    }

    Transform t;
    t.position = dec.translation;
    t.rotation = dec.rotation;
    t.scale = dec.scale;
    return Result<Transform>::Ok(t);
}

} // namespace duct::scene
