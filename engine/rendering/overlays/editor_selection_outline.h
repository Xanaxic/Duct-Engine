#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::shader {
class ShaderLibrary;
} // namespace duct::shader

namespace duct::render_overlays {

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
    bool consumedObjectMask = false;
};

[[nodiscard]] auto ValidateEditorSelectionOutlineConfig(const EditorSelectionOutlineConfig& config)
    -> Result<void>;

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
    [[nodiscard]] auto FrameDiagnostics() const noexcept
        -> const EditorSelectionOutlineFrameDiagnostics&;

    void Shutdown() noexcept;

    [[nodiscard]] auto Build(render::RenderOverlayFrameContext& context,
                             render::RenderOverlayPhase phase) -> Result<void> override;

  private:
    EditorSelectionOutlinePass() = default;

    [[nodiscard]] auto Initialize(const EditorSelectionOutlinePassCreateDesc& desc) -> Result<void>;
    [[nodiscard]] auto EnsureOutlinePipeline(rhi::Format viewportColorFormat) -> Result<void>;
    [[nodiscard]] auto EnsureFrameBindGroups(std::uint32_t framesInFlight) -> Result<void>;
    [[nodiscard]] auto BuildOutlineComposite(render::RenderOverlayFrameContext& context)
        -> Result<void>;
    void DestroyPipelines() noexcept;
    void DestroyResources() noexcept;

    rhi::RHIDevice* device_ = nullptr;
    rhi::ShaderHandle outlineVertexShader_{};
    rhi::ShaderHandle outlineFragmentShader_{};
    rhi::BindGroupLayoutHandle outlineBindGroupLayout_{};
    rhi::PipelineHandle outlinePipelineLayout_{};
    rhi::PipelineHandle outlinePipeline_{};
    rhi::SamplerHandle sampler_{};
    std::vector<rhi::BindGroupHandle> frameBindGroups_;
    rhi::Format pipelineViewportColorFormat_ = rhi::Format::Undefined;
    EditorSelectionOutlineConfig config_{};
    EditorSelectionOutlineFrameDiagnostics frameDiagnostics_{};
};

} // namespace duct::render_overlays
