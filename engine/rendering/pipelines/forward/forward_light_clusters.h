#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_lighting.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace duct::gpu_runtime {
class Runtime;
}

namespace duct::shader {
class Library;
}

namespace duct::render_pipeline_forward {

inline constexpr std::uint32_t kLightTilePixels = 32;
inline constexpr std::uint32_t kLightDepthSlices = 24;

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // Aligned matrices in the compute uniform block.
#endif
struct alignas(16) LightClusterUniforms {
    math::float4x4 inverseProjection;
    math::float4x4 view;
    std::array<std::uint32_t, 4> grid{};
    std::array<std::uint32_t, 4> extent{};
    math::float4 depth{};
};
struct LightClusterInput {
    LightClusterUniforms uniforms;
    std::vector<std::array<std::uint32_t, 16>> prefix;
    std::vector<std::size_t> sourceLightIndices;
    std::uint64_t byteSize = 0;
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
static_assert(sizeof(LightClusterUniforms) == 176);

[[nodiscard]] auto BuildLightClusterInput(std::span<const scene_renderer::RenderLocalLight> lights,
                                          const scene_renderer::RenderViewData& camera,
                                          render::Extent2D extent) -> Result<LightClusterInput>;

struct LightClusterSlot {
    rhi::BufferHandle staging;
    rhi::BufferHandle storage;
    rhi::BufferHandle uniforms;
    rhi::BindGroupHandle computeBindings;
    std::uint64_t stagingBytes = 0;
    std::uint64_t storageBytes = 0;
    std::uint64_t allocatedFrame = 0;
    rhi::GpuQueueClass queue = rhi::GpuQueueClass::Graphics;
    rhi::GpuRetirementToken lastUse;
    std::optional<frame_graph::SubmittedQueueRelease> returningToCompute;
    bool computeSubmitted = false;
};

class LightClusterProgram final {
  public:
    [[nodiscard]] auto Ensure(rhi::Device& device, const shader::Library& shaders) -> Result<void>;
    void Destroy(rhi::Device& device) noexcept;
    [[nodiscard]] static auto Route(const rhi::Device& device, const LightClusterInput& input,
                                    bool hasIndependentGraphics) -> rhi::GpuQueueClass;
    [[nodiscard]] auto Append(frame_graph::Builder& graph, gpu_runtime::Runtime& gpu,
                              const LightClusterInput& input, rhi::FrameResourceContext frame,
                              LightClusterSlot& slot, rhi::GpuRetirementToken previousUse,
                              std::string_view output, rhi::GpuQueueClass queue)
        -> Result<frame_graph::ResourceHandle>;
    [[nodiscard]] static auto Retire(gpu_runtime::Runtime& gpu, LightClusterSlot& slot,
                                     rhi::GpuRetirementToken token) -> Result<void>;

  private:
    rhi::ShaderHandle shader_;
    rhi::BindGroupLayoutHandle groupLayout_;
    rhi::PipelineHandle layout_;
    rhi::PipelineHandle pipeline_;
};

} // namespace duct::render_pipeline_forward
