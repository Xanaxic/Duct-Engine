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
class UploadTransaction;
struct MaterialResidencyRecord;
struct TextureResidencyRecord;
} // namespace duct::render_residency

namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::rhi {
class Device;
}

namespace duct::render_pipeline_forward {

struct MaterialTextureFallbacks {
    std::reference_wrapper<const render_residency::TextureResidencyRecord> albedo;
    std::reference_wrapper<const render_residency::TextureResidencyRecord> normal;
    std::reference_wrapper<const render_residency::TextureResidencyRecord> metallicRoughness;
    std::reference_wrapper<const render_residency::TextureResidencyRecord> emissive;
};

[[nodiscard]] auto
CreateStandardPBRFallbackTextures(render_residency::RenderResidencyManager& residency,
                                  render_residency::UploadTransaction* upload)
    -> Result<MaterialTextureFallbacks>;

[[nodiscard]] auto ResolveItemMaterial(resource::AssetRegistry& assets,
                                       resource::ResourceRegistry& resources,
                                       render_residency::RenderResidencyManager& residency,
                                       ForwardPipelineFrameDiagnostics& diagnostics,
                                       const scene_renderer::RenderItem& item,
                                       const MaterialTextureFallbacks& fallbacks,
                                       render_residency::UploadTransaction* upload)
    -> Result<const render_residency::MaterialResidencyRecord*>;

class MaterialBindings final {
  public:
    static auto Create(rhi::Device& device, gpu_runtime::GpuRuntime& gpuRuntime,
                       const shader::PipelineLayoutDescriptor& sceneLayout)
        -> Result<std::unique_ptr<MaterialBindings>>;

    ~MaterialBindings();

    MaterialBindings(const MaterialBindings&) = delete;
    auto operator=(const MaterialBindings&) -> MaterialBindings& = delete;
    MaterialBindings(MaterialBindings&&) = delete;
    auto operator=(MaterialBindings&&) -> MaterialBindings& = delete;

    [[nodiscard]] auto FrameLayout() const noexcept -> rhi::BindGroupLayoutHandle {
        return frameBindGroupLayout_;
    }
    [[nodiscard]] auto MaterialLayout() const noexcept -> rhi::BindGroupLayoutHandle {
        return materialBindGroupLayout_;
    }
    [[nodiscard]] auto FrameBindGroup() const noexcept -> rhi::BindGroupHandle {
        return frameBindGroup_;
    }

    [[nodiscard]] auto UploadFrameUniforms(const FrameUniforms& uniforms) -> Result<void>;

  private:
    MaterialBindings() noexcept = default;
    void Destroy() noexcept;

    rhi::Device* device_ = nullptr;
    gpu_runtime::GpuRuntime* gpuRuntime_ = nullptr;
    rhi::BindGroupLayoutHandle frameBindGroupLayout_{};
    rhi::BindGroupLayoutHandle materialBindGroupLayout_{};
    rhi::BufferHandle frameUbo_{};
    rhi::BindGroupHandle frameBindGroup_{};
};

} // namespace duct::render_pipeline_forward
