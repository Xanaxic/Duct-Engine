#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_diagnostics.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/scene_renderer/render_item.h"
#include "engine/rendering/shader_system/shader_types.h"
#include "engine/resource/resource_types/material_resource.h"

#include <functional>
#include <memory>

namespace duct::gpu_runtime {
class GpuRuntime;
}

namespace duct::render_residency {
class RenderResidencyManager;
class RenderResidencyUploadTransaction;
struct MaterialResidencyRecord;
struct TextureResidencyRecord;
} // namespace duct::render_residency

namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::rhi {
class RHIDevice;
}

namespace duct::render_pipeline_forward {

struct ForwardMaterialTextureFallbacks {
    std::reference_wrapper<const render_residency::TextureResidencyRecord> albedo;
    std::reference_wrapper<const render_residency::TextureResidencyRecord> normal;
    std::reference_wrapper<const render_residency::TextureResidencyRecord> metallicRoughness;
    std::reference_wrapper<const render_residency::TextureResidencyRecord> emissive;
};

[[nodiscard]] auto CreateForwardStandardPbrFallbackTextures(
    render_residency::RenderResidencyManager& residency,
    render_residency::RenderResidencyUploadTransaction* upload)
    -> Result<ForwardMaterialTextureFallbacks>;

[[nodiscard]] auto ResolveForwardItemMaterial(
    resource::AssetRegistry& assets, resource::ResourceRegistry& resources,
    render_residency::RenderResidencyManager& residency,
    ForwardPipelineFrameDiagnostics& diagnostics, const scene_renderer::RenderItem& item,
    const ForwardMaterialTextureFallbacks& fallbacks,
    render_residency::RenderResidencyUploadTransaction* upload)
    -> Result<const render_residency::MaterialResidencyRecord*>;

class ForwardMaterialBindings final {
  public:
    static auto Create(rhi::RHIDevice& device, gpu_runtime::GpuRuntime& gpuRuntime,
                       const shader::PipelineLayoutDescriptor& sceneLayout)
        -> Result<std::unique_ptr<ForwardMaterialBindings>>;

    ~ForwardMaterialBindings();

    ForwardMaterialBindings(const ForwardMaterialBindings&) = delete;
    auto operator=(const ForwardMaterialBindings&) -> ForwardMaterialBindings& = delete;
    ForwardMaterialBindings(ForwardMaterialBindings&&) = delete;
    auto operator=(ForwardMaterialBindings&&) -> ForwardMaterialBindings& = delete;

    [[nodiscard]] auto FrameLayout() const noexcept -> rhi::BindGroupLayoutHandle {
        return frameBindGroupLayout_;
    }
    [[nodiscard]] auto MaterialLayout() const noexcept -> rhi::BindGroupLayoutHandle {
        return materialBindGroupLayout_;
    }
    [[nodiscard]] auto FrameBindGroup() const noexcept -> rhi::BindGroupHandle {
        return frameBindGroup_;
    }

    [[nodiscard]] auto UploadFrameUniforms(const ForwardFrameUniforms& uniforms) -> Result<void>;

  private:
    ForwardMaterialBindings() noexcept = default;
    void Destroy() noexcept;

    rhi::RHIDevice* device_ = nullptr;
    gpu_runtime::GpuRuntime* gpuRuntime_ = nullptr;
    rhi::BindGroupLayoutHandle frameBindGroupLayout_{};
    rhi::BindGroupLayoutHandle materialBindGroupLayout_{};
    rhi::BufferHandle frameUbo_{};
    rhi::BindGroupHandle frameBindGroup_{};
};

} // namespace duct::render_pipeline_forward
