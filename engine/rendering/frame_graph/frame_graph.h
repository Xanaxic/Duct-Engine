#pragma once

#include "engine/core/profiler/profile_owner.h"

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::rhi {
class Device;
class CommandList;
} // namespace duct::rhi

namespace duct::frame_graph {

// Forward declaration: ExecuteContext references Physicalization before its definition
// below. The struct is defined in this same header.
struct Physicalization;

// Execution context passed to each pass callback.
struct ExecuteContext {
    rhi::Device& device;
    rhi::CommandList& commandList;
    const CompilePlan& plan;
    const PassRecord& pass;
    const Physicalization& physicalization;

    [[nodiscard]] auto ResolveTexture(ResourceHandle resource, FrameAccessIntent intent) const
        -> Result<rhi::TextureHandle>;
    [[nodiscard]] auto ResolvePresentationTarget(ResourceHandle resource,
                                                 FrameAccessIntent intent) const
        -> Result<rhi::PresentationTargetHandle>;
    [[nodiscard]] auto ResolveAccelerationStructure(ResourceHandle resource,
                                                    FrameAccessIntent intent) const
        -> Result<rhi::AccelerationStructureHandle>;
    [[nodiscard]] auto ResolveBuffer(ResourceHandle resource, FrameAccessIntent intent) const
        -> Result<rhi::BufferHandle>;
    [[nodiscard]] auto ResolveAttachmentFinalState(ResourceHandle resource) const
        -> Result<rhi::ResourceState>;
};

// Pass execute callback — receives the execution context.
using ExecuteCallback = std::function<Result<void>(ExecuteContext& ctx)>;

struct SubmittedQueueRelease {
    ResourceHandle resource = kInvalidResourceHandle;
    rhi::QueuePoint point;
    rhi::ResourceState before = rhi::ResourceState::Undefined;
    rhi::ResourceState after = rhi::ResourceState::Undefined;
};

struct QueueExport {
    ResourceHandle resource = kInvalidResourceHandle;
    rhi::GpuQueueClass destination = rhi::GpuQueueClass::Graphics;
    rhi::ResourceState state = rhi::ResourceState::Undefined;
    std::function<void(SubmittedQueueRelease)> onSubmitted;
};

// Aliasing hazard record for diagnostics. The actual barrier is emitted by Execute before the
// after-resource's first use; this record is for debug dump and failure attribution. The current
// physicalize producer resolves the group and resource references.
struct AliasHazard {
    std::uint32_t aliasGroupIndex = kInvalidResourceIndex;
    ResourceHandle beforeResource = kInvalidResourceHandle;
    ResourceHandle afterResource = kInvalidResourceHandle;
    std::string reason;
};

// A ready-to-emit aliasing barrier produced by the physicalize step. The physicalize step
// resolves the backing block range and both placed resource refs; Execute emits one
// ResourceBarrierDesc{kind=Aliasing} per entry whose afterPassIndex matches the pass about to
// run. Every entry pairs two placed members of one alias group — `before` is the member whose
// last use precedes `after`'s first use — so both refs identify exactly one placed Texture or
// Buffer handle. `before` is never the fresh-slot None case here: the range's first use needs no
// aliasing barrier because no prior alias exists. (RHI ResourceAliasingBarrierDesc accepts an
// invalid `before` for a fresh slot per the D3D12/Vulkan barrier contracts; physicalization does
// not produce that shape.)
struct AliasBarrier {
    std::uint32_t aliasGroupIndex = kInvalidResourceIndex;
    rhi::BackingBlockHandle backingBlock{};
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    rhi::AliasedResourceRef before;
    rhi::AliasedResourceRef after;
    std::uint32_t afterPassIndex = kInvalidPassIndex;
    std::string reason;
};

// Result of Physicalize. Maps FrameGraph resource handles to real RHI Texture/Buffer handles.
// Default-constructed (empty) state is valid: imported/history resources resolve from the compile
// plan's embedded handles, and transient resources without a physical handle fail with an
// explicit "requires a physical handle" error. Execute receives this as a mandatory parameter.
struct Physicalization {
    std::unordered_map<ResourceHandle, rhi::TextureHandle> textureHandles;
    std::unordered_map<ResourceHandle, rhi::BufferHandle> bufferHandles;
    // Physical resources cached by the transient pool retain their RHI state across frames even
    // though the new logical transient declaration starts with undefined contents. Execute uses
    // this map only to replace a logical Undefined source on the resource's first barrier.
    std::unordered_map<ResourceHandle, rhi::ResourceState> initialStates;
    std::vector<AliasHazard> aliasHazards;
    // Ready-to-emit aliasing barriers. The physicalize step fills these when physical aliasing
    // is enabled; Execute emits them before first use of the after-resource.
    std::vector<AliasBarrier> aliasBarriers;
    std::function<Result<void>(rhi::GpuRetirementToken)> retirePartialSubmission;

