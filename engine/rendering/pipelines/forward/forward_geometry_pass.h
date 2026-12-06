#pragma once

#include "engine/rendering/render_core/material_color_metrics.h"

#include "engine/rendering/pipelines/forward/geometry/forward_lightmap_binding.h"

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/cascaded_shadow_manager.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_diagnostics.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/indexed_object_mask_pass.h"
#include "engine/rendering/pipelines/forward/local_shadow_atlas.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/rendering/scene_renderer/render_item.h"
#include "engine/rendering/scene_renderer/render_reflection_probes.h"
#include "engine/rendering/shader_system/shader_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace duct::render_residency {
class Manager;
class UploadTransaction;
struct MaterialTextureView;
} // namespace duct::render_residency

namespace duct::resource {
class AssetRegistry;
class Registry;
} // namespace duct::resource

namespace duct::rhi {
class CommandList;
class Device;
} // namespace duct::rhi

namespace duct::shader {
class Library;
} // namespace duct::shader

namespace duct::render_pipeline_forward {

struct DrawQueuePipelineState {
    rhi::DepthStencilState depthStencil{};
    rhi::ColorBlendState colorBlend{};
};

[[nodiscard]] auto MakeDrawQueuePipelineState(scene_renderer::RenderQueue queue,
                                              rhi::Format depthFormat)
    -> Result<DrawQueuePipelineState>;

[[nodiscard]] auto SortTransparentRenderItems(std::span<const scene_renderer::RenderItem> items,
                                              const math::float4x4& viewMatrix)
    -> Result<std::vector<std::size_t>>;

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // frame-local draw payload contains aligned math values
#endif
struct DrawCommand {
    rhi::BufferHandle vertexBuffer{};
    rhi::BufferHandle indexBuffer{};
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::int32_t vertexOffset = 0;
    math::float4x4 model = math::float4x4::Identity();
    std::optional<scene::LightmapSurface> lightmap;
    rhi::PipelineHandle pipeline{};
    rhi::PipelineHandle depthNormalPipeline{};
    rhi::PipelineHandle clippedShadowPipeline{};
    std::uint32_t reflectionProbeMask = 0;
    rhi::BindGroupHandle environmentBindGroup{};
    ecs::EntityHandle entity{};
    bool doubleSided = false;
    bool reflected = false;
    gpu_runtime::MaterialRowHandle indexedMaterial{};
    std::array<rhi::TextureHandle, 5> materialImages{};
    bool alphaMasked = false;
    bool useMaterialBias = false;
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

struct GeometryDraws {
    ForwardLightmapBinding lightmap;
    std::vector<DrawCommand> opaque;
    std::vector<DrawCommand> alphaTest;
    std::vector<DrawCommand> transparent;
    std::vector<DrawCommand> shadowCasters;
    std::vector<DrawCommand> oceanContact;
    std::vector<std::size_t> visibleShadowCasterIndices;
    std::array<std::vector<std::size_t>, kShadowCascadeCount> cascadeCasters;
    std::vector<std::vector<std::size_t>> refractedShadowCasters;
    std::vector<std::vector<std::size_t>> localShadowFaceCasters;
    std::vector<bool> clippedShadowCasters;
    std::vector<IndexedGeometryRecord> geometry;
    rhi::BindGroupHandle indexedMaterials{};
    mutable render::MaterialColorCommands opaqueColor;
    mutable render::MaterialColorCommands transparentColor;
    bool pendingUploads = false;
};

[[nodiscard]] auto MaterialSelectorInput(std::uint32_t location) -> rhi::VertexBufferLayoutDesc;
[[nodiscard]] auto BindMaterialSelector(rhi::CommandList& commands, rhi::BufferHandle selector,
                                        const DrawCommand& draw) -> Result<void>;

// Cull extracted bounds before Prepare: only the union of visible casters may touch residency.
// Cascade and refracted-shadow lists index prepared shadowCasters; visibleShadowCasterIndices
// indexes extraction. Every orthographic matrix maps its box to XY [-1,1], Z [0,1].
void CullShadowCasters(GeometryDraws& draws, std::span<const math::AABB> worldBounds,
                       std::span<const CascadeData> cascades,
                       const LocalShadowPlan* local = nullptr,
                       std::span<const math::float4x4> refracted = {});

class GeometryPass final {
  public:
    static auto
    Create(rhi::Device& device, const shader::Package& vertexPackage,
           const shader::Package& fragmentPackage, rhi::BindGroupLayoutHandle frameLayout,
           rhi::BindGroupLayoutHandle wireframeFrameLayout,
           rhi::BindGroupLayoutHandle environmentLayout, rhi::Format colorFormat,
           rhi::Format depthFormat, std::span<const shader::PushConstantRange> pushConstants,
           const shader::Library& shaderLibrary, rhi::BindGroupLayoutHandle indexedLayout,
           rhi::BufferHandle materialSelector, bool localReflections = false,
           bool clustered = false, bool lightmapped = false)
        -> Result<std::unique_ptr<GeometryPass>>;

