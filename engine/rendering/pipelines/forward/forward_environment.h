#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_diagnostics.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/scene_renderer/render_scene_frame.h"
#include "engine/rendering/shader_system/shader_types.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cstdint>
#include <memory>

namespace duct::render_residency {
class RenderResidencyManager;
class RenderResidencyUploadTransaction;
} // namespace duct::render_residency

namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::rhi {
class RHIDevice;
}

namespace duct::render_pipeline_forward {

struct ForwardPreparedEnvironment {
    rhi::BindGroupHandle bindGroup{};
    bool useImageBasedLighting = false;
    bool drawSkybox = false;
};

class ForwardEnvironment final {
  public:
    static auto Create(rhi::RHIDevice& device, const shader::PipelineLayoutDescriptor& sceneLayout)
        -> Result<std::unique_ptr<ForwardEnvironment>>;

    ~ForwardEnvironment();

    ForwardEnvironment(const ForwardEnvironment&) = delete;
    auto operator=(const ForwardEnvironment&) -> ForwardEnvironment& = delete;
    ForwardEnvironment(ForwardEnvironment&&) = delete;
    auto operator=(ForwardEnvironment&&) -> ForwardEnvironment& = delete;

    [[nodiscard]] auto Layout() const noexcept -> rhi::BindGroupLayoutHandle {
        return environmentBindGroupLayout_;
    }
    [[nodiscard]] auto Prepared() const noexcept -> const ForwardPreparedEnvironment& {
        return prepared_;
    }

    [[nodiscard]] auto Prepare(const scene_renderer::RenderSceneEnvironmentState& environment,
                               ForwardEnvironmentPolicy policy, resource::AssetRegistry& assets,
                               resource::ResourceRegistry& resources,
                               render_residency::RenderResidencyManager& residency,
                               ForwardPipelineFrameDiagnostics& diagnostics,
                               render_residency::RenderResidencyUploadTransaction* upload)
        -> Result<void>;

    void Invalidate() noexcept;

  private:
    ForwardEnvironment() noexcept = default;
    void Destroy() noexcept;

    rhi::RHIDevice* device_ = nullptr;
    rhi::BindGroupLayoutHandle environmentBindGroupLayout_{};
    resource::ResourceRegistry* resourceRegistry_ = nullptr;
    resource::ResourceHandle<resource::TextureResource> brdfLutHandle_{};
    ForwardPreparedEnvironment prepared_{};
};

} // namespace duct::render_pipeline_forward
