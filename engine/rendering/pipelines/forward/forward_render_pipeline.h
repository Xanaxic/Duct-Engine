#pragma once

#include "engine/rendering/scene_renderer/render_irradiance_volume.h"

#include "engine/core/config/engine_config.h"
#include "engine/core/profiler/profile_owner.h"

#include "engine/core/math/vec4.h"
#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/render_core/reflection_shadow_capture.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_indirect_lighting.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/render_core/render_pipeline.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstdint>
#include <memory>
#include <variant>

namespace duct::gpu_runtime {
class Runtime;
} // namespace duct::gpu_runtime

namespace duct::resource {
class AssetRegistry;
class Registry;
class MaterialTextureReader;
} // namespace duct::resource

namespace duct::render_pipeline_forward {

inline const render::PipelineId kRenderPipelineId{"duct.forward"};

struct DeviceServices {
    rhi::Device* rhiDevice = nullptr;
    gpu_runtime::Runtime* gpuRuntime = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::Registry* resourceRegistry = nullptr;
    rhi::PresentationTargetHandle primaryPresentationTarget{};
    resource::MaterialTextureReader* materialTextureReader = nullptr;
};

enum class ViewportOutput : std::uint8_t {
    Swapchain = 0,
    ViewportTexture,
};

enum class EnvironmentPolicy : std::uint8_t {
    RequireActiveEnvironment = 0,
    AllowNoEnvironment,
};

struct PipelineCreateOptions {
    ViewportOutput output = ViewportOutput::Swapchain;
    bool preserveSceneDepth = false;
    EnvironmentPolicy environmentPolicy = EnvironmentPolicy::RequireActiveEnvironment;
    rhi::Format viewportColorFormat = rhi::Format::R8G8B8A8_UNorm;
};

struct ViewLitShading {};

struct ViewWireframeShading {
    math::float4 color{};
};

using ViewShading = std::variant<ViewLitShading, ViewWireframeShading>;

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

class Pipeline final : public render::IPipeline {
  public:
    [[nodiscard]] auto PipelineId() const noexcept -> render::PipelineId override;
    [[nodiscard]] auto CreateInstance(const render::PipelineCreateContext& context)
        -> Result<std::unique_ptr<render::PipelineInstance>> override;
};

} // namespace duct::render_pipeline_forward
