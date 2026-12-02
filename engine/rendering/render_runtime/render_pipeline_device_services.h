#pragma once

#include "engine/rendering/scene_renderer/render_irradiance_volume.h"

#include "engine/core/config/engine_config.h"
#include "engine/core/profiler/profile_owner.h"

#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <vector>

namespace duct::gpu_runtime {
class Runtime;
} // namespace duct::gpu_runtime

namespace duct::resource {
class AssetRegistry;
class MaterialTextureReader;
class Registry;
} // namespace duct::resource

namespace duct::render_runtime {

struct PipelineDeviceServices {
    rhi::Device* rhiDevice = nullptr;
    gpu_runtime::Runtime* gpuRuntime = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::Registry* resourceRegistry = nullptr;
    rhi::PresentationTargetHandle primaryPresentationTarget{};
    resource::MaterialTextureReader* materialTextureReader = nullptr;
};

struct PipelineViewSettings {
    render::OutputId outputId{};
    rhi::ClearColor clearColor{};
    ViewShading shading{};
    render::IndirectLightingView indirectLightingView = render::IndirectLightingView::Normal;
    render::ObjectMaskRequest objectMask{};
    profiler::Owner owner = profiler::Owner::Scene;
    std::string displayNamePrefix;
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
};

struct PipelineFrameSettings {
    render::FrameSerial serial{};
    std::vector<PipelineViewSettings> views{};
    float deltaSeconds = 0.0F;
    config::TemporalAntiAliasingConfig temporalAntiAliasing{};
    bool queueBatches = false;
};

} // namespace duct::render_runtime
