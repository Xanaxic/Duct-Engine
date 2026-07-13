#include "engine/rendering/render_assets/geometry/geometry_asset.h"

#include <string>

namespace duct::render_assets::geometry {

auto ForwardTraditionalGeometrySupport() noexcept -> GeometryBackendSupport {
    return GeometryBackendSupport{
        .staticPbr = true,
        .skinning = false,
        .morphTargets = false,
        .meshlets = false,
    };
}

auto ValidateGeometryBackendCompatibility(const resource::MeshResource& mesh,
                                          const GeometryBackendSupport& support) -> Result<void> {
    auto schema = resource::ValidateMeshAsset(mesh);
    if (schema.IsErr()) {
        return Result<void>::Err(std::move(schema).TakeError());
    }
    if (!support.staticPbr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend does not support StaticPBR streams",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (mesh.HasSkinningData() && !support.skinning) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend does not support skinned mesh execution",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (mesh.HasMorphTargetData() && !support.morphTargets) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend does not support morph/deformer execution",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (mesh.GetMeshletData().presence == resource::MeshOptionalBlockPresence::Present &&
        !support.meshlets) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend does not support meshlet execution",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (mesh.GetAsset().compatibility == resource::GeometryBackendCompatibility::RequiresSkinning &&
        !support.skinning) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend compatibility requires skinning support",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (mesh.GetAsset().compatibility ==
            resource::GeometryBackendCompatibility::RequiresMorphTargets &&
        !support.morphTargets) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend compatibility requires morph target support",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (mesh.GetAsset().compatibility == resource::GeometryBackendCompatibility::MeshletReady &&
        !support.meshlets) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend compatibility requires meshlet support",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace duct::render_assets::geometry
