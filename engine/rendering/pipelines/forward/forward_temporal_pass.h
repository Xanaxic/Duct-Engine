#pragma once

#include "engine/core/identity/entity_handle.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_output_surface.h"

#include <array>
#include <memory_resource>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::gpu_runtime {
class Runtime;
}
namespace duct::shader {
class Library;
}

namespace duct::render_pipeline_forward {

struct GeometryDraws;
struct DrawCommand;
struct GtaoFrame;

[[nodiscard]] constexpr bool SameTemporalExtent(render::Extent2D a, render::Extent2D b) noexcept {
    return a.width == b.width && a.height == b.height;
}

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // Frame samples and shader payloads carry aligned matrices.
#endif
struct TemporalViewSample {
    render::ExposureHistoryKey key;
    render::Extent2D extent;
    math::float4x4 unjitteredViewProjection;
    math::float4x4 view;
    math::float3 cameraPosition;
    math::float2 jitterUv;
    std::uint32_t index = 0;
    bool valid = false;
};

struct MotionTransform {
    math::float4x4 current, previous;
};
static_assert(sizeof(MotionTransform) == 128);

struct TemporalBinding {
    rhi::BufferHandle uniforms;
    rhi::BindGroupHandle group;
};

struct TemporalSlot {
    TemporalBinding camera, dynamic, ao;
    std::array<rhi::TextureHandle, 2> cameraTextures{};
    std::array<rhi::TextureHandle, 10> aoTextures{};
    rhi::BufferHandle staging, transforms, boundTransforms;
    std::size_t capacity = 0;
    bool transformsRead = false;
};

struct GtaoHistory {
    render::Extent2D extent;
    std::array<rhi::TextureHandle, 2> ao{}, depth{};
    std::array<render::FrameSerial, 2> produced{};
    std::uint32_t read = 0;
};

struct TemporalView {
    TemporalViewSample committed{}, pending{};
    std::pmr::unsynchronized_pool_resource transformMemory;
    using Transforms =
        std::pmr::unordered_map<ecs::EntityHandle, math::float4x4, ecs::EntityHandle::Hash>;
    Transforms prevEntityTransforms{&transformMemory}, currEntityTransforms{&transformMemory};
    GtaoHistory history{}, replacement{};
    std::vector<TemporalSlot> slots;

    struct MovingDraw {
        const DrawCommand* draw;
        bool masked;
    };
    std::vector<MovingDraw> draws;
    std::vector<MotionTransform> transforms;

    struct Frame {
        bool prepared = false;
        bool motionHistory = false;
        bool aoHistory = false;
        bool replacement = false;
        std::uint32_t write = 0;
        math::float4x4 renderViewProjection{};
        math::float4x4 inverseRenderViewProjection{};
        TemporalSlot* slot = nullptr;
        frame_graph::ResourceHandle motion = frame_graph::kInvalidResourceHandle;
        frame_graph::ResourceHandle ao = frame_graph::kInvalidResourceHandle;
        std::array<frame_graph::ResourceHandle, 2> previous{}, next{};
    } frame;
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
class TemporalPass final {
  public:
    [[nodiscard]] auto HasResources() const noexcept -> bool { return camera_.bindings.IsValid(); }

    [[nodiscard]] auto PrepareMotion(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                                     TemporalView& view, const TemporalViewSample& sample,
                                     const math::float4x4& renderViewProjection,
                                     const math::float4x4& inverseRenderViewProjection,
                                     bool cameraCut, const GeometryDraws& geometry) -> Result<void>;
    [[nodiscard]] auto AppendMotion(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                                    frame_graph::Builder& graph, TemporalView& view,
                                    rhi::FrameResourceContext slot,
                                    frame_graph::ResourceHandle depth, rhi::Format depthFormat,
                                    rhi::BindGroupLayoutHandle material, bool lightmapped,
                                    frame_graph::ResourceHandle indexedRecords,
                                    const GeometryDraws& geometry, std::string_view output,
                                    std::optional<rhi::GpuRetirementToken> lastUse) -> Result<void>;
    [[nodiscard]] auto AppendAo(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                                frame_graph::Builder& graph, TemporalView& view,
                                const GtaoFrame& spatial, std::string_view output,
                                std::optional<rhi::GpuRetirementToken> lastUse) -> Result<void>;
    [[nodiscard]] static auto Finish(gpu_runtime::Runtime& gpu, TemporalView& view,
                                     render::FrameSerial submitted, rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] static auto Retire(gpu_runtime::Runtime& gpu, TemporalView& view,
                                     rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto Destroy(gpu_runtime::Runtime& gpu, rhi::GpuRetirementToken token)
        -> Result<void>;

  private:
    struct ComputeProgram {
        rhi::ShaderHandle shader{};
        rhi::BindGroupLayoutHandle bindings{};
        rhi::PipelineHandle layout{}, pipeline{};
        [[nodiscard]] auto Ensure(rhi::Device& device, const shader::Library& shaders,
                                  const char* name) -> Result<void>;
        void Destroy(rhi::Device& device) noexcept;
    };
    [[nodiscard]] auto EnsureSamplers(gpu_runtime::Runtime& gpu, bool linear) -> Result<void>;
    [[nodiscard]] auto PrepareDraws(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                                    TemporalView& view, rhi::Format depth,
                                    rhi::BindGroupLayoutHandle material, bool lightmapped,
                                    std::optional<rhi::GpuRetirementToken> lastUse) -> Result<void>;
    [[nodiscard]] auto RecordMotion(rhi::CommandList& commands, const TemporalView& view,
                                    bool lightmapped, rhi::BindGroupHandle materials,
                                    rhi::BufferHandle selector) const -> Result<void>;

    ComputeProgram camera_, ao_;
    rhi::SamplerHandle point_{}, linear_{};
    rhi::BindGroupLayoutHandle motionBindings_{};
    rhi::PipelineHandle motionLayout_{};
    std::array<rhi::ShaderHandle, 4> motionVs_{};
    std::array<rhi::ShaderHandle, 2> motionFs_{};
    std::array<rhi::PipelineHandle, 16> motionPsos_{};
};
} // namespace duct::render_pipeline_forward