    [[nodiscard]] auto IsEmpty() const noexcept -> bool {
        return textureHandles.empty() && bufferHandles.empty() && initialStates.empty() &&
               aliasHazards.empty() && aliasBarriers.empty();
    }
};

// ── Builder — declares resources for the graph ─────────

class Builder {
  public:
    Builder() = default;
    Builder(const Builder&) = delete;
    auto operator=(const Builder&) -> Builder& = delete;
    Builder(Builder&&) noexcept = default;
    auto operator=(Builder&&) noexcept -> Builder& = default;
    // Moving transfers scope; Reset is required before reusing the moved-from builder.
    [[nodiscard]] auto GetScope() const noexcept -> Scope { return scope_; }

    // Create a transient texture declaration. C2 validates the descriptor and lifetime metadata;
    // Physicalize later binds compiled transient declarations to RHI placed resources.
    auto CreateTexture(const TextureDesc& desc) -> Result<ResourceHandle>;
    auto CreateBuffer(const BufferDesc& desc) -> Result<ResourceHandle>;
    auto CreateAccelerationStructure(const AccelerationStructureResourceDesc& desc)
        -> Result<ResourceHandle>;
    auto CreateScratchBuffer(const ScratchBufferLifetime& desc) -> Result<ResourceHandle>;

    // Import one image acquired by the active presentation batch. The target identity, exact
    // acquired extent/format, and current device frame are captured together so no implicit
    // presentation image can enter the graph without an explicit target.
    [[nodiscard]] auto ImportPresentationTarget(const char* name,
                                                rhi::PresentationTargetHandle target,
                                                const rhi::PresentationTargetInfo& acquiredInfo,
                                                rhi::FrameResourceContext frameResource)
        -> Result<ResourceHandle>;

    // Import an externally owned texture so the compile plan can see persistent RHI resources.
    auto ImportTexture(const char* name, rhi::TextureHandle texture, const TextureDesc& desc)
        -> ResourceHandle;
    [[nodiscard]] auto ImportAccelerationStructure(
        const char* name, rhi::AccelerationStructureHandle accelerationStructure,
        const AccelerationStructureResourceDesc& desc) -> Result<ResourceHandle>;
    auto ImportBuffer(const char* name, rhi::BufferHandle buffer, const BufferDesc& desc)
        -> ResourceHandle;
    auto ImportHistoryTexture(const char* name, rhi::TextureHandle texture, const TextureDesc& desc,
                              const HistoryResourceDesc& history) -> ResourceHandle;
    auto ImportHistoryBuffer(const char* name, rhi::BufferHandle buffer, const BufferDesc& desc,
                             const HistoryResourceDesc& history) -> ResourceHandle;

    // Declare that a pass reads from a resource in the given state.
    [[nodiscard]] auto Read(ResourceHandle resource, rhi::ResourceState state,
                            FrameAccessStage stage, FrameQueueIntent queue) -> Result<void>;

    // Declare that a pass writes to a resource in the given state.
    [[nodiscard]] auto Write(ResourceHandle resource, rhi::ResourceState state,
                             FrameAccessStage stage, FrameQueueIntent queue) -> Result<void>;

    // Read the existing contents and write the same Storage buffer or whole texture in one compute
    // pass.
    [[nodiscard]] auto ReadWriteStorage(ResourceHandle resource) -> Result<void>;

    [[nodiscard]] auto
    BuildAccelerationStructure(ResourceHandle accelerationStructure, ResourceHandle scratch,
                               FrameQueueIntent queue = FrameQueueIntent::Compute) -> Result<void>;
    [[nodiscard]] auto UpdateAccelerationStructure(ResourceHandle accelerationStructure,
                                                   ResourceHandle scratch) -> Result<void>;
    [[nodiscard]] auto ReadAccelerationStructure(ResourceHandle accelerationStructure,
                                                 FrameAccessStage stage, FrameQueueIntent queue)
        -> Result<void>;

    // Set the color attachment for the current pass.
    [[nodiscard]] auto SetColorAttachment(ResourceHandle resource, rhi::LoadOp loadOp,
                                          rhi::StoreOp storeOp) -> Result<void>;

    // Set the depth attachment for the current pass.
    [[nodiscard]] auto SetDepthAttachment(ResourceHandle resource, rhi::LoadOp loadOp,
                                          rhi::StoreOp storeOp) -> Result<void>;
    [[nodiscard]] auto SetDepthReadAttachment(ResourceHandle resource, rhi::LoadOp loadOp,
                                              rhi::StoreOp storeOp) -> Result<void>;

