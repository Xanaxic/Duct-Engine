#pragma once

#include "engine/core/math/mat4.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"

#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/render_ocean.h"
#include "engine/scene/components/ocean.h"
#include "ocean_quadtree.h"

namespace duct::gpu_runtime {
class Runtime;
}

namespace duct::render_pipeline_forward {

struct OceanSimulation {
    unsigned size, logSize, axis;
    float time;
    float windSpeed, windDirection, fetch, scale;
    float swellIntensity, swellDirection, swellFetch, swellGamma;
    float choppiness, depth, repeatTime, spreadBlend;
    float shortWaveFade;
    std::int32_t seed;
    float capillaryWindSpeed = 0, unused = 0;
};

// Unit wave-scale moments of the authored directional spectrum.
struct SpectrumMoments {
    math::float2 stokes;          // surface Stokes drift, m/s
    math::float2 energyDirection; // energy-weighted mean propagation, unnormalised
    float heightVariance = 0;     // m²
    float slopeVariance = 0;      // σ² of both slope components together
};

auto IntegrateSpectrum(const OceanSimulation& sim) -> SpectrumMoments;

struct OceanDisplacementBounds {
    float certifiedHeightBound, certifiedHorizontalBound;
};

enum class OceanViewSubmersion { Dry, Mixed, Wet };

struct OceanNearPlane {
    OceanViewSubmersion medium;
    math::float2 minXZ, maxXZ;
};

auto SpectrumParameters(const scene::OceanComponent& ocean, unsigned n, double time)
    -> OceanSimulation;
auto BoundOceanDisplacement(const OceanSimulation& simulation, float waveScale)
    -> OceanDisplacementBounds;
auto ClassifyView(const math::float4x4& inverseVp, math::float3 eye, math::float2 jitterEnvelope,
                  float seaLevel, OceanDisplacementBounds bounds) -> OceanNearPlane;

struct PreparedOceanView {
    OceanNearPlane nearPlane{};
    OceanDisplacementBounds bounds{};
    std::vector<OceanPatchInstance> patches;
    unsigned nearPatchCount = 0;
};

auto PrepareOceanView(const scene_renderer::RenderOceanData& ocean,
                      const scene_renderer::RenderViewData& camera, const math::float4x4& inverseVp,
                      math::float2 jitterEnvelope, OceanDisplacementBounds bounds)
    -> PreparedOceanView;
struct OceanDrawBatch;
struct OceanBoundarySlot {
    rhi::BindGroupHandle triangles{}, coverage{}, tag{}, display{};
    rhi::BufferHandle nearUniform{}, displayUniform{};
    auto Retire(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token) -> Result<void>;
};
struct OceanBoundaryDraw {
    rhi::BindGroupLayoutHandle frameLayout;
    rhi::ShaderHandle vertex, screenVertex;
    const rhi::BindGroupHandle* frame;
    rhi::BufferHandle vertices, indices, instances, uniform;
    std::uint64_t instanceBytes, uniformBytes;
    unsigned indexCount;
    rhi::SamplerHandle waves, point;
    math::float3 eye;
    unsigned width, height;
    rhi::Format format, depthFormat;
    scene::OceanDebugView debug;
};

struct OceanBoundaryFrame {
    using Resource = frame_graph::ResourceHandle;
    Resource coverage = frame_graph::kInvalidResourceHandle,
             tag = frame_graph::kInvalidResourceHandle, depth = frame_graph::kInvalidResourceHandle;
    rhi::BindGroupHandle display{};
};
class OceanViewBoundary {
  public:
    auto AppendNearWaterline(frame_graph::Builder& graph, gpu_runtime::Runtime& gpu,
                             const shader::Library& shaders, OceanBoundarySlot& slot,
                             OceanDrawBatch& batch, const PreparedOceanView& prepared,
                             const OceanBoundaryDraw& draw, std::string_view output)
        -> Result<void>;
    auto Append(frame_graph::Builder& graph, gpu_runtime::Runtime& gpu,
                const shader::Library& shaders, OceanBoundarySlot& slot, OceanDrawBatch& batch,
                const PreparedOceanView& prepared, const OceanBoundaryDraw& draw,
                std::string_view output) -> Result<void>;
    auto RecordDebug(rhi::CommandList& cmd, rhi::BindGroupHandle display) const -> Result<void>;
    void Destroy(rhi::Device& device) noexcept;

  private:
    ForwardComputeProgram triangles_, coverage_;
    rhi::ShaderHandle tagFragment_{}, displayFragment_{};
    rhi::PipelineHandle tagLayout_{}, tagPipeline_{}, displayLayout_{}, displayPipeline_{};
    rhi::BindGroupLayoutHandle tagBindings_{}, displayBindings_{};
};
} // namespace duct::render_pipeline_forward
