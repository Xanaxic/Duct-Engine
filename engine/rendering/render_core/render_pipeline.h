#pragma once

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/frame_context.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_runtime_contract.h"
#include "engine/rendering/rhi/rhi_presentation.h"

#include <memory>
#include <span>

namespace duct::resource {
class MeshResource;
template <typename T> struct Handle;
} // namespace duct::resource

namespace duct::render {

struct RayBuildMesh {
    rhi::BufferHandle vertices, indices;
    std::uint32_t vertexCount = 0;
    std::uint32_t vertexStride = 0;
    std::uint32_t positionOffset = 0;
};
using RayBuildMeshLease = std::shared_ptr<const RayBuildMesh>;

class FrameToken;

class PipelineAssemblyServices {
  public:
    virtual ~PipelineAssemblyServices() = default;
    [[nodiscard]] virtual auto PipelineId() const noexcept -> ::duct::render::PipelineId = 0;
};

struct PipelineCreateContext {
    PipelineId pipelineId;
    CapabilityReport capabilities;
    const PipelineAssemblyServices* assemblyServices = nullptr;
};

struct ExtractContext {
    const FrameSnapshot& snapshot;
    FrameContext& frameContext;
};

struct GraphBuildContext {
    const FrameSnapshot& snapshot;
    frame_graph::Graph& frameGraph;
    FrameContext& frameContext;
    std::span<const rhi::AcquiredPresentationTarget> acquiredPresentationTargets{};
    std::span<const rhi::UnavailablePresentationTarget> unavailablePresentationTargets{};
    std::span<const rhi::FailedPresentationTargetAcquire> failedPresentationTargets{};
};

struct FrameBeginContext {
    const FrameSnapshot& snapshot;
    const FrameToken& frameToken;
};

struct FrameEndContext {
    FrameSerial serial{};
    bool submitted = false;
};

class PipelineInstance {
  public:
    virtual ~PipelineInstance() = default;
    [[nodiscard]] virtual auto BeginFrame(const FrameBeginContext& context) -> Result<void> = 0;
    [[nodiscard]] virtual auto Extract(const ExtractContext& context) -> Result<void> = 0;
    [[nodiscard]] virtual auto BuildGraph(const GraphBuildContext& context) -> Result<void> = 0;
    [[nodiscard]] virtual auto EndFrame(const FrameEndContext& context) -> Result<void> = 0;
};

class IPipeline {
  public:
    virtual ~IPipeline() = default;
    [[nodiscard]] virtual auto PipelineId() const noexcept -> ::duct::render::PipelineId = 0;
    [[nodiscard]] virtual auto CreateInstance(const PipelineCreateContext& context)
        -> Result<std::unique_ptr<PipelineInstance>> = 0;
};

} // namespace duct::render