    // ── Internal: query declarations after building ────────────
    struct ResourceDeclaration {
        ResourceHandle handle = kInvalidResourceHandle;
        ResourceKind kind = ResourceKind::TransientTexture;
        std::string name;
        TextureDesc desc{};
        BufferDesc bufferDesc{};
        AccelerationStructureResourceDesc accelerationStructureDesc{};
        ScratchBufferLifetime scratchDesc{};
        HistoryResourceDesc historyDesc{};
        rhi::PresentationTargetHandle presentationTarget{};
        rhi::TextureHandle texture{};
        rhi::BufferHandle buffer{};
        rhi::AccelerationStructureHandle accelerationStructure{};
    };

    struct PassOptions {
        bool hasSideEffects = false;
        std::optional<profiler::Owner> owner{};
        std::string displayName{};
        rhi::GpuQueueClass preferredQueue = rhi::GpuQueueClass::Graphics;
        std::function<Result<void>(rhi::QueuePoint)> onSubmitted;
    };

    struct PassDeclaration {
        std::string name;
        PassType type = PassType::Graphics;
        ExecuteCallback execute;
        PassOptions options{};
        profiler::Owner owner = profiler::Owner::Scene;
        std::vector<ResourceUse> uses;
    };

    class OwnerScope final {
      public:
        OwnerScope(Builder& builder, profiler::Owner owner) noexcept;
        ~OwnerScope();
        OwnerScope(const OwnerScope&) = delete;
        auto operator=(const OwnerScope&) -> OwnerScope& = delete;
        OwnerScope(OwnerScope&&) = delete;
        auto operator=(OwnerScope&&) -> OwnerScope& = delete;

      private:
        Builder& builder_;
        profiler::Owner previous_;
    };

    [[nodiscard]] auto WithDefaultOwner(profiler::Owner owner) noexcept -> OwnerScope {
        return OwnerScope(*this, owner);
    }

    class DisplayNameScope final {
      public:
        DisplayNameScope(Builder& builder, std::string_view prefix) noexcept;
        ~DisplayNameScope();
        DisplayNameScope(const DisplayNameScope&) = delete;
        auto operator=(const DisplayNameScope&) -> DisplayNameScope& = delete;

      private:
        Builder& builder_;
        std::string_view previous_;
    };

    // The prefix is borrowed until the scope ends; each registration owns the combined name.
    [[nodiscard]] auto WithDisplayNamePrefix(std::string_view prefix) noexcept -> DisplayNameScope {
        return DisplayNameScope(*this, prefix);
    }

    [[nodiscard]] auto BeginPass(const std::string& name, PassType type, ExecuteCallback execute)
        -> Result<void>;
    [[nodiscard]] auto BeginPass(const std::string& name, PassType type, ExecuteCallback execute,
                                 PassOptions options) -> Result<void>;
    auto GetDeclarations() const -> const std::vector<PassDeclaration>& { return declarations_; }
    void AcquireSubmittedRelease(SubmittedQueueRelease release) {
        releases_.push_back(release);
        Touch();
    }
    [[nodiscard]] auto SubmittedReleases() const noexcept
        -> std::span<const SubmittedQueueRelease> {
        return releases_;
    }
    // Release an imported buffer after its actual last use, for acquisition in a later graph.
    void ExportBufferOwnership(QueueExport outgoing) {
        exports_.push_back(std::move(outgoing));
        Touch();
    }
    [[nodiscard]] auto QueueExports() const noexcept -> std::span<const QueueExport> {
        return exports_;
    }
    auto GetResourceDeclarations() const -> const std::vector<ResourceDeclaration>& {
        return resources_;
    }
    [[nodiscard]] auto GetMutationGeneration() const noexcept -> std::uint64_t {
        return mutationGeneration_;
    }
    [[nodiscard]] auto IsResourceDeclared(ResourceHandle resource) const noexcept -> bool;
    [[nodiscard]] auto FindResourceDeclarationFor(ResourceHandle resource) const noexcept
        -> const ResourceDeclaration*;
    void Reset();

  private:
    [[nodiscard]] auto NextResourceHandle() const noexcept -> ResourceHandle;
    [[nodiscard]] auto FindResourceDeclaration(ResourceHandle resource) const noexcept
        -> const ResourceDeclaration*;
    [[nodiscard]] auto ValidateResourceHandle(ResourceHandle resource, const char* accessKind) const
        -> Result<void>;
    [[nodiscard]] auto ValidateAccess(ResourceHandle resource, rhi::ResourceState state,
                                      const char* accessKind, FrameAccessStage stage,
                                      FrameQueueIntent queue) const -> Result<void>;
    [[nodiscard]] auto ValidateNoPassConflict(const PassDeclaration& pass, ResourceHandle resource,
                                              const char* accessKind) const -> Result<void>;
    void Touch() noexcept { ++mutationGeneration_; }

