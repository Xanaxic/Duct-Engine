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
class Manager;
class UploadTransaction;
} // namespace duct::render_residency

namespace duct::resource {
class AssetRegistry;
class Registry;
} // namespace duct::resource

namespace duct::rhi {
class Device;
}

namespace duct::render_pipeline_forward {

struct PreparedEnvironment {
    rhi::BindGroupHandle bindGroup{};
    bool useImageBasedLighting = false;
    bool drawSkybox = false;
};

class Environment final {
  public:
    static auto Create(rhi::Device& device, const shader::PipelineLayoutDescriptor& sceneLayout)
        -> Result<std::unique_ptr<Environment>>;

    ~Environment();

    Environment(const Environment&) = delete;
    auto operator=(const Environment&) -> Environment& = delete;
    Environment(Environment&&) = delete;
    auto operator=(Environment&&) -> Environment& = delete;

    [[nodiscard]] auto Layout() const noexcept -> rhi::BindGroupLayoutHandle {
        return environmentBindGroupLayout_;
    }
    [[nodiscard]] static auto
    ValidateAdmission(const scene_renderer::RenderSceneEnvironmentState& environment,
                      EnvironmentPolicy policy, PipelineFrameDiagnostics& diagnostics)
        -> Result<void>;

    // The scene state has passed ValidateAdmission; this prepares resources consumed by Lit.
    [[nodiscard]] auto Prepare(const scene_renderer::RenderSceneEnvironmentState& environment,
                               resource::AssetRegistry& assets, resource::Registry& resources,
                               render_residency::Manager& residency,
                               render_residency::UploadTransaction* upload)
        -> Result<PreparedEnvironment>;

  private:
    Environment() noexcept = default;
    void Destroy() noexcept;

    rhi::Device* device_ = nullptr;
    rhi::BindGroupLayoutHandle environmentBindGroupLayout_{};
    resource::Registry* resourceRegistry_ = nullptr;
    resource::Handle<resource::TextureResource> brdfLutHandle_{};
};

} // namespace duct::render_pipeline_forward
