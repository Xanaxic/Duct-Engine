#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_diagnostics.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/scene_renderer/render_item.h"
#include "engine/rendering/shader_system/shader_types.h"
#include "engine/resource/resource_types/material_resource.h"

#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace duct::shader {
class Library;
}
namespace duct::frame_graph {
class Builder;
}

namespace duct::gpu_runtime {
class Runtime;
}

namespace duct::render_residency {
class Manager;
class UploadTransaction;
struct MaterialRecord;
struct MaterialTextureView;
struct TextureRecord;
} // namespace duct::render_residency

namespace duct::resource {
class AssetRegistry;
class MaterialTextureLookup;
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

[[nodiscard]] auto GetStandardPBRWhiteTexture(render_residency::Manager& residency,
                                              render_residency::UploadTransaction* upload)
    -> Result<std::reference_wrapper<const render_residency::TextureRecord>>;

[[nodiscard]] auto CreateStandardPBRFallbackTextures(render_residency::Manager& residency,
                                                     render_residency::UploadTransaction* upload)
    -> Result<MaterialTextureFallbacks>;

struct PreparedItemMaterial {
    const render_residency::MaterialRecord* resident = nullptr;
    std::array<const render_residency::TextureRecord*, 5> streamableTextures{};
    bool hasStreamable = false;
    std::uint8_t fallbackCount = 0;
};

[[nodiscard]] auto PrepareItemMaterial(
    resource::AssetRegistry& assets, resource::Registry& resources,
    resource::MaterialTextureLookup& textureLookup, render_residency::Manager& residency,
    PipelineFrameDiagnostics& diagnostics, const scene_renderer::RenderItem& item,
    const resource::MaterialResource& material, const MaterialTextureFallbacks& fallbacks,
    render_residency::UploadTransaction* upload, bool frozen, bool& reusable)
    -> Result<PreparedItemMaterial>;

void OfferItemMaterialMips(const PreparedItemMaterial& prepared,
                           const scene_renderer::RenderItem& item,
                           const resource::MaterialResource& material,
                           const resource::MeshResource& mesh,
                           const render_residency::MaterialTextureView& view,
                           render_residency::Manager& residency);

struct TransparentWaterInputs {
    rhi::BufferBinding constants;
    rhi::CombinedImageSamplerBinding waves, coverage, interfaceDepth;
};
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
    [[nodiscard]] auto WireframeFrameLayout() const noexcept -> rhi::BindGroupLayoutHandle {
        return wireframeFrameLayout_;
    }
    [[nodiscard]] auto
    BindFrame(const render::OutputId& output, rhi::FrameResourceContext frame,
              const FrameUniforms& uniforms, const IrradianceSetUniforms& irradianceUniforms,
              rhi::CombinedImageSamplerBinding irradiance,
              rhi::CombinedImageSamplerBinding geometry, rhi::CombinedImageSamplerBinding probeData,
              rhi::BufferBinding localLights, rhi::CombinedImageSamplerBinding lightmap,
              bool lightmapped, rhi::BindGroupHandle* auxiliaryFrameGroup,
              rhi::TextureHandle sceneViewNormal, rhi::BindGroupHandle* geometryFrameGroup,
              rhi::TextureHandle gtao, rhi::BufferBinding* mediumUniforms = nullptr,
              rhi::BindGroupHandle* transparentGroup = nullptr,
              const std::array<rhi::CombinedImageSamplerBinding, 2>& aerial = {},
              rhi::BufferBinding* fogIrradianceUniforms = nullptr,
              rhi::BindGroupHandle* baseMediumGroup = nullptr,
              const TransparentWaterInputs* water = nullptr) -> Result<rhi::BindGroupHandle>;
    auto WaterFrameLayout(const shader::Library& shaders, bool clustered, bool lightmapped)
        -> Result<rhi::BindGroupLayoutHandle>;
    [[nodiscard]] auto EnsureClusteredFrameLayout(const shader::PipelineLayoutDescriptor& layout,
                                                  bool lightmapped = false)
        -> Result<rhi::BindGroupLayoutHandle>;
    [[nodiscard]] auto EnsureShadowLayout(const shader::PipelineLayoutDescriptor& layout)
        -> Result<void>;
    [[nodiscard]] auto ShadowLayout() const noexcept -> rhi::BindGroupLayoutHandle {
        return shadowLayout_;
    }
    // An invalid refracted map binds the fallback; ShadowUniforms.underwater.w then stays zero.
    [[nodiscard]] auto UploadShadowUniforms(const render::OutputId& outputId,
                                            rhi::FrameResourceContext frameResource,
                                            const ShadowUniforms& uniforms,
                                            std::span<const rhi::TextureHandle, 4> textures,
                                            rhi::TextureHandle refracted, rhi::TextureHandle atlas,
                                            rhi::BufferHandle metadata)
        -> Result<rhi::BindGroupHandle>;
    struct ShadowFallbacks {
        frame_graph::ResourceHandle depth = frame_graph::kInvalidResourceHandle;
        frame_graph::ResourceHandle metadata = frame_graph::kInvalidResourceHandle;
    };
    [[nodiscard]] auto AppendShadowFallbacks(frame_graph::Builder& graph)
        -> Result<ShadowFallbacks>;
    [[nodiscard]] auto
    AppendShadowMetadata(frame_graph::Builder& graph, const render::OutputId& outputId,
                         rhi::FrameResourceContext frame, const LocalShadowMetadata& metadata)
        -> Result<frame_graph::ResourceHandle>;
    void ConfirmShadowFallbacks() noexcept { shadowFallbacksReady_ = true; }
    [[nodiscard]] bool ShadowFallbacksReady() const noexcept { return shadowFallbacksReady_; }
    [[nodiscard]] auto RetireView(const render::OutputId& outputId, rhi::GpuRetirementToken token)
        -> Result<void>;

