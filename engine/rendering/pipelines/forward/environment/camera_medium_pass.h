#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_presentation.h"

#include <array>
#include <optional>
#include <vector>

namespace duct::gpu_runtime {
class Runtime;
}
namespace duct::shader {
class Library;
}
namespace duct::scene {
struct PhysicalSkySettings;
}
namespace duct::scene_renderer {
struct RenderViewData;
struct PhysicalSun;
} // namespace duct::scene_renderer
namespace duct::render_pipeline_forward {

struct FrameUniforms;
struct PhysicalSkyReads;

struct AerialParameters {
    math::float4 originOrtho;
    math::float4 farOriginDistance;
    math::float4 farXAxisHaze;
    math::float4 farYAxisOzone;
    math::float4 sunDirection;
    math::float4 groundAlbedo;
    math::float4 irradiance;
    auto operator==(const AerialParameters&) const -> bool = default;
};
static_assert(sizeof(AerialParameters) == 112);

struct MediumFrame {
    frame_graph::ResourceHandle color = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle depth = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle normal = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle composed = frame_graph::kInvalidResourceHandle;
    std::array<frame_graph::ResourceHandle, 2> aerial{frame_graph::kInvalidResourceHandle,
                                                      frame_graph::kInvalidResourceHandle};
    frame_graph::ResourceHandle froxel = frame_graph::kInvalidResourceHandle;
    [[nodiscard]] bool Volumetric() const noexcept {
        return froxel != frame_graph::kInvalidResourceHandle;
    }
    [[nodiscard]] bool Active() const noexcept {
        return composed != frame_graph::kInvalidResourceHandle;
    }
    auto ReadAerial(frame_graph::Builder& graph, frame_graph::FrameAccessStage stage) const
        -> Result<void>;
};

struct MediumView {
    struct Slot {
        rhi::BindGroupHandle compute[2]{}, composite[2]{};
        std::array<rhi::TextureHandle, 2> packedOptics{};
        std::array<rhi::TextureHandle, 6> compositeFroxelTextures{};
        rhi::BufferBinding compositeFroxelUniforms{};
    };
    std::vector<Slot> slots;
    std::array<rhi::TextureHandle, 2> aerial{};
    rhi::TextureHandle packedAerial{};
    std::optional<AerialParameters> submitted[2], recorded[2];
    rhi::TextureHandle zero{};
    MediumFrame frame;

    void EndFrame(bool submittedFrame) noexcept;
};

[[nodiscard]] auto BuildAerialParameters(const scene_renderer::RenderViewData& camera,
                                         const scene::PhysicalSkySettings& settings,
                                         const scene_renderer::PhysicalSun& sun,
                                         float minimumRangeMetres) -> Result<AerialParameters>;

class CameraMediumPass {
  public:
    auto Ensure(gpu_runtime::Runtime& gpu, const shader::Library& library, bool aerial,
                bool volumetric) -> Result<void>;
    auto AppendAerial(frame_graph::Builder& graph, MediumView& view,
                      rhi::FrameResourceContext frame, const render::OutputId& output,
                      const AerialParameters& parameters, const PhysicalSkyReads& sky, bool packed)
        -> Result<void>;
    auto AppendComposite(frame_graph::Builder& graph, MediumView& view,
                         rhi::FrameResourceContext frame, const render::OutputId& output,
                         render::Extent2D extent,
                         std::optional<rhi::TextureOptimizedClearValue> outputClear = {})
        -> Result<void>;
    auto BindComposite(const frame_graph::Physicalization& graph, MediumView& view,
                       rhi::FrameResourceContext frame, rhi::BufferBinding uniforms,
                       const std::array<rhi::CombinedImageSamplerBinding, 2>& aerial)
        -> Result<void>;
    [[nodiscard]] auto AerialBindings(const MediumView& view) const
        -> std::array<rhi::CombinedImageSamplerBinding, 2>;
    auto RetireView(MediumView& view, rhi::GpuRetirementToken token) -> Result<void>;
    auto Destroy(rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] bool IsPrepared() const noexcept { return gpu_ != nullptr; }

  private:
    struct Program {
        rhi::BindGroupLayoutHandle group{};
        rhi::PipelineHandle layout{}, pipeline{};
        rhi::ShaderHandle shader{};
    };
    auto EnsureProgram(Program& program, const shader::Library& shaders, const char* name,
                       std::uint32_t pushBytes) -> Result<void>;
    auto Group(rhi::BindGroupHandle& group, const Program& program, const char* name)
        -> Result<void>;

    gpu_runtime::Runtime* gpu_{};
    std::array<Program, 2> aerial_, composite_;
    rhi::SamplerHandle linear_{}, nearest_{};
};

} // namespace duct::render_pipeline_forward
