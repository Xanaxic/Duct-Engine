#pragma once

#include "engine/core/math/geometry.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace duct::rhi {
class Device;
}
namespace duct::shader {
class Library;
}

namespace duct::render_overlays {

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // math::float4 gives outline data 16-byte alignment.
#endif
struct WorldLineBox {
    math::float4 visibleColor;
    math::float4 occludedColor;
    math::AABB bounds;
    float lineWidthPixels = 1.0F;
};

struct WorldLineSegment {
    math::float4 visibleColor;
    math::float4 occludedColor;
    math::float3 start;
    math::float3 end;
    float lineWidthPixels = 1.0F;
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

struct WorldLineViewConfig {
    render::OutputId outputId;
    std::vector<WorldLineBox> boxes;
    std::vector<WorldLineSegment> segments;
};

// Display-referred world lines with distinct visible/occluded colors and read-only scene depth.
// A box contributes twelve segments using the same shader and depth passes.
// SetConfigs replaces the entire per-output set; omitted outputs draw nothing.
class WorldLinePass final : public render::OverlayPass {
  public:
    [[nodiscard]] static auto Create(rhi::Device& device, const shader::Library& shaders)
        -> Result<std::shared_ptr<WorldLinePass>>;
    ~WorldLinePass() override;
    WorldLinePass(const WorldLinePass&) = delete;
    auto operator=(const WorldLinePass&) -> WorldLinePass& = delete;

    [[nodiscard]] auto SetConfigs(std::span<const WorldLineViewConfig> configs) -> Result<void>;
    [[nodiscard]] auto Build(render::OverlayFrameContext& context, render::OverlayPhase phase)
        -> Result<void> override;
    void Shutdown() noexcept;

  private:
    WorldLinePass() = default;
    [[nodiscard]] auto Initialize(rhi::Device& device, const shader::Library& shaders)
        -> Result<void>;
    [[nodiscard]] auto EnsurePipeline(rhi::Format color, rhi::Format depth) -> Result<void>;
    void DestroyPipelines() noexcept;

    rhi::Device* device_ = nullptr;
    rhi::ShaderHandle vertexShader_{};
    rhi::ShaderHandle fragmentShader_{};
    rhi::PipelineHandle pipelineLayout_{};
    rhi::PipelineHandle visiblePipeline_{};
    rhi::PipelineHandle occludedPipeline_{};
    rhi::Format colorFormat_ = rhi::Format::Undefined;
    rhi::Format depthFormat_ = rhi::Format::Undefined;
    std::unordered_map<std::string, WorldLineViewConfig> configs_;
};

} // namespace duct::render_overlays
