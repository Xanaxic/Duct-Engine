#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_output_surface.h"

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

struct ContactShadowFrame {
    frame_graph::ResourceHandle depth = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle normal = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle ao = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle output = frame_graph::kInvalidResourceHandle;
    rhi::BindGroupHandle activeGroup{};

    [[nodiscard]] bool IsActive() const noexcept {
        return output != frame_graph::kInvalidResourceHandle;
    }
};

class ContactShadowPass final {
  public:
    [[nodiscard]] bool IsPrepared() const noexcept { return pipeline_.IsValid(); }
    [[nodiscard]] auto Ensure(gpu_runtime::Runtime& gpu, const shader::Library& library)
        -> Result<void>;
    [[nodiscard]] auto Append(frame_graph::Builder& graph, ContactShadowFrame& frame,
                              const math::float4x4& projection, render::Extent2D extent,
                              math::float3 viewLight, float length, float fadeDistance,
                              std::uint32_t phase, std::string_view outputId) const -> Result<void>;
    [[nodiscard]] auto BindFrame(gpu_runtime::Runtime& gpu,
                                 const frame_graph::Physicalization& physicalization,
                                 ContactShadowFrame& frame, rhi::BindGroupHandle& slot) const
        -> Result<void>;
    [[nodiscard]] static auto Retire(gpu_runtime::Runtime& gpu,
                                     std::span<rhi::BindGroupHandle> slots,
                                     rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token)
        -> Result<void>;

  private:
    rhi::ShaderHandle shader_{};
    rhi::BindGroupLayoutHandle groupLayout_{};
    rhi::PipelineHandle layout_{};
    rhi::PipelineHandle pipeline_{};
    rhi::SamplerHandle sampler_{};
};

} // namespace duct::render_pipeline_forward
