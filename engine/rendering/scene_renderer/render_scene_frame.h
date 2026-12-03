#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/mat4.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/render_core/render_runtime_contract.h"
#include "engine/rendering/scene_renderer/culling_types.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_environment.h"
#include "engine/rendering/scene_renderer/render_irradiance_volume.h"
#include "engine/rendering/scene_renderer/render_item_batch.h"
#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/rendering/scene_renderer/render_metrics.h"
#include "engine/rendering/scene_renderer/render_ocean.h"
#include "engine/rendering/scene_renderer/render_reflection_probes.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_ref.h"
#include <optional>

#include <memory>
#include <vector>

namespace duct::resource {
class EnvironmentResource;
class LightmapResource;
class MaterialResource;
class MeshResource;
class TextureResource;
} // namespace duct::resource

namespace duct::scene_renderer {

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // worldFromLocal alignment padding
#endif

struct RenderSceneCandidate {
    duct::core::SceneEntityId sourceSceneEntity{};
    duct::ecs::EntityHandle sourceRuntimeEntity{};
    duct::math::float4x4 worldFromLocal = duct::math::float4x4::Identity();
    duct::math::AABB worldBounds{};
    bool hasWorldBounds = false;
    duct::resource::Ref<duct::resource::MeshResource> meshRef{};
    bool authoringVisible = true;
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

enum class RenderEnvironmentSource : std::uint8_t { None, HdriAsset, PhysicalParameters };

struct RenderSceneEnvironmentState {
    RenderEnvironmentData scene{};
    RenderEnvironmentStatus resolvedStatus = RenderEnvironmentStatus::NoEnvironment;
    duct::resource::Ref<duct::resource::EnvironmentResource> resolvedEnvironment{};
    duct::resource::Handle<duct::resource::EnvironmentResource> resolvedHandle{};
    bool drawSkybox = false;
    bool usedFallback = false;

    [[nodiscard]] auto Source() const noexcept -> RenderEnvironmentSource {
        if (scene.hasEnvironment && scene.physicalSky.skyMode == scene::SkyMode::Physical)
            return RenderEnvironmentSource::PhysicalParameters;
        return resolvedHandle.IsNull() ? RenderEnvironmentSource::None
                                       : RenderEnvironmentSource::HdriAsset;
    }
};

struct RenderSceneData {
    std::vector<RenderSceneCandidate> candidates;
    RenderLightingData lighting{};
    std::vector<RenderReflectionProbe> reflectionProbes;
    std::optional<RenderIrradianceVolume> irradianceVolume;
    resource::Handle<resource::LightmapResource> lightmapAtlas;
    RenderSceneEnvironmentState environment{};
    RenderOceanData ocean{};
    std::shared_ptr<const std::vector<RenderReflectionProbe>> reflectionPreview;
    RenderMetrics extraction{};
};

struct RenderSceneView {
    RenderViewData camera{};
    render::ExposureHistoryContext exposureContext{};
    ViewReflectionProbes reflectionProbes{};
    render::WorldId worldId{};
    render::OutputId outputId{};
    render::Extent2D extent{};
    render::FrameKind frameKind = render::FrameKind::Scene;
};

struct RenderSceneVisibility {
    ViewCullingResult culling{};
    RenderItemBatch items{};
};

struct RenderSceneFrame {
    render::FrameSerial serial{};
    RenderSceneData scene{};
    RenderSceneView view{};
    RenderSceneVisibility visibility{};
};

} // namespace duct::scene_renderer
