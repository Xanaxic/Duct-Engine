#pragma once

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/frame_context.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_runtime_contract.h"
#include "engine/rendering/rhi/rhi_presentation.h"

#include <memory>
#include <span>

namespace duct::render {

class FrameToken;

class RenderPipelineAssemblyServices {
  public:
    virtual ~RenderPipelineAssemblyServices() = default;
    [[nodiscard]] virtual auto PipelineId() const noexcept -> RenderPipelineId = 0;
};

struct RenderPipelineCreateContext {
    RenderPipelineId pipelineId;
    RenderCapabilityReport capabilities;
    const RenderPipelineAssemblyServices* assemblyServices = nullptr;
};

struct RenderExtractContext {
    const RenderFrameSnapshot& snapshot;
    FrameContext& frameContext;
};

struct RenderGraphBuildContext {
    const RenderFrameSnapshot& snapshot;
    frame_graph::FrameGraph& frameGraph;
    FrameContext& frameContext;
    std::span<const rhi::AcquiredPresentationTarget> acquiredPresentationTargets{};
    std::span<const rhi::UnavailablePresentationTarget> unavailablePresentationTargets{};
    std::span<const rhi::FailedPresentationTargetAcquire> failedPresentationTargets{};
};

struct RenderFrameBeginContext {
    const RenderFrameSnapshot& snapshot;
    const FrameToken& frameToken;
};

struct RenderFrameEndContext {
    RenderFrameSerial serial{};
    bool submitted = false;
};

class RenderPipelineInstance {
  public:
    virtual ~RenderPipelineInstance() = default;
    [[nodiscard]] virtual auto BeginFrame(const RenderFrameBeginContext& context)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto Extract(const RenderExtractContext& context) -> Result<void> = 0;
    [[nodiscard]] virtual auto BuildGraph(const RenderGraphBuildContext& context)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto EndFrame(const RenderFrameEndContext& context) -> Result<void> = 0;
};

class IRenderPipeline {
  public:
    virtual ~IRenderPipeline() = default;
    [[nodiscard]] virtual auto PipelineId() const noexcept -> RenderPipelineId = 0;
    [[nodiscard]] virtual auto CreateInstance(const RenderPipelineCreateContext& context)
        -> Result<std::unique_ptr<RenderPipelineInstance>> = 0;
};

} // namespace duct::render
