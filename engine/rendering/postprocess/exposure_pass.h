#pragma once

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_output_surface.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace duct::shader {
class Library;
}
namespace duct::gpu_runtime {
class Runtime;
}

namespace duct::postprocess {

inline constexpr std::uint32_t kExposureBufferBytes = 1027U * sizeof(std::uint32_t);
inline constexpr auto kExposureBufferUsage =
    rhi::BufferUsage::Storage | rhi::BufferUsage::TransferSrc;

struct ExposureReduction {
    float minEV, maxEV, compensationEV, dt, speedUp, speedDown;
    std::uint32_t lowBP, highBP;
};
static_assert(sizeof(ExposureReduction) == 32);

struct ExposureHistogramInput {
    rhi::BindGroupHandle group{};
    rhi::TextureHandle sceneColor{};
};

class ExposurePasses {
  public:
    [[nodiscard]] auto Prepare(gpu_runtime::Runtime& gpu, const shader::Library& shaders)
        -> Result<void>;
    [[nodiscard]] auto Allocate(gpu_runtime::Runtime& gpu, bool histogram)
        -> Result<rhi::BindGroupHandle>;
    [[nodiscard]] auto Bind(gpu_runtime::Runtime& gpu, rhi::BindGroupHandle group,
                            rhi::BufferHandle buffer, rhi::TextureHandle sceneColor = {})
        -> Result<void>;
    [[nodiscard]] auto Append(frame_graph::Builder& graph, std::string_view output,
                              frame_graph::ResourceHandle sceneColor,
                              frame_graph::ResourceHandle exposure, render::Extent2D extent,
                              rhi::BindGroupHandle storage, rhi::BindGroupHandle histogram,
                              bool initialized, bool resetHistory, ExposureReduction reduction)
        -> Result<void>;
    [[nodiscard]] auto AppendReduce(frame_graph::Builder& graph, std::string_view output,
                                    frame_graph::ResourceHandle buffer, rhi::BindGroupHandle group,
                                    ExposureReduction reduction) -> Result<void>;
    [[nodiscard]] auto Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto IsPrepared() const noexcept -> bool;

  private:
    struct Compute {
        rhi::ShaderHandle shader{};
        rhi::PipelineHandle layout{};
        rhi::PipelineHandle pipeline{};
    };
    std::array<Compute, 3> passes_{};
    rhi::BindGroupLayoutHandle storageLayout_{};
    rhi::BindGroupLayoutHandle histogramLayout_{};
    rhi::SamplerHandle sampler_{};
};

} // namespace duct::postprocess
