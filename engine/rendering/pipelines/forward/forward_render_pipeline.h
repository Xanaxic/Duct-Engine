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

inline const render::PipelineId kForwardRenderPipelineId{"duct.forward"};

struct DeviceServices {
    rhi::Device* rhiDevice = nullptr;
    gpu_runtime::GpuRuntime* gpuRuntime = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::ResourceRegistry* resourceRegistry = nullptr;
    rhi::PresentationTargetHandle primaryPresentationTarget{};
};

enum class ViewportOutput : std::uint8_t {
    Swapchain = 0,
    ViewportTexture,
};

enum class EnvironmentPolicy : std::uint8_t {
    RequireActiveEnvironment = 0,
    AllowNoEnvironment,
};

struct ForwardPipelineCreateOptions {
    ViewportOutput output = ViewportOutput::Swapchain;
    bool preserveSceneDepth = false;
    EnvironmentPolicy environmentPolicy = EnvironmentPolicy::RequireActiveEnvironment;
};

struct ForwardPipelineFrameSettings {
    render::FrameSerial serial{};
    rhi::ClearColor clearColor{};
    render::ObjectMaskRequest objectMask{};
};

class ForwardPipeline final : public render::IPipeline {
  public:
    [[nodiscard]] auto PipelineId() const noexcept -> render::PipelineId override;
    [[nodiscard]] auto CreateInstance(const render::PipelineCreateContext& context)
        -> Result<std::unique_ptr<render::PipelineInstance>> override;
};

} // namespace duct::render_pipeline_forward
