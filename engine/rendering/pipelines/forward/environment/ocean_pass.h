#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_ocean.h"

#include "engine/rendering/postprocess/taa_pass.h"
#include "ocean_quadtree.h"
#include "ocean_view_boundary.h"

#include <functional>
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
struct DrawCommand;

inline constexpr float kOceanHorizonMediumRangeMetres = 25000.0F;

struct OceanReceiverInputs {
    frame_graph::ResourceHandle color, depth, normal, output;
    unsigned width, height;
    rhi::Format format;
    const math::float4x4& inverseViewProjection;
    float sunRadius;
    const math::float4x4& viewProjection;
    const rhi::BindGroupHandle& frameBindings;
    rhi::TextureHandle neutral;
};
struct OceanReceiverFrame {
    using Resource = frame_graph::ResourceHandle;
    OceanBoundaryFrame boundary{};
    Resource color{}, sourceDepth{}, depth{}, normal{};
    rhi::BufferBinding waterConstants{};
    rhi::CombinedImageSamplerBinding waves{};
    rhi::SamplerHandle point{};
    Resource hiz = frame_graph::kInvalidResourceHandle;
    rhi::BindGroupHandle medium{};
    Resource ssrResolved = frame_graph::kInvalidResourceHandle;
    rhi::TextureHandle neutral{};
    rhi::BindGroupHandle surface{}, copy{};
};
// Opaque meshes that cross the still-water plane. The caller declares the current pass's reads
// of their frame uploads; the world's first ocean view rasterizes them for contact foam.
struct OceanContactGeometry {
    std::span<const DrawCommand> draws;
    std::function<Result<void>(frame_graph::Builder&)> declareReads;
};
struct OceanDrawBatch {
    OceanReceiverFrame receivers{};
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
    // RMS slope of the drawn waves, √(2σ²). Underwater sunlight spreads over it: within a
    // penumbra the waves sway a shadow's edge faster than the eye follows it.
    float waveSlope = 0.0F;
};

class OceanPass {
  public:
    OceanPass();
    ~OceanPass();
    auto Collect(std::span<const render::WorldId> worlds, std::span<const std::string_view> outputs)
        -> Result<void>;
    auto Ensure(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                resource::Registry& resources, rhi::BindGroupLayoutHandle frame,
                rhi::BindGroupLayoutHandle environment, rhi::BindGroupLayoutHandle shadow,
                rhi::Format color, rhi::Format depth) -> Result<void>;
    auto PrepareWorld(render::WorldId id, const scene_renderer::RenderOceanData& ocean,
                      const scene_renderer::RenderViewData& camera, const math::float4x4& inverseVp,
                      math::float2 jitterEnvelope) -> Result<PreparedOceanView>;
    auto AppendSimulation(frame_graph::Builder& graph, render::WorldId id,
                          const scene_renderer::RenderOceanData& ocean, math::float3 camera,
                          float dt, math::float4 sun, const OceanContactGeometry& contact)
        -> Result<void>;
    auto AppendReceivers(const PreparedOceanView& prepared, frame_graph::Builder& graph,
                         render::WorldId world, std::string_view output,
                         rhi::FrameResourceContext frame,
                         const scene_renderer::RenderOceanData& ocean,
                         const scene_renderer::RenderViewData& camera, unsigned height,
                         float maxIblMip, const PhysicalSkyReads& sky, bool drawSkybox,
                         rhi::ClearColor clearColor, const OceanReceiverInputs& inputs)
        -> Result<OceanDrawBatch>;
    auto AppendHistory(frame_graph::Builder& graph, const render::OutputId& output,
                       render::Extent2D extent, const render::ExposureHistoryContext& camera,
                       render::FrameSerial serial, const OceanDrawBatch* water,
                       const rhi::BindGroupHandle& frame, const rhi::BindGroupHandle& env)
        -> Result<postprocess::TaaBoundary>;
    auto BindReceivers(const OceanReceiverFrame& frame,
                       const frame_graph::Physicalization& physical, rhi::TextureHandle normal)
        -> Result<void>;
    auto RecordMedium(rhi::CommandList& commands, const OceanDrawBatch& batch,
                      rhi::BindGroupHandle frame, rhi::BindGroupHandle environment) const
        -> Result<void>;
    auto Record(rhi::CommandList& commands, const OceanDrawBatch& batch, bool froxel,
                rhi::BindGroupHandle frame, rhi::BindGroupHandle environment,
                rhi::BindGroupHandle shadow) -> Result<void>;
    auto ReleaseUnusedPrograms() -> Result<void>;
    void EndFrame(bool submitted) noexcept;
    auto Destroy(rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] bool IsPrepared() const noexcept;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace duct::render_pipeline_forward
