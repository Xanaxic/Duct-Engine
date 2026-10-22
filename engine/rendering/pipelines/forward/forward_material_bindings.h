#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_diagnostics.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/scene_renderer/render_item.h"
#include "engine/rendering/shader_system/shader_types.h"
#include "engine/resource/resource_types/material_resource.h"

#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

namespace duct::gpu_runtime {
class Runtime;
}

namespace duct::render_residency {
class Manager;
class UploadTransaction;
struct MaterialRecord;
struct TextureRecord;
struct IrradianceVolumeRecord;
} // namespace duct::render_residency

namespace duct::resource {
class AssetRegistry;
class Registry;
} // namespace duct::resource

namespace duct::rhi {
class Device;
}

namespace duct::render_pipeline_forward {

struct MaterialTextureFallbacks {
    std::reference_wrapper<const render_residency::TextureRecord> albedo;
    std::reference_wrapper<const render_residency::TextureRecord> normal;
    std::reference_wrapper<const render_residency::TextureRecord> metallicRoughness;
    std::reference_wrapper<const render_residency::TextureRecord> emissive;
};

[[nodiscard]] auto CreateStandardPBRFallbackTextures(render_residency::Manager& residency,
                                                     render_residency::UploadTransaction* upload)
    -> Result<MaterialTextureFallbacks>;

[[nodiscard]] auto ResolveItemMaterial(
    resource::AssetRegistry& assets, resource::Registry& resources,
    render_residency::Manager& residency, PipelineFrameDiagnostics& diagnostics,
    const scene_renderer::RenderItem& item, const MaterialTextureFallbacks& fallbacks,
    render_residency::UploadTransaction* upload) -> Result<const render_residency::MaterialRecord*>;

class MaterialBindings final {
  public:
    static auto Create(rhi::Device& device, gpu_runtime::Runtime& gpuRuntime,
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
    [[nodiscard]] auto FrameBindGroup(const render::OutputId& outputId) const noexcept
        -> rhi::BindGroupHandle;
    [[nodiscard]] auto UploadFrameUniforms(const render::OutputId& outputId,
                                           const FrameUniforms& uniforms) -> Result<void>;
    [[nodiscard]] auto EnsureIrradianceLayout(const shader::PipelineLayoutDescriptor& layout)
        -> Result<void>;
    [[nodiscard]] auto IrradianceLayout() const noexcept -> rhi::BindGroupLayoutHandle {
        return irradianceLayout_;
    }
    [[nodiscard]] auto BindIrradianceVolume(const render::OutputId& output,
                                            rhi::FrameResourceContext frame,
                                            const IrradianceVolumeUniforms& uniforms,
                                            const render_residency::IrradianceVolumeRecord& volume)
        -> Result<rhi::BindGroupHandle>;
    [[nodiscard]] auto EnsureShadowLayout(const shader::PipelineLayoutDescriptor& layout)
        -> Result<void>;
    [[nodiscard]] auto ShadowLayout() const noexcept -> rhi::BindGroupLayoutHandle {
        return shadowLayout_;
    }
    [[nodiscard]] auto UploadShadowUniforms(const render::OutputId& outputId,
                                            rhi::FrameResourceContext frameResource,
                                            const ShadowUniforms& uniforms,
                                            std::span<const rhi::TextureHandle, 4> textures)
        -> Result<rhi::BindGroupHandle>;
    [[nodiscard]] auto RetireView(const render::OutputId& outputId, rhi::GpuRetirementToken token)
        -> Result<void>;

  private:
    MaterialBindings() noexcept = default;
    void Destroy() noexcept;

    rhi::Device* device_ = nullptr;
    gpu_runtime::Runtime* gpuRuntime_ = nullptr;
    rhi::BindGroupLayoutHandle frameBindGroupLayout_{};
    rhi::BindGroupLayoutHandle materialBindGroupLayout_{};
    struct FrameBinding {
        rhi::BufferHandle ubo{};
        rhi::BindGroupHandle bindGroup{};
    };
    std::unordered_map<std::string, FrameBinding> frameBindings_;
    rhi::BindGroupLayoutHandle irradianceLayout_{};
    std::unordered_map<std::string, std::vector<FrameBinding>> irradianceBindings_;
    rhi::BindGroupLayoutHandle shadowLayout_{};
    rhi::SamplerHandle shadowSampler_{};
    std::unordered_map<std::string, std::vector<FrameBinding>> shadowBindings_;
};

} // namespace duct::render_pipeline_forward
