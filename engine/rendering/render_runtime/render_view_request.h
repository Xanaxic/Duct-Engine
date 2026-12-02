#pragma once

#include "engine/rendering/scene_renderer/render_irradiance_volume.h"

#include "engine/core/profiler/profile_owner.h"

#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/render_core/reflection_shadow_capture.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_indirect_lighting.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/render_core/render_runtime_contract.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/scene/components/camera_view.h"

#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace duct::scene_renderer {
struct RenderReflectionProbe;
}

namespace duct::render_runtime {

struct ViewMainWorld {};

struct ViewAttachedWorld {
    render::WorldId id{};
};

using ViewWorld = std::variant<ViewMainWorld, ViewAttachedWorld>;

struct ViewEcsCamera {};

struct ViewExternalCamera {
    scene::CameraView view{};
};

using ViewCamera = std::variant<ViewEcsCamera, ViewExternalCamera>;

struct ViewLitShading {};

struct ViewWireframeShading {
    math::float4 color{};
};

using ViewShading = std::variant<ViewLitShading, ViewWireframeShading>;

struct EnvironmentOverride {
    core::AssetId environmentAssetId{};
    bool drawSkybox = false;
};

struct ViewRequest {
    render::OutputId outputId{};
    ViewWorld world{};
    render::FrameKind frameKind = render::FrameKind::Scene;
    ViewCamera camera{};
    ViewShading shading{};
    render::IndirectLightingView indirectLightingView = render::IndirectLightingView::Normal;
    render::Extent2D extent{};
    rhi::ClearColor clearColor{};
    std::optional<EnvironmentOverride> environmentFallback{};
    render::ObjectMaskRequest objectMask{};
    std::vector<core::SceneEntityId> hiddenSceneEntityIds{};
    profiler::Owner owner = profiler::Owner::Scene;
    std::string displayNamePrefix{};
    bool captureReflectionRadiance = false;
    render::MaterialTextureViewRole materialTextureRole = render::MaterialTextureViewRole::MainView;
    std::shared_ptr<render::ReflectionShadowCapture> reflectionShadows{};
    bool enableDepthNormalPrepass = false;
    bool requestSceneDepthReadback = false;
    bool requestSceneMotionReadback =
        false; // Add a SceneMotion producer for an explicit graph reader.
    std::shared_ptr<const scene_renderer::RenderIrradianceVolume> irradianceVolume{};
    std::vector<core::SceneEntityId> reflectionProbePreviews{};
    core::SceneEntityId irradianceProbePreview{};
    // Whole immutable preview; null keeps authored asset references. Its owner retains CPU
    // versions.
    std::shared_ptr<const std::vector<scene_renderer::RenderReflectionProbe>> reflectionPreview{};
    render::ExposureHistoryContext exposureContext{};
};

} // namespace duct::render_runtime
