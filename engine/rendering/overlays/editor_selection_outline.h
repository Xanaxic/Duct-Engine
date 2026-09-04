#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::shader {
class ShaderLibrary;
} // namespace duct::shader

namespace duct::render_overlays {

inline constexpr const char* kEditorSelectionMaskShaderId = "render_overlay.editor_selection_mask";
inline constexpr const char* kEditorSelectionOutlineShaderId =
    "render_overlay.editor_selection_outline";
inline constexpr const char* kEditorSelectionShaderVariant = "default";
inline constexpr const char* kEditorSelectionShaderEntryPoint = "main";

struct EditorSelectionOutlineConfig {
    math::float4 visibleColor{0.96F, 0.50F, 0.13F, 1.0F};
    math::float4 occludedColor{0.35F, 0.18F, 0.05F, 0.42F};
    float thicknessPixels = 2.0F;
    float depthBias = 0.0005F;
};

struct EditorSelectionOutlineFrameDiagnostics {
    std::size_t requestedEntityCount = 0;
    std::size_t availableDrawCount = 0;
    std::size_t selectedOpaqueDrawCount = 0;
};

[[nodiscard]] auto ValidateEditorSelectionOutlineConfig(const EditorSelectionOutlineConfig& config)
    -> Result<void>;

[[nodiscard]] auto
SelectEditorSelectionOverlayDraws(std::span<const render::RenderOverlayMeshDraw> availableDraws,
                                  std::span<const core::SceneEntityId> selectedEntities)
    -> Result<std::vector<render::RenderOverlayMeshDraw>>;

struct EditorSelectionOutlinePassCreateDesc {
    rhi::RHIDevice* device = nullptr;
    const shader::ShaderLibrary* shaderLibrary = nullptr;
};

class EditorSelectionOutlinePass final : public render::RenderOverlayPass {
  public:
    [[nodiscard]] static auto Create(const EditorSelectionOutlinePassCreateDesc& desc)
        -> Result<std::shared_ptr<EditorSelectionOutlinePass>>;

    ~EditorSelectionOutlinePass() override;

    EditorSelectionOutlinePass(const EditorSelectionOutlinePass&) = delete;
    auto operator=(const EditorSelectionOutlinePass&) -> EditorSelectionOutlinePass& = delete;

    [[nodiscard]] auto SetConfig(const EditorSelectionOutlineConfig& config) -> Result<void>;
    [[nodiscard]] auto
    SetFrameSelection(std::span<const render::RenderOverlayMeshDraw> availableDraws,
                      std::span<const core::SceneEntityId> selectedEntities) -> Result<void>;
    void ClearFrameSelection() noexcept;
    [[nodiscard]] auto FrameDraws() const noexcept
        -> std::span<const render::RenderOverlayMeshDraw>;
    [[nodiscard]] auto FrameDiagnostics() const noexcept
        -> const EditorSelectionOutlineFrameDiagnostics&;

    void Shutdown() noexcept;

    [[nodiscard]] auto Build(render::RenderOverlayFrameContext& context,
                             render::RenderOverlayPhase phase) -> Result<void> override;

  private:
    EditorSelectionOutlinePass() = default;

    [[nodiscard]] auto Initialize(const EditorSelectionOutlinePassCreateDesc& desc) -> Result<void>;
    [[nodiscard]] auto EnsureMaskPipeline(rhi::Format selectionDepthFormat,
                                          rhi::Format selectionClassFormat) -> Result<void>;
    [[nodiscard]] auto EnsureOutlinePipeline(rhi::Format viewportColorFormat) -> Result<void>;
    [[nodiscard]] auto EnsureFrameBindGroups(std::uint32_t framesInFlight) -> Result<void>;
    [[nodiscard]] auto BuildSelectionMask(render::RenderOverlayFrameContext& context)
        -> Result<void>;
    [[nodiscard]] auto BuildOutlineComposite(render::RenderOverlayFrameContext& context)
        -> Result<void>;
    void DestroyPipelines() noexcept;
    void DestroyResources() noexcept;

    rhi::RHIDevice* device_ = nullptr;
    rhi::ShaderHandle maskVertexShader_{};
    rhi::ShaderHandle maskFragmentShader_{};
    rhi::ShaderHandle outlineVertexShader_{};
    rhi::ShaderHandle outlineFragmentShader_{};
    rhi::BindGroupLayoutHandle outlineBindGroupLayout_{};
    rhi::PipelineHandle maskPipelineLayout_{};
    rhi::PipelineHandle outlinePipelineLayout_{};
    rhi::PipelineHandle maskPipeline_{};
    rhi::PipelineHandle outlinePipeline_{};
    rhi::SamplerHandle sampler_{};
    std::vector<rhi::BindGroupHandle> frameBindGroups_;
    rhi::Format pipelineSelectionDepthFormat_ = rhi::Format::Undefined;
    rhi::Format pipelineSelectionClassFormat_ = rhi::Format::Undefined;
    rhi::Format pipelineViewportColorFormat_ = rhi::Format::Undefined;
    frame_graph::ResourceHandle selectionDepthResource_ = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle selectionClassResource_ = frame_graph::kInvalidResourceHandle;
    EditorSelectionOutlineConfig config_{};
    std::vector<render::RenderOverlayMeshDraw> frameDraws_;
    EditorSelectionOutlineFrameDiagnostics frameDiagnostics_{};
};

} // namespace duct::render_overlays
