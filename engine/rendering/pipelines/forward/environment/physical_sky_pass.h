#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/scene_renderer/physical_sky.h"

#include <array>
#include <memory>

namespace duct::gpu_runtime {
class Runtime;
}
namespace duct::render_residency {
struct EnvironmentRecord;
}
namespace duct::scene_renderer {
class RenderSceneSource;
}
namespace duct::shader {
class Library;
}

namespace duct::render_pipeline_forward {

struct PhysicalSkyHeightLut {
    rhi::TextureHandle lut{};
    rhi::BindGroupHandle compute{}, draw{};
    float submittedHeight = 0.0F;
    float submittedSunElevation = 0.0F;
    std::array<float, 5> submittedMedium{};
    bool initialized = false;
    bool recorded = false;
    frame_graph::ResourceHandle resource = frame_graph::kInvalidResourceHandle;
};

struct PhysicalSkyView {
    enum class Source { Reference, CaptureHeight, ViewHeight };
    render::WorldId world{};
    Source source = Source::Reference;
    PhysicalSkyHeightLut owned;
    float height = 0.0F;
    bool disk = false;
};

struct PhysicalSkyReads {
    std::array<frame_graph::ResourceHandle, 3> cubes{};
    frame_graph::ResourceHandle view = frame_graph::kInvalidResourceHandle;

    std::array<frame_graph::ResourceHandle, 2> opticsResources{};
    std::array<rhi::TextureHandle, 2> opticsTextures{};

    rhi::TextureHandle viewTexture{};
    rhi::SamplerHandle viewSampler{};
    math::float3 viewIrradiance{};
    float viewHeightKm = 0.0F;
    math::float3 sunDirection{};
    math::float2 airDensity{};
    std::array<float, 4>
        transmittedDisk{}; // RGB transmittance at the observer, angular diameter in radians

    auto Declare(frame_graph::Builder& graph, bool readView) const -> Result<void>;
};

class PhysicalSkyPass {
  public:
    PhysicalSkyPass();
    ~PhysicalSkyPass();
    PhysicalSkyPass(const PhysicalSkyPass&) = delete;
    auto operator=(const PhysicalSkyPass&) -> PhysicalSkyPass& = delete;

    auto Ensure(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                rhi::BindGroupLayoutHandle frameLayout, rhi::Format color, rhi::Format depth)
        -> Result<void>;
    auto Prepare(render::WorldId world, PhysicalSkyView& view, float cameraY,
                 const scene::PhysicalSkySettings& sky, const scene_renderer::PhysicalSun& sun,
                 bool capture, bool drawDisk) -> Result<render_residency::EnvironmentRecord*>;
    auto Append(frame_graph::Builder& graph, PhysicalSkyView& view, std::string_view output)
        -> Result<PhysicalSkyReads>;
    auto Record(rhi::CommandList& commands, PhysicalSkyView& view, rhi::BindGroupHandle frame)
        -> Result<void>;
    void EndFrame(bool submitted) noexcept;
    void EndView(PhysicalSkyView& view, bool submitted) noexcept;
    auto RetireView(PhysicalSkyView& view, rhi::GpuRetirementToken token) -> Result<void>;
    auto RetireWorlds(const scene_renderer::RenderSceneSource& source) -> Result<void>;
    auto Destroy(rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] bool IsPrepared() const noexcept;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace duct::render_pipeline_forward
