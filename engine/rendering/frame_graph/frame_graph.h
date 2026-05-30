#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace duct::rhi {
class RHIDevice;
class RHICommandList;
} // namespace duct::rhi

namespace duct::frame_graph {

// Pass type for documentation/logging purposes.
enum class PassType : std::uint8_t {
    Graphics,
    Compute,
    Copy,
};

// Handle returned by AddPass — identifies a pass for future reference.
using PassHandle = std::uint32_t;

// Invalid pass handle.
constexpr PassHandle kInvalidPassHandle = 0xFFFFFFFF;

// Resource handle for Frame Graph resources.
using ResourceHandle = std::uint32_t;
constexpr ResourceHandle kInvalidResourceHandle = 0xFFFFFFFF;

// Frame Graph texture descriptor.
struct FrameGraphTextureDesc {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    rhi::Format format = rhi::Format::Undefined;
    const char* debugName = nullptr;
};

// Execution context passed to each pass callback.
struct ExecuteContext {
    rhi::RHIDevice& device;
    rhi::RHICommandList& commandList;
};

// Pass execute callback — receives the execution context.
using ExecuteCallback = std::function<Result<void>(ExecuteContext& ctx)>;

// ── FrameGraphBuilder — declares resources for the graph ─────────

class FrameGraphBuilder {
  public:
    // Create a transient texture resource.
    // Current: resource is declared but not yet allocated (allocation is a no-op in v0).
    // Planned: full transient allocation with aliasing support.
    auto CreateTexture(const FrameGraphTextureDesc& desc) -> ResourceHandle;

    // Import the swapchain backbuffer as an external resource.
    auto ImportBackbuffer(const char* name) -> ResourceHandle;

    // Declare that a pass reads from a resource in the given state.
    void Read(ResourceHandle resource, rhi::ResourceState state);

    // Declare that a pass writes to a resource in the given state.
    void Write(ResourceHandle resource, rhi::ResourceState state);

    // Set the color attachment for the current pass.
    void SetColorAttachment(ResourceHandle resource, rhi::LoadOp loadOp, rhi::StoreOp storeOp);

    // ── Internal: query declarations after building ────────────
    struct PassDeclaration {
        std::string name;
        PassType type = PassType::Graphics;
        ExecuteCallback execute;
        // Read/write resource declarations.
        struct ResourceAccess {
            ResourceHandle resource = kInvalidResourceHandle;
            rhi::ResourceState state = rhi::ResourceState::Undefined;
        };
        std::vector<ResourceAccess> reads;
        std::vector<ResourceAccess> writes;
        // Color attachment (if set).
        bool hasColorAttachment = false;
        ResourceHandle colorAttachment = kInvalidResourceHandle;
        rhi::LoadOp colorLoadOp = rhi::LoadOp::Clear;
        rhi::StoreOp colorStoreOp = rhi::StoreOp::Store;
    };

    void BeginPass(const std::string& name, PassType type, ExecuteCallback execute);
    auto GetDeclarations() const -> const std::vector<PassDeclaration>& { return passes_; }
    [[nodiscard]] auto GetMutationGeneration() const noexcept -> std::uint64_t {
        return mutationGeneration_;
    }
    void Reset();

  private:
    void Touch() noexcept { ++mutationGeneration_; }

    std::vector<PassDeclaration> passes_;
    std::vector<FrameGraphTextureDesc> textures_;
    ResourceHandle backbufferHandle_ = kInvalidResourceHandle;
    std::string backbufferName_;
    std::uint64_t mutationGeneration_ = 0;
};

// ── PassDesc (kept simple for v0 AddPass compatibility) ──────────

struct PassDesc {
    std::string name;
    PassType type = PassType::Graphics;
    ExecuteCallback execute{};
};

// ── FrameGraph ───────────────────────────────────────────────────

// Minimal Frame Graph (current implementation).
// Passes execute in declaration order; no automatic barrier insertion,
// no resource aliasing, no dead-pass culling.
// Planned: resource declarations, ExecuteContext, and compile-time graph optimization.
class FrameGraph {
  public:
    FrameGraph() = default;
    ~FrameGraph() = default;

    FrameGraph(const FrameGraph&) = delete;
    auto operator=(const FrameGraph&) -> FrameGraph& = delete;
    FrameGraph(FrameGraph&&) = default;
    auto operator=(FrameGraph&&) -> FrameGraph& = default;

    // Add a pass. Returns a PassHandle for future reference.
    // Passes execute in the order they were added.
    auto AddPass(PassDesc desc) -> PassHandle;

    // Access the builder for resource declarations (use during setup).
    [[nodiscard]] auto GetBuilder() -> FrameGraphBuilder& { return builder_; }
    [[nodiscard]] auto GetBuilder() const -> const FrameGraphBuilder& { return builder_; }

    // Validate all passes. Returns Err if any pass name is empty or duplicated,
    // or if resource handles are invalid.
    auto Compile() -> Result<void>;

    // Execute all passes in order. Stops at the first pass that returns Err.
    // The error message includes the pass name.
    // Command list operations use the provided command list.
    auto Execute(rhi::RHIDevice& device, rhi::RHICommandList& commandList) -> Result<void>;

    // Clear all passes (for reuse next frame).
    void Reset();

  private:
    std::vector<PassDesc> passes_;
    FrameGraphBuilder builder_;
    bool compiled_ = false;
    std::uint64_t compiledBuilderGeneration_ = 0;
};

} // namespace duct::frame_graph
