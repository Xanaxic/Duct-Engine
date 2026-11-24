#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include "engine/scene/components/environment.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace duct::gpu_runtime {
class Runtime;
}

namespace duct::shader {
class Library;
}

namespace duct::render_pipeline_forward {

struct GtaoParameters {
    std::array<std::uint32_t, 4> extent;
    std::array<float, 4> depthRadiusIntensity;
    std::array<float, 4> inverseProjectionXY;
    std::array<std::uint32_t, 4> projection;
};
static_assert(sizeof(GtaoParameters) == 64);
static_assert(offsetof(GtaoParameters, extent) == 0);
static_assert(offsetof(GtaoParameters, depthRadiusIntensity) == 16);
static_assert(offsetof(GtaoParameters, inverseProjectionXY) == 32);
static_assert(offsetof(GtaoParameters, projection) == 48);

[[nodiscard]] auto BuildGtaoParameters(const math::float4x4& projection, render::Extent2D extent,
                                       const scene::AmbientOcclusionSettings& ao,
                                       std::string_view outputId,
                                       std::uint32_t temporalFrameIndex = 0)
    -> Result<GtaoParameters>;

using GtaoBindGroups = std::array<rhi::BindGroupHandle, 3>;

struct GtaoFrame {
    frame_graph::ResourceHandle depth = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle normal = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle workingDepth = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle term = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle edges = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle output = frame_graph::kInvalidResourceHandle;
    GtaoBindGroups activeGroups{};

    [[nodiscard]] bool IsActive() const noexcept {
        return output != frame_graph::kInvalidResourceHandle;
    }
};

class GtaoPass final {
  public:
    [[nodiscard]] bool IsPrepared() const noexcept { return sampler_.IsValid(); }
    [[nodiscard]] auto Ensure(gpu_runtime::Runtime& gpu, const shader::Library& library)
        -> Result<void>;
    [[nodiscard]] auto Append(frame_graph::Builder& graph, const GtaoParameters& parameters,
                              frame_graph::ResourceHandle depth, frame_graph::ResourceHandle normal,
                              std::string_view outputId, GtaoFrame& frame) const -> Result<void>;
    [[nodiscard]] auto BindFrame(gpu_runtime::Runtime& gpu,
                                 const frame_graph::Physicalization& physicalization,
                                 GtaoFrame& frame, GtaoBindGroups& groups) const
        -> Result<rhi::TextureHandle>;
    [[nodiscard]] static auto Retire(gpu_runtime::Runtime& gpu, std::span<GtaoBindGroups> slots,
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
    std::array<Program, 3> programs_{};
    rhi::SamplerHandle sampler_{};
};

} // namespace duct::render_pipeline_forward
