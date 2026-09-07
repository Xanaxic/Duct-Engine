#pragma once

#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_pipeline.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstdint>
#include <memory>

namespace duct::gpu_runtime {
class GpuRuntime;
} // namespace duct::gpu_runtime

namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::render_pipeline_forward {

inline const render::RenderPipelineId kForwardRenderPipelineId{"duct.forward"};

struct ForwardPipelineDeviceServices {
    rhi::RHIDevice* rhiDevice = nullptr;
    gpu_runtime::GpuRuntime* gpuRuntime = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::ResourceRegistry* resourceRegistry = nullptr;
    rhi::PresentationTargetHandle primaryPresentationTarget{};
};

enum class ForwardViewportOutput : std::uint8_t {
    Swapchain = 0,
    ViewportTexture,
};

enum class ForwardEnvironmentPolicy : std::uint8_t {
    RequireActiveEnvironment = 0,
    AllowNoEnvironment,
};

struct ForwardPipelineCreateOptions {
    ForwardViewportOutput output = ForwardViewportOutput::Swapchain;
    bool preserveSceneDepth = false;
    ForwardEnvironmentPolicy environmentPolicy = ForwardEnvironmentPolicy::RequireActiveEnvironment;
};

struct ForwardPipelineFrameSettings {
    render::RenderFrameSerial serial{};
    rhi::ClearColor clearColor{};
    render::ObjectMaskRequest objectMask{};
};

class ForwardRenderPipeline final : public render::IRenderPipeline {
  public:
    [[nodiscard]] auto PipelineId() const noexcept -> render::RenderPipelineId override;
    [[nodiscard]] auto CreateInstance(const render::RenderPipelineCreateContext& context)
        -> Result<std::unique_ptr<render::RenderPipelineInstance>> override;
};

} // namespace duct::render_pipeline_forward
