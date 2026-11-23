#pragma once

#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/vec4.h"
#include "engine/resource/resource_handle.h"

#include <string>
#include <unordered_map>

namespace duct::resource {
class TextureResource;
}

namespace duct::scene {

struct LightmapSurface {
    core::AssetId mesh;
    core::ArtifactId artifact;
    // Normalized rectangle: atlas UV = validated receiver UV1 * xy + zw.
    math::float4 uvScaleBias{};
};

struct LightmapSet {
    core::ArtifactId artifactId{};
    std::string inputRevision;
    resource::Handle<resource::TextureResource> atlas;
    std::unordered_map<core::SceneEntityId, LightmapSurface, core::SceneEntityIdHash> surfaces;
};

} // namespace duct::scene
