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
        return Result<void>::Err(schema.GetError(), std::string(schema.GetMessage()));
    }
    if (!support.staticPbr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend does not support StaticPBR streams");
    }
    if (mesh.HasSkinningData() && !support.skinning) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend does not support skinned mesh execution");
    }
    if (mesh.HasMorphTargetData() && !support.morphTargets) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend does not support morph/deformer execution");
    }
    if (mesh.GetMeshletData().presence == resource::MeshOptionalBlockPresence::Present &&
        !support.meshlets) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend does not support meshlet execution");
    }
    if (mesh.GetAsset().compatibility == resource::GeometryBackendCompatibility::RequiresSkinning &&
        !support.skinning) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend compatibility requires skinning support");
    }
    if (mesh.GetAsset().compatibility ==
            resource::GeometryBackendCompatibility::RequiresMorphTargets &&
        !support.morphTargets) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend compatibility requires morph target support");
    }
    if (mesh.GetAsset().compatibility == resource::GeometryBackendCompatibility::MeshletReady &&
        !support.meshlets) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Geometry backend compatibility requires meshlet support");
    }
    return Result<void>::Ok();
}

} // namespace duct::render_assets::geometry
