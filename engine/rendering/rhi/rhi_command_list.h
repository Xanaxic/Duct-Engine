#pragma once

#include "rhi_rendering.h"
#include "rhi_handles.h"

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct {
namespace rhi {

// Abstract command list interface.
// Commands are recorded in-order. Lifecycle: Initial -> Recording -> Executable -> Submitted.
// v0: single-threaded recording, primary command buffer only.
// The command list does NOT own the underlying command buffer — it borrows it from the device/frame.
class RHICommandList {
public:
    virtual ~RHICommandList() = default;

    // Begin recording commands. Must be called first.
    virtual auto Begin() -> Result<void> = 0;

    // End recording commands. After this, the command list can be submitted.
    virtual auto End() -> Result<void> = 0;

    // Begin a dynamic rendering pass.
    // v0: single color attachment.
    virtual auto BeginRendering(const RenderingInfo& info) -> Result<void> = 0;

    // End the current rendering pass.
    virtual auto EndRendering() -> Result<void> = 0;

    // Bind a graphics pipeline.
    virtual auto SetPipeline(PipelineHandle pipeline) -> Result<void> = 0;

    // Set the viewport.
    virtual auto SetViewport(const Viewport& viewport) -> Result<void> = 0;

    // Set the scissor rectangle.
    virtual auto SetScissor(const ScissorRect& rect) -> Result<void> = 0;

    // Bind a vertex buffer (v0: single binding, binding=0).
    virtual auto SetVertexBuffer(BufferHandle buffer, std::uint64_t offset = 0) -> Result<void> = 0;

    // Bind a descriptor set (v0: single set at setIndex).
    virtual auto BindDescriptorSet(std::uint32_t setIndex,
                                   PipelineHandle pipelineLayout,
                                   DescriptorSetHandle set) -> Result<void> = 0;

    // Draw primitives. v0: non-indexed draw of vertices.
    // vertexCount: number of vertices to draw
    // instanceCount: number of instances (default 1)
    // firstVertex: index of first vertex (default 0)
    // firstInstance: instance ID of first instance (default 0)
    virtual auto Draw(std::uint32_t vertexCount,
                      std::uint32_t instanceCount = 1,
                      std::uint32_t firstVertex = 0,
                      std::uint32_t firstInstance = 0) -> Result<void> = 0;
};

} // namespace rhi
} // namespace duct
