#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_ocean.h"

#include <memory>
#include <span>
#include <string_view>

namespace duct::gpu_runtime {
class Runtime;
}
namespace duct::resource {
class Registry;
}
namespace duct::shader {
class Library;
}

namespace duct::render_pipeline_forward {

struct PhysicalSkyReads;

inline constexpr float kOceanHorizonMediumRangeMetres = 25000.0F;

struct OceanDrawBatch {
    frame_graph::ResourceHandle displacement = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle slope = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle derivatives = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle foam = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle detail = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle capillarySlope = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle capillaryMoments = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle macroSun = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle macroSky = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle patches = frame_graph::kInvalidResourceHandle;
    rhi::BindGroupHandle group{};
    unsigned count = 0;
    bool horizon = false;
};

class OceanPass {
  public:
    OceanPass();
    ~OceanPass();
    auto Collect(std::span<const render::WorldId> worlds, std::span<const std::string_view> outputs)
        -> Result<void>;
    auto Ensure(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                resource::Registry& resources, rhi::BindGroupLayoutHandle frame,
                rhi::BindGroupLayoutHandle environment, rhi::Format color, rhi::Format depth)
        -> Result<void>;
    auto Append(frame_graph::Builder& graph, render::WorldId world, std::string_view output,
                rhi::FrameResourceContext frame, const scene_renderer::RenderOceanData& ocean,
                const scene_renderer::RenderViewData& camera, unsigned height, float maxIblMip,
                float deltaSeconds, const PhysicalSkyReads& sky, bool drawSkybox,
                rhi::ClearColor clearColor, math::float4 sun) -> Result<OceanDrawBatch>;
    auto Record(rhi::CommandList& commands, const OceanDrawBatch& batch, bool froxel,
                rhi::BindGroupHandle frame, rhi::BindGroupHandle environment) -> Result<void>;
    auto ReleaseUnusedPrograms() -> Result<void>;
    void EndFrame(bool submitted) noexcept;
    auto Destroy(rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] bool IsPrepared() const noexcept;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace duct::render_pipeline_forward
