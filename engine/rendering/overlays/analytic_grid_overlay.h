#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <memory>

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::shader {
class ShaderLibrary;
} // namespace duct::shader

namespace duct::render_overlays {

inline constexpr const char* kAnalyticGridShaderId = "render_overlay.analytic_grid";
inline constexpr const char* kAnalyticGridShaderVariant = "default";
inline constexpr const char* kAnalyticGridShaderEntryPoint = "main";

struct AnalyticGridOverlayColor {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    float w = 1.0F;
};

[[nodiscard]] constexpr auto ToAnalyticGridOverlayColor(math::float4 color) noexcept
    -> AnalyticGridOverlayColor {
    return AnalyticGridOverlayColor{.x = color.x, .y = color.y, .z = color.z, .w = color.w};
}

struct AnalyticGridOverlayConfig {
    bool visible = true;
    float minorSpacing = 1.0F;
    std::uint32_t majorLineEvery = 10;
    float lineWidthPixels = 1.0F;
    float planeY = 0.0F;
    float halfExtent = 1000.0F;
    float fadeStart = 350.0F;
    AnalyticGridOverlayColor minorColor{0.12F, 0.13F, 0.135F, 0.40F};
    AnalyticGridOverlayColor majorColor{0.16F, 0.17F, 0.175F, 0.55F};
    AnalyticGridOverlayColor axisXColor{0.65F, 0.12F, 0.10F, 0.90F};
    AnalyticGridOverlayColor axisZColor{0.12F, 0.30F, 0.65F, 0.90F};
};

struct AnalyticGridOverlayPassCreateDesc {
    rhi::RHIDevice* device = nullptr;
    const shader::ShaderLibrary* shaderLibrary = nullptr;
};

[[nodiscard]] auto ValidateAnalyticGridOverlayConfig(const AnalyticGridOverlayConfig& config)
    -> Result<void>;

class AnalyticGridOverlayPass final : public render::RenderOverlayPass {
  public:
    [[nodiscard]] static auto Create(const AnalyticGridOverlayPassCreateDesc& desc)
        -> Result<std::shared_ptr<AnalyticGridOverlayPass>>;

    ~AnalyticGridOverlayPass() override;

    AnalyticGridOverlayPass(const AnalyticGridOverlayPass&) = delete;
    auto operator=(const AnalyticGridOverlayPass&) -> AnalyticGridOverlayPass& = delete;

    [[nodiscard]] auto SetConfig(const AnalyticGridOverlayConfig& config) -> Result<void>;
    [[nodiscard]] auto GetConfig() const noexcept -> const AnalyticGridOverlayConfig& {
        return config_;
    }

    void Shutdown() noexcept;

    [[nodiscard]] auto Build(render::RenderOverlayFrameContext& context,
                             render::RenderOverlayPhase phase) -> Result<void> override;

  private:
    AnalyticGridOverlayPass() = default;

    [[nodiscard]] auto Initialize(const AnalyticGridOverlayPassCreateDesc& desc) -> Result<void>;
    [[nodiscard]] auto EnsurePipeline(rhi::Format sceneColorFormat, rhi::Format sceneDepthFormat)
        -> Result<void>;
    void DestroyPipeline() noexcept;
    void DestroyResources() noexcept;

    rhi::RHIDevice* device_ = nullptr;
    rhi::ShaderHandle vertexShader_{};
    rhi::ShaderHandle fragmentShader_{};
    rhi::PipelineHandle pipelineLayout_{};
    rhi::PipelineHandle pipeline_{};
    rhi::Format pipelineSceneColorFormat_ = rhi::Format::Undefined;
    rhi::Format pipelineSceneDepthFormat_ = rhi::Format::Undefined;
    AnalyticGridOverlayConfig config_{};
};

} // namespace duct::render_overlays
