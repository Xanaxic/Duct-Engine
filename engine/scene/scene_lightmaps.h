#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/vec4.h"
#include "engine/resource/resource_handle.h"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

namespace duct::resource {
class LightmapResource;
}

namespace duct::scene {

enum class LightmapQuality : std::uint32_t { Preview = 0, Final = 1 };

struct LightmapBakeSettings {
    float texelsPerMeter = 16.0F;
    std::uint32_t preferredPageEdge = 2048;

    LightmapQuality quality = LightmapQuality::Final;

    bool operator==(const LightmapBakeSettings&) const = default;
};

[[nodiscard]] auto ValidateLightmapBakeSettings(LightmapBakeSettings settings) -> Result<void>;

struct LightmapSurface {
    core::AssetId mesh;
    core::ArtifactId artifact;
    // Normalized rectangle: atlas UV = validated receiver UV1 * xy + zw.
    math::float4 uvScaleBias{};
    std::uint32_t pageIndex = 0, tilesX = 1, tilesY = 1;
    std::uint32_t surfaceSlot = 0;
};

struct LightmapSet {
    core::ArtifactId artifactId{};
    std::string inputRevision;
    // Only a session atlas needs sample quality in place of a content-derived ArtifactId.
    std::uint32_t samplePairs = 0;
    std::optional<LightmapBakeSettings> bakeSettings;
    resource::Handle<resource::LightmapResource> atlas;
    std::unordered_map<core::SceneEntityId, LightmapSurface, core::SceneEntityIdHash> surfaces;
};

} // namespace duct::scene
