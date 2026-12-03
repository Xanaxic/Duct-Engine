#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_diagnostics.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/scene_renderer/render_scene_frame.h"
#include "engine/rendering/shader_system/shader_types.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_types/texture_resource.h"

#include "engine/core/math/vec4.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include <array>
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace duct::render_residency {
struct EnvironmentRecord;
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

namespace duct::gpu_runtime {
class Runtime;
}

namespace duct::render_pipeline_forward {
struct GeometryDraws;

struct LocalReflectionUniforms {
    math::float4 params{};
    std::array<math::float4, render::kReflectionProbeSlots> boxMinBlend{};
    std::array<math::float4, render::kReflectionProbeSlots> boxMaxLod{};
    std::array<math::float4, render::kReflectionProbeSlots> capturePriority{};
};
static_assert(sizeof(LocalReflectionUniforms) == 400);

struct PreparedLocalReflections {
    std::array<rhi::CombinedImageSamplerBinding, 4> globalTextures{};
    std::array<rhi::CombinedImageSamplerBinding, render::kReflectionProbeSlots> localTextures{};
    LocalReflectionUniforms localUniforms{};
};

struct PreparedEnvironment {
    rhi::BindGroupHandle bindGroup{};
    float maxPrefilterLod = 0.0F;
    bool useImageBasedLighting = false;
    bool drawSkybox = false;
    bool hasGlobalIrradiance = false;
    bool uploadingGlobalEnvironment = false;
    rhi::CombinedImageSamplerBinding globalIrradiance{};
    std::array<rhi::TextureHandle, 4> globalImages{};
    std::unique_ptr<PreparedLocalReflections> local;
};

class Environment final {
  public:
    static auto Create(rhi::Device& device, gpu_runtime::Runtime& gpuRuntime,
                       const shader::PipelineLayoutDescriptor& sceneLayout)
        -> Result<std::unique_ptr<Environment>>;

    [[nodiscard]] auto EnsureLocalLayout(const shader::PipelineLayoutDescriptor& sceneLayout)
        -> Result<void>;
    [[nodiscard]] auto LocalLayout() const noexcept -> rhi::BindGroupLayoutHandle {
        return localLayout_;
    }
    [[nodiscard]] auto BindLocalDraws(const render::OutputId& output,
                                      rhi::FrameResourceContext frame,
                                      const PreparedLocalReflections& environment,
                                      GeometryDraws& draws) -> Result<void>;
    [[nodiscard]] auto RetireView(const render::OutputId& output, rhi::GpuRetirementToken token)
        -> Result<void>;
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
                               render_residency::UploadTransaction* upload,
                               const scene_renderer::ViewReflectionProbes& probes = {},
                               render_residency::EnvironmentRecord* physical = nullptr)
        -> Result<PreparedEnvironment>;

  private:
    Environment() noexcept = default;
    void Destroy() noexcept;

    rhi::Device* device_ = nullptr;
    gpu_runtime::Runtime* gpuRuntime_ = nullptr;
    rhi::BindGroupLayoutHandle localLayout_{};
    struct LocalBinding {
        rhi::BufferHandle ubo{};
        rhi::BindGroupHandle bindGroup{};
        std::array<rhi::CombinedImageSamplerBinding, 12> images{};
        LocalReflectionUniforms uniforms{};
    };
    using MaskBindings = std::unordered_map<std::uint32_t, LocalBinding>;
    std::unordered_map<std::string, std::vector<MaskBindings>> localBindings_;
    rhi::BindGroupLayoutHandle environmentBindGroupLayout_{};
    resource::Registry* resourceRegistry_ = nullptr;
    resource::Handle<resource::TextureResource> brdfLutHandle_{};
};

} // namespace duct::render_pipeline_forward
