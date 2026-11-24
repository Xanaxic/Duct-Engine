#pragma once

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_output_surface.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace duct::gpu_runtime {
class Runtime;
}
namespace duct::shader {
class Library;
}

namespace duct::postprocess {

struct BloomSettings {
    bool enabled = false;
    float intensity = 0.08F;
    float threshold = 1.0F;
    float softKnee = 0.5F;
    float filterRadius = 1.0F;
};

inline constexpr std::uint32_t kBloomMaxMips = 6;

struct BloomPyramid {
    std::array<render::Extent2D, kBloomMaxMips> extents{};
    std::uint32_t count = 0;
};

[[nodiscard]] auto PlanBloomPyramid(render::Extent2D extent, const BloomSettings& settings)
    -> Result<BloomPyramid>;

struct BloomOutput {
    frame_graph::ResourceHandle texture = frame_graph::kInvalidResourceHandle;
    float scale = 0.0F;
};

struct BloomFrameSlot {
    struct Binding {
        rhi::BindGroupHandle group{};
        rhi::TextureHandle source{}, output{}, fine{};
        rhi::BufferHandle exposure{};
    };
    struct Dispatch {
        std::uint32_t program = 0, binding = 0;
        frame_graph::ResourceHandle source{}, output{}, fine{};
    };

    // Separate prefilter bindings allow Manual/Auto toggles without replacing a descriptor.
    std::array<Binding, kBloomMaxMips * 2> bindings{};
    std::array<Dispatch, kBloomMaxMips * 2 - 1> dispatches{};
    std::uint32_t dispatchCount = 0;
};

class BloomPass {
  public:
    [[nodiscard]] auto Prepare(gpu_runtime::Runtime& gpu, const shader::Library& shaders)
        -> Result<void>;
    [[nodiscard]] auto Append(frame_graph::Builder& graph, std::string_view outputId,
                              frame_graph::ResourceHandle sceneColor, render::Extent2D extent,
                              frame_graph::ResourceHandle exposureBuffer, float exposure,
                              const BloomSettings& settings, const BloomPyramid& pyramid,
                              BloomFrameSlot& slot) const -> Result<BloomOutput>;
    [[nodiscard]] auto Bind(gpu_runtime::Runtime& gpu, const frame_graph::Physicalization& physical,
                            BloomFrameSlot& slot, rhi::BufferHandle exposure) const -> Result<void>;
    [[nodiscard]] auto Retire(gpu_runtime::Runtime& gpu, BloomFrameSlot& slot,
                              rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token)
        -> Result<void>;

  private:
    struct Program {
        rhi::BindGroupLayoutHandle groupLayout{};
        rhi::PipelineHandle layout{}, pipeline{};
        rhi::ShaderHandle shader{};
    };
    std::array<Program, 4> programs_{};
    rhi::SamplerHandle sampler_{};
};

} // namespace duct::postprocess
