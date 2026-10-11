#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>

namespace duct::rhi {
class Device;
} // namespace duct::rhi

namespace duct::shader {
class Library;
} // namespace duct::shader

namespace duct::render_overlays {

inline constexpr const char* kAnalyticGridShaderId = "render_overlay.analytic_grid";
inline constexpr const char* kAnalyticGridShaderVariant = "default";
inline constexpr const char* kAnalyticGridShaderEntryPoint = "main";

struct AnalyticGridColor {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    float w = 1.0F;
};

[[nodiscard]] constexpr auto ToAnalyticGridColor(math::float4 color) noexcept -> AnalyticGridColor {
    return AnalyticGridColor{.x = color.x, .y = color.y, .z = color.z, .w = color.w};
}

enum class GridPlane : std::uint8_t { XZ, XY, ZY };

struct AnalyticGridConfig {
    bool visible = true;
    float minorSpacing = 1.0F;
    std::uint32_t majorLineEvery = 10;
    float lineWidthPixels = 1.0F;
    GridPlane plane = GridPlane::XZ;
    float planeOffset = 0.0F;
    float halfExtent = 1000.0F;
    float fadeStart = 350.0F;
    AnalyticGridColor minorColor{0.12F, 0.13F, 0.135F, 0.40F};
    AnalyticGridColor majorColor{0.16F, 0.17F, 0.175F, 0.55F};
    AnalyticGridColor axisUColor{0.65F, 0.12F, 0.10F, 0.90F};
    AnalyticGridColor axisVColor{0.12F, 0.30F, 0.65F, 0.90F};
};

struct AnalyticGridViewConfig {
    render::OutputId outputId;
    AnalyticGridConfig config;
};

struct AnalyticGridPassCreateDesc {
    rhi::Device* device = nullptr;
    const shader::Library* shaderLibrary = nullptr;
};

[[nodiscard]] auto ValidateAnalyticGridConfig(const AnalyticGridConfig& config) -> Result<void>;

class AnalyticGridPass final : public render::OverlayPass {
  public:
    [[nodiscard]] static auto Create(const AnalyticGridPassCreateDesc& desc)
        -> Result<std::shared_ptr<AnalyticGridPass>>;

    ~AnalyticGridPass() override;

    AnalyticGridPass(const AnalyticGridPass&) = delete;
    auto operator=(const AnalyticGridPass&) -> AnalyticGridPass& = delete;

    [[nodiscard]] auto SetConfigs(std::span<const AnalyticGridViewConfig> configs) -> Result<void>;

    void Shutdown() noexcept;

    [[nodiscard]] auto Build(render::OverlayFrameContext& context, render::OverlayPhase phase)
        -> Result<void> override;

  private:
    AnalyticGridPass() = default;

    [[nodiscard]] auto Initialize(const AnalyticGridPassCreateDesc& desc) -> Result<void>;
    [[nodiscard]] auto EnsurePipeline(rhi::Format sceneColorFormat, rhi::Format sceneDepthFormat)
        -> Result<void>;
    void DestroyPipeline() noexcept;
    void DestroyResources() noexcept;

    rhi::Device* device_ = nullptr;
    rhi::ShaderHandle vertexShader_{};
    rhi::ShaderHandle fragmentShader_{};
    rhi::PipelineHandle pipelineLayout_{};
    rhi::PipelineHandle pipeline_{};
    rhi::Format pipelineSceneColorFormat_ = rhi::Format::Undefined;
    rhi::Format pipelineSceneDepthFormat_ = rhi::Format::Undefined;
    std::unordered_map<std::string, AnalyticGridConfig> configs_;
};

} // namespace duct::render_overlays