  private:
    MaterialBindings() noexcept = default;
    void Destroy() noexcept;

    rhi::Device* device_ = nullptr;
    gpu_runtime::Runtime* gpuRuntime_ = nullptr;
    rhi::BindGroupLayoutHandle frameBindGroupLayout_{};
    rhi::BindGroupLayoutHandle clusteredFrameLayout_{};
    rhi::BindGroupLayoutHandle lightmappedFrameLayout_{};
    std::array<rhi::BindGroupLayoutHandle, 3> waterLayouts_{};
    rhi::BufferHandle emptyLocalLightTable_{};
    rhi::BindGroupLayoutHandle wireframeFrameLayout_{};
    rhi::SamplerHandle atlasSampler_{};
    rhi::SamplerHandle viewNormalSampler_{};
    struct FrameBinding {
        rhi::BufferHandle ubo{};
        rhi::BufferHandle staging{};
        rhi::BindGroupHandle bindGroup{};
    };
    struct SceneFrameBinding {
        rhi::BufferHandle frameUbo{}, irradianceUbo{};
        rhi::BindGroupHandle bindGroup{}, clusteredBindGroup{}, lightmappedBindGroup{},
            wireframeBindGroup{};
        std::array<rhi::BindGroupHandle, 3> transparentGroups{}, waterGroups{};
        struct FroxelBindings {
            std::array<rhi::CombinedImageSamplerBinding, 6> images;
            rhi::BufferBinding lightTable;
        };
        std::array<std::optional<FroxelBindings>, 3> froxelBindings;
    };
    std::unordered_map<std::string, std::vector<SceneFrameBinding>> frameBindings_;
    rhi::BindGroupLayoutHandle shadowLayout_{};
    rhi::TextureHandle shadowFallbackDepth_{};
    rhi::BufferHandle shadowFallbackMetadata_{};
    rhi::BufferHandle shadowFallbackStaging_{};
    bool shadowFallbacksReady_ = false;
    std::unordered_map<std::string, std::vector<FrameBinding>> shadowBindings_;
};

} // namespace duct::render_pipeline_forward