    ~GeometryPass();

    GeometryPass(const GeometryPass&) = delete;
    auto operator=(const GeometryPass&) -> GeometryPass& = delete;
    GeometryPass(GeometryPass&&) = delete;
    auto operator=(GeometryPass&&) -> GeometryPass& = delete;

    [[nodiscard]] auto PipelineLayout() const noexcept -> rhi::PipelineHandle {
        return pipelineLayout_;
    }
    [[nodiscard]] auto EnsureShadows(rhi::BindGroupLayoutHandle shadowLayout) -> Result<void>;
    [[nodiscard]] auto EnsureShadowDepth() -> Result<void>;
    [[nodiscard]] auto EnsureClippedShadowDepth(rhi::BindGroupLayoutHandle clipPlaneLayout)
        -> Result<void>;
    [[nodiscard]] auto HasShadowPipelines() const noexcept -> bool {
        return shadowedLayout_.IsValid();
    }
    [[nodiscard]] auto ShadowReflection() const noexcept -> const shader::Reflection& {
        return shadowedFragmentPackage_.reflection;
    }
    [[nodiscard]] auto RecordShadow(rhi::CommandList& commandList, const GeometryDraws& draws,
                                    const math::float4x4& shadowMatrix, std::size_t cascade)
        -> Result<void>;
    [[nodiscard]] auto RecordShadowFace(rhi::CommandList& commandList, const GeometryDraws& draws,
                                        const math::float4x4& shadowMatrix,
                                        std::span<const std::size_t> casters,
                                        rhi::BindGroupHandle clipPlane = {}) -> Result<void>;
    [[nodiscard]] auto
    Prepare(GeometryDraws& draws, std::span<const scene_renderer::RenderItem> items,
            const math::float4x4& viewMatrix, resource::AssetRegistry& assets,
            resource::Registry& resources, render_residency::Manager& residency,
            PipelineFrameDiagnostics& diagnostics, render_residency::UploadTransaction* upload,
            std::span<const scene_renderer::RenderItem> shadowCasters = {}, bool shadowed = false,
            render::IndirectLightingView indirectView = render::IndirectLightingView::Normal,
            const scene_renderer::ViewReflectionProbes* reflectionProbes = nullptr,
            bool depthPrepassed = false, bool useMipBias = false, bool volumetric = false,
            bool lit = true, const render_residency::MaterialTextureView* materialView = nullptr,
            bool deferSurfacePipelines = false,
            std::span<const scene_renderer::RenderItem> contactItems = {}) -> Result<void>;

    [[nodiscard]] auto FinalizeSurfacePipelines(GeometryDraws& draws, bool shadowed,
                                                render::IndirectLightingView indirectView,
                                                bool depthPrepassed, bool volumetric)
        -> Result<void>;

    [[nodiscard]] auto RecordDepthNormal(rhi::CommandList& commandList, const GeometryDraws& draws,
                                         rhi::BindGroupHandle frameBindGroup,
                                         const math::float4x4& viewFromWorld, bool shadowed)
        -> Result<void>;
    [[nodiscard]] auto RecordOpaqueAndAlphaTest(rhi::CommandList& commandList,
                                                const GeometryDraws& draws,
                                                rhi::BindGroupHandle frameBindGroup,
                                                rhi::BindGroupHandle environmentBindGroup,
                                                rhi::BindGroupHandle shadowBindGroup = {})
        -> Result<void>;
    auto PrepareWaterTransparent(GeometryDraws& draws, rhi::BindGroupLayoutHandle frame,
                                 bool shadowed, bool froxel) -> Result<void>;
    [[nodiscard]] auto RecordTransparent(rhi::CommandList& commandList, const GeometryDraws& draws,
                                         rhi::BindGroupHandle frameBindGroup,
                                         rhi::BindGroupHandle environmentBindGroup,
                                         rhi::BindGroupHandle shadowBindGroup = {},
                                         bool water = false) -> Result<void>;
    [[nodiscard]] auto RecordWireframe(rhi::CommandList& commandList, const GeometryDraws& draws,
                                       rhi::BindGroupHandle frameBindGroup,
                                       const math::float4& color) -> Result<void>;

  private:
    friend class PipelineInstance;
    [[nodiscard]] auto SelectSurfacePipeline(DrawCommand& draw, scene_renderer::RenderQueue queue,
                                             bool shadowed, bool indirectDebug, bool depthPrepassed,
                                             bool volumetric) -> Result<void>;
    GeometryPass() noexcept = default;
    void Destroy() noexcept;
    [[nodiscard]] auto PrewarmKnownPipelines() -> Result<void>;
    [[nodiscard]] auto GetOrCreatePipeline(
        scene_renderer::RenderQueue queue, bool doubleSided, const math::float4x4& model,
        bool shadowed, bool indirectDebug, bool depthPrepassed, bool volumetric,
        rhi::detail::PipelineCreationMode mode = rhi::detail::PipelineCreationMode::Demand,
        bool water = false) -> Result<rhi::PipelineHandle>;
    [[nodiscard]] auto GetOrCreateDepthNormalPipeline(
        bool masked, bool doubleSided, const math::float4x4& model, bool shadowed,
        rhi::detail::PipelineCreationMode mode = rhi::detail::PipelineCreationMode::Demand)
        -> Result<rhi::PipelineHandle>;
    [[nodiscard]] auto GetOrCreateShadowPipeline(bool masked, bool doubleSided,
                                                 const math::float4x4& model, bool clipped = false)
        -> Result<rhi::PipelineHandle>;