    Scope scope_{std::make_shared<const Scope::Epoch>()};
    std::vector<PassDeclaration> declarations_;
    std::vector<ResourceDeclaration> resources_;
    std::vector<SubmittedQueueRelease> releases_;
    std::vector<QueueExport> exports_;
    std::uint64_t mutationGeneration_ = 0;
    profiler::Owner defaultOwner_ = profiler::Owner::Scene;
    std::string_view displayNamePrefix_;
};

// ── FrameGraph ───────────────────────────────────────────────────

// FrameGraph compiles builder declarations into an explicit, queryable plan.
// C2 keeps declaration-order execution and does not generate barriers or allocate resources yet.
struct PassTimingMetadata {
    std::string name;
    profiler::Owner owner = profiler::Owner::Scene;
    std::string displayName;
};

// Optional product timing span. Metadata stays paired until the frame slot retires.
struct PassTimestamps {
    rhi::TimestampQueryPoolHandle pool;
    std::uint32_t first = 0;
    std::uint32_t passLimit = 0;
    std::vector<PassTimingMetadata>* passes = nullptr;
    bool* truncated = nullptr;
};

class Graph {
  public:
    Graph() = default;
    ~Graph() = default;

    Graph(const Graph&) = delete;
    auto operator=(const Graph&) -> Graph& = delete;
    Graph(Graph&&) = default;
    auto operator=(Graph&&) -> Graph& = default;

    // Access the builder for resource declarations (use during setup).
    [[nodiscard]] auto GetBuilder() -> Builder& { return builder_; }
    [[nodiscard]] auto GetBuilder() const -> const Builder& { return builder_; }

    // Validate all passes. Returns Err if any pass name is empty or duplicated,
    // or if resource handles are invalid.
    auto Compile(const rhi::QueueTopology& topology = {}) -> Result<void>;

    [[nodiscard]] auto GetCompilePlan() const -> Result<std::reference_wrapper<const CompilePlan>>;
    // Query the compiled graph's live transient-resource demand without exposing alias-plan
    // internals to frame drivers. Demand is measured post-cull, matching the physicalization
    // planner: resources whose only uses were culled do not count. Imported/history-only graphs
    // return false.
    [[nodiscard]] auto RequiresTransientPhysicalization() const -> Result<bool>;
    [[nodiscard]] auto GetLastDebugDump() const noexcept -> const DebugDump& {
        return lastDebugDump_;
    }

    // Execute all passes in order. Stops at the first pass that returns Err.
    // The physicalization parameter maps transient resource handles to real RHI handles;
    // pass an empty Physicalization{} when no transient resources have been
    // physicalized (imported/history resources resolve from the compile plan).
    auto Execute(rhi::Device& device, rhi::CommandList& commandList,
                 const Physicalization& physicalization, PassTimestamps* timestamps = nullptr)
        -> Result<void>;

    // Record one compiled queue batch. Submission and retirement belong to the frame owner.
    auto ExecuteBatch(rhi::Device& device, std::uint32_t batch, rhi::CommandList& commandList,
                      const Physicalization& physicalization, PassTimestamps* timestamps = nullptr)
        -> Result<void>;
    auto NotifyBatchSubmitted(std::uint32_t batch, rhi::QueuePoint point) -> Result<void>;

    // Retain CPU objects borrowed by recorded callbacks until Reset/destruction.
    // GPU resource owners must additionally obey their submission retirement contract.
    [[nodiscard]] auto RetainExecutionOwner(std::shared_ptr<const void> owner) -> Result<void>;

    // Clear all passes (for reuse next frame).
    void Reset();

  private:
    struct CompiledExport {
        Barrier barrier;
        std::uint32_t lastPass = kInvalidPassIndex;
        std::size_t declaration = 0;
    };
    std::vector<CompiledExport> exports_;
    auto RecordPasses(rhi::Device& device, rhi::CommandList& commandList,
                      const Physicalization& physicalization, std::span<const std::uint32_t> passes,
                      const QueueBatch* batch, PassTimestamps* timestamps) -> Result<void>;

    std::vector<std::shared_ptr<const void>> executionOwners_;
    Builder builder_;
    CompilePlan compilePlan_;
    DebugDump lastDebugDump_;
    bool compiled_ = false;
    std::uint64_t compiledBuilderGeneration_ = 0;
};

} // namespace duct::frame_graph
