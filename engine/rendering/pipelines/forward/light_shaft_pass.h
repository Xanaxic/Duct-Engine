#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec2.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_output_surface.h"

#include <array>
#include <optional>
#include <span>
#include <string_view>

namespace duct::gpu_runtime {
class Runtime;
}
namespace duct::shader {
class Library;
}

namespace duct::render_pipeline_forward {

struct LightShaftSun {
    math::float2 uv;
    float fade;
};

[[nodiscard]] auto ProjectLightShaftSun(const math::float4x4& renderProjection,
                                        math::float3 viewDirection) noexcept
    -> std::optional<LightShaftSun>;

// base scale, initial scale, geometric weight decay, normalized initial weight.
using LightShaftRadialKernel = std::array<float, 4>;
[[nodiscard]] auto LightShaftRadialKernels() noexcept -> std::array<LightShaftRadialKernel, 2>;

using LightShaftGroups = std::array<rhi::BindGroupHandle, 8>;

struct LightShaftFrame {
    frame_graph::ResourceHandle input = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle depth = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle normal = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle mask = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle radialFine = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle radial = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle output = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle coverage = frame_graph::kInvalidResourceHandle;
    LightShaftGroups groups{};

    [[nodiscard]] bool IsActive() const noexcept {
        return output != frame_graph::kInvalidResourceHandle;
    }
};

class LightShaftPass final {
  public:
    [[nodiscard]] bool IsPrepared() const noexcept { return sampler_.IsValid(); }
    [[nodiscard]] auto Ensure(gpu_runtime::Runtime& gpu, const shader::Library& library,
                              bool waterline = false) -> Result<void>;
    [[nodiscard]] auto Append(frame_graph::Builder& graph, LightShaftFrame& frame,
                              const math::float4x4& projection, render::Extent2D extent,
                              const LightShaftSun& sun, math::float3 viewDirection,
                              math::float3 irradiance, float intensity, std::string_view outputId,
                              std::optional<rhi::TextureOptimizedClearValue> outputClear = {}) const
        -> Result<void>;
    [[nodiscard]] auto BindFrame(gpu_runtime::Runtime& gpu,
                                 const frame_graph::Physicalization& physicalization,
                                 LightShaftFrame& frame, LightShaftGroups& groups) const
        -> Result<void>;
    [[nodiscard]] static auto Retire(gpu_runtime::Runtime& gpu, std::span<LightShaftGroups> slots,
                                     rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token)
        -> Result<void>;

  private:
    struct Program {
        rhi::ShaderHandle shader{};
        rhi::BindGroupLayoutHandle groupLayout{};
        rhi::PipelineHandle layout{};
        rhi::PipelineHandle pipeline{};
    };

    std::array<Program, 6> programs_{};
    rhi::SamplerHandle sampler_{};
};

} // namespace duct::render_pipeline_forward