    [[nodiscard]] auto CreateWireframe(const shader::Library& shaderLibrary,
                                       rhi::BindGroupLayoutHandle frameLayout,
                                       const rhi::GraphicsPipelineDesc& opaqueDesc) -> Result<void>;

    struct ColorBindings;
    [[nodiscard]] auto DrawCommands(
        rhi::CommandList& commandList, rhi::PipelineHandle pipelineLayout,
        std::span<const DrawCommand> draws, const ViewShading& shading,
        rhi::BindGroupHandle frameBindGroup, rhi::BindGroupHandle environmentBindGroup,
        rhi::BindGroupHandle shadowBindGroup = {}, const ForwardLightmapBinding* lightmap = nullptr,
        render::MaterialColorCommands* color = nullptr, rhi::BindGroupHandle indexedMaterials = {},
        ColorBindings* cache = nullptr) -> Result<void>;

    struct ColorBindings {
        rhi::PipelineHandle pipeline;
        rhi::BindGroupHandle environment;
        bool materials = false;
    };

    struct DepthNormalPrograms {
        rhi::PipelineHandle layout{};
        std::array<rhi::ShaderHandle, 2> fragments{};
        std::array<rhi::ShaderHandle, 2> vertices{};
        std::array<rhi::PipelineHandle, 8> pipelines{};
    };
    std::array<DepthNormalPrograms, 2> depthNormalPrograms_{};
    const shader::Library* shaderLibrary_ = nullptr;
    rhi::BindGroupLayoutHandle geometryFrameLayout_{};
    rhi::BindGroupLayoutHandle indexedLayout_{};
    rhi::BufferHandle materialSelector_{};
    rhi::BindGroupLayoutHandle shadowBindGroupLayout_{};
    rhi::Device* device_ = nullptr;
    bool clustered_ = false;
    bool lightmapped_ = false;
    shader::Package shadowedVertexPackage_;
    shader::Package shadowedFragmentPackage_;
    shader::Package shadowDepthVertexPackage_;
    std::array<rhi::BindGroupLayoutHandle, 3> baseLayouts_{};
    rhi::ShaderHandle shadowedVertexShader_{};
    rhi::ShaderHandle shadowedFragmentShader_{};
    rhi::ShaderHandle shadowDepthVertexShader_{};
    rhi::ShaderHandle shadowDepthMaskedVertexShader_{};
    rhi::ShaderHandle shadowDepthMaskShader_{};
    std::array<rhi::ShaderHandle, 2> clippedShadowVertices_{};
    std::array<rhi::ShaderHandle, 2> clippedShadowFragments_{};
    rhi::PipelineHandle clippedShadowLayout_{};
    std::array<rhi::PipelineHandle, 8> clippedShadowPipelines_{};
    rhi::PipelineHandle shadowedLayout_{};
    rhi::PipelineHandle shadowDepthLayout_{};
    std::array<rhi::PipelineHandle, 32> shadowedPipelines_{};
    std::array<rhi::PipelineHandle, 8> shadowDepthPipelines_{};
    rhi::ShaderHandle vertexShader_{};
    rhi::ShaderHandle fragmentShader_{};
    rhi::PipelineHandle pipelineLayout_{};
    std::array<rhi::PipelineHandle, 32> pipelines_{};
    std::array<std::array<rhi::PipelineHandle, 4>, 2> froxelPipelines_{};
    std::array<rhi::ShaderHandle, 2> froxelShaders_{};
    struct WaterTransparent {
        rhi::ShaderHandle shader{};
        std::array<rhi::PipelineHandle, 4> pipelines{};
    };
    WaterTransparent waterShaders_[2][2]{};
    rhi::PipelineHandle waterLayouts_[2]{};
    std::array<const char*, 2> mediumBaseVariants_{};
    std::optional<std::array<Result<shader::Package>, 2>> indirectFragmentPackages_;
    std::array<rhi::ShaderHandle, 2> indirectFragmentShaders_{};
    rhi::Format colorFormat_ = rhi::Format::Undefined;
    rhi::Format depthFormat_ = rhi::Format::Undefined;
    rhi::ShaderHandle wireframeVertexShader_{};
    rhi::ShaderHandle wireframeFragmentShader_{};
    rhi::PipelineHandle wireframeLayout_{};
    rhi::PipelineHandle wireframePipeline_{};
};

} // namespace duct::render_pipeline_forward
