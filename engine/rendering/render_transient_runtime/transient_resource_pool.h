#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_transient_runtime/gpu_runtime_ledger_sink.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace duct::render_transient_runtime {

class TransientResourcePool;

// Canonical key that identifies a cached pool slot's intended physicalization. Two physicalize
// calls on the same slot with equal keys may reuse the cached backing block + placed resources;
// a mismatch may still reuse compatible native backing. The key carries only data that must stay
// identical for safe reuse — it deliberately excludes lifetime intervals (those bound which slot
// is used, not whether the cached allocation fits the new plan) and per-frame debug names.
struct TransientPlanKey {
    // Identity of the alias group as a sorted member handle set. Two plans with the same members
    // but different group indices still match — group index is per-plan bookkeeping, not a
    // physical property.
    std::vector<frame_graph::ResourceHandle> aliasGroupMembers;
    // Backing compatibility signature.
    rhi::PlacedHeapClass heapClass = rhi::PlacedHeapClass::Unspecified;
    bool dedicated = false;
    bool sharedScratchWorkspace = false;
    std::uint64_t mergedBackingSize = 0;
    std::uint64_t mergedBackingAlignment = 1;
    std::uint32_t mergedCompatibilityKey = 0;
    rhi::GpuMemoryBudgetClass budgetClass = rhi::GpuMemoryBudgetClass::Transient;
    rhi::GpuMemoryDomain domain = rhi::GpuMemoryDomain::TransientFrame;
    // Per-member placed signature. Ordered by aliasGroupMembers. A resize that changes a
    // member's size or offset invalidates reuse. The placed requirement's size/alignment
    // already encode texture dimension/mip/sample differences (those change the allocation
    // footprint), so we round-trip only the placed requirement + FrameGraph record fields — not
    // raw RHI texture desc fields that the compile plan does not expose.
    struct MemberSignature {
        frame_graph::ResourceKind kind = frame_graph::ResourceKind::TransientTexture;
        std::uint64_t placedSize = 0;
        std::uint64_t placedAlignment = 1;
        std::uint64_t backingOffset = 0;
        std::uint32_t compatibilityKey = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t depth = 1;
        std::uint32_t mipLevels = 1;
        std::uint32_t arrayLayers = 1;
        rhi::TextureDimension dimension = rhi::TextureDimension::Texture2D;
        rhi::TextureUsage textureUsage = rhi::TextureUsage::None;
        std::uint32_t samples = 1;
        rhi::Format format = rhi::Format::Undefined;
        std::optional<rhi::TextureOptimizedClearValue> optimizedClearValue = std::nullopt;
        std::uint64_t bufferSize = 0;
        rhi::BufferUsage bufferUsage = rhi::BufferUsage::None;
        rhi::MemoryUsage memoryUsage = rhi::MemoryUsage::GpuOnly;
        auto operator==(const MemberSignature&) const noexcept -> bool = default;
    };
    std::vector<MemberSignature> members;

    [[nodiscard]] auto operator==(const TransientPlanKey& other) const noexcept -> bool;
    [[nodiscard]] auto operator!=(const TransientPlanKey& other) const noexcept -> bool {
        return !(*this == other);
    }
};

// Placed resource cached for one member of a slot entry.
struct TransientPlacedResource {
    frame_graph::ResourceHandle resource = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceKind kind = frame_graph::ResourceKind::TransientTexture;
    rhi::TextureHandle texture{};
    rhi::BufferHandle buffer{};
    // committedState is the state reached by the last successfully submitted use of this
    // physical handle. pendingState is staged by Physicalize and committed only by Submit.
    rhi::ResourceState committedState = rhi::ResourceState::Undefined;
    rhi::ResourceState pendingState = rhi::ResourceState::Undefined;
};

struct TransientResourceFinalState {
    frame_graph::ResourceHandle resource = frame_graph::kInvalidResourceHandle;
    rhi::ResourceState state = rhi::ResourceState::Undefined;
};

struct TransientLedgerRecord {
    frame_graph::ResourceHandle resource = frame_graph::kInvalidResourceHandle;
    gpu_runtime::AllocationHandle allocation{};
};

enum class TransientSlotState : std::uint8_t {
    Empty,
    CachedRetired,
    ActiveFresh,
    ActiveReused,
    SubmittedPending,
    Poisoned,
};

// Cached physical allocation for one frame-in-flight slot.
struct TransientSlotEntry {
    TransientSlotState state = TransientSlotState::Empty;
    std::optional<TransientPlanKey> key{};
    rhi::BackingBlockHandle backingBlock{};
    rhi::BackingBlockDesc backingDesc{};
    TransientBackingCharge backingCharge{};
    std::vector<TransientPlacedResource> placedResources;
    std::vector<TransientLedgerRecord> activeLedgerRecords;
    std::vector<frame_graph::TransientRangeOwner> committedOwners;
    std::vector<frame_graph::TransientRangeOwner> pendingOwners;
    rhi::GpuFrontier submittedUses;
    bool graphicsRetirementObserved = false;
    std::optional<std::weak_ptr<const frame_graph::ScratchWorkspace>> scratchWorkspace;
};

struct TransientFrameSlotEntries {
    std::vector<TransientSlotEntry> entries;
};

// Policy controlling how the pool treats slot reuse.
struct TransientPoolPolicy {
    // When true, slot lookup may reuse a matching cached entry. When false, every physicalize
    // allocates fresh resources (test/probe mode; also the safe default during teardown).
    bool enableReuse = true;
};

// Persistent, cross-frame pool of transient backing blocks and placed resources, sized as a
// per-slot ring of maxFramesInFlight entries. The Forward runtime owns the pool and subscribes it
// to FrameLifecycle for retirement. The pool never owns GPU progress or fence state; it only
// marks its own slot entries reusable when the lifecycle notifies retirement.
class TransientResourcePool final : public render::IFrameRetirementSubscriber {
  public:
    TransientResourcePool() = default;
    ~TransientResourcePool() override;

    TransientResourcePool(const TransientResourcePool&) = delete;
    auto operator=(const TransientResourcePool&) -> TransientResourcePool& = delete;
    TransientResourcePool(TransientResourcePool&&) = delete;
    auto operator=(TransientResourcePool&&) -> TransientResourcePool& = delete;

    // Initialize the slot ring. Must be called once before any Physicalize call. Re-initializing
    // an already-initialized pool with a different slot count is rejected; the caller must Destroy
    // first. Destroying leaked resources is the caller's responsibility (call Destroy before
    // shutdown).
    [[nodiscard]] auto Initialize(std::uint32_t maxFramesInFlight, TransientPoolPolicy policy = {})
        -> Result<void>;

    // Subscribe this pool to a lifecycle's retirement notifications. The lifecycle must outlive
    // the pool, or UnsubscribeFrom must be called first. Idempotent re-subscription to the same
    // lifecycle is rejected; cross-lifecycle subscription is rejected (one pool belongs to one
    // frame timeline).
    [[nodiscard]] auto SubscribeTo(render::FrameLifecycle& lifecycle) -> Result<void>;
    [[nodiscard]] auto UnsubscribeFrom(render::FrameLifecycle& lifecycle) -> Result<void>;

    // Lookup a cached slot entry by key. Returns a pointer to the entry when the key matches and
    // the slot has been retired (inUse == false). A non-null result with inUse == true is a
    // program error (spec invariant: a slot must not be reused before its GPU work retires).
    void CollectRetiredSlot(render::FrameSlot slot, const rhi::Device& device) noexcept;

    [[nodiscard]] auto Lookup(render::FrameSlot slot, const TransientPlanKey& key) const
        -> Result<const TransientSlotEntry*>;

    [[nodiscard]] auto RetiredEntries(render::FrameSlot slot) const
        -> Result<std::span<const TransientSlotEntry>>;

    // Stage a freshly allocated backing block + placed resources into a slot. The pool takes
    // ownership of cached RHI handles and the current frame's ledger handles.
    [[nodiscard]] auto Store(render::FrameSlot slot, TransientPlanKey key,
                             rhi::BackingBlockHandle backingBlock,
                             std::vector<TransientPlacedResource> placedResources,
                             std::vector<TransientLedgerRecord> ledgerRecords,
                             TransientBackingCharge backingCharge = {},
                             std::vector<frame_graph::TransientRangeOwner> finalOwners = {},
                             rhi::BackingBlockDesc backingDesc = {},
                             std::shared_ptr<const frame_graph::ScratchWorkspace> workspace = {})
        -> Result<void>;

    [[nodiscard]] auto BorrowScratchWorkspace(
        render::FrameSlot slot, const std::shared_ptr<const frame_graph::ScratchWorkspace>& lease,
        frame_graph::ResourceHandle resource, const rhi::Device& device) -> Result<void>;
    void ReturnScratchWorkspace(render::FrameSlot slot);
    [[nodiscard]] auto ReleaseExpiredScratchWorkspace(rhi::Device& device,
                                                      ITransientLedgerSink& sink) -> Result<void>;

    // Called only after all new placed children are bound. The old backing remains the owner;
    // obsolete children are detached without releasing the backing itself.
    void Rebind(render::FrameSlot slot, std::size_t entryIndex, TransientPlanKey key,
                std::vector<TransientPlacedResource> placedResources,
                std::vector<TransientLedgerRecord> ledgerRecords,
                std::vector<frame_graph::TransientRangeOwner> previousOwners,
                std::vector<frame_graph::TransientRangeOwner> finalOwners);

    // Mark that a physicalize reused an existing entry without allocating anything new. Cached
    // resources stay owned by the slot; only the current frame ledger records are new.
    [[nodiscard]] auto MarkReused(render::FrameSlot slot, TransientPlanKey key,
                                  std::vector<TransientLedgerRecord>&& ledgerRecords,
                                  std::vector<TransientResourceFinalState> finalStates,
                                  std::vector<frame_graph::TransientRangeOwner> finalOwners = {})
        -> Result<void>;

    [[nodiscard]] auto Submit(render::FrameSlot slot, ITransientLedgerSink& sink,
                              rhi::GpuRetirementToken token) -> Result<void>;

    // Release the RHI backing/placed resources cached in a slot. Used on resize/topology change
    // or shutdown. The slot must NOT be in use (must have been retired or never allocated). The
    // caller supplies the retirement token the ledger should associate with the release.
    [[nodiscard]] auto ReleaseSlotResources(render::FrameSlot slot, rhi::Device& device,
                                            ITransientLedgerSink& sink,
                                            rhi::GpuRetirementToken token) -> Result<void>;

    [[nodiscard]] auto QueueUnusedCachedResources(render::FrameSlot slot,
                                                  std::span<const TransientPlanKey> needed)
        -> Result<std::uint64_t>;
    [[nodiscard]] auto QueuedBackingBytes() const noexcept -> std::uint64_t;

    // Queue an owned, not-yet-stored physicalization group for deferred release. Used by
    // Physicalize rollback when the surrounding RHI presentation batch is still active.
    void QueueOwnedResourcesForRelease(rhi::BackingBlockHandle backingBlock,
                                       std::vector<TransientPlacedResource> placedResources,
                                       std::vector<TransientLedgerRecord> ledgerRecords,
                                       TransientBackingCharge backingCharge,
                                       std::uint64_t capacity = 0);

    // Roll back active slot ownership without issuing RHI destruction. Fresh entries are moved to
    // the deferred-release queue; reused entries release only their never-submitted ledger records
    // and return to CachedRetired.
    [[nodiscard]] auto QueueAbortSlotResourcesForRelease(render::FrameSlot slot,
                                                         ITransientLedgerSink& sink,
                                                         rhi::GpuRetirementToken token)
        -> Result<void>;

    // Destroy everything previously queued by the methods above. The caller must invoke this only
    // after the enclosing RHI presentation batch has submitted or aborted. The supplied token owns
    // ledger retirement; RHI placed resources and backing blocks are destroyed in dependency order.
    [[nodiscard]] auto ReleaseQueuedResources(rhi::Device& device, ITransientLedgerSink& sink,
                                              rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto HasQueuedResources() const noexcept -> bool {
        return !queuedReleases_.empty();
    }

    // Rollback a slot's in-flight (not-yet-submitted) physicalization: destroy the RHI resources
    // this frame created, release ledger records, and reset the slot to everAllocated=false.
    // Reused (pool-cached) resources are NOT destroyed — they stay cached for future frames. The
    // token should be the already-completed token for never-submitted work; product driver obtains
    // it from Device::IssueCompletedRetirementToken.
    [[nodiscard]] auto RetirePartialSubmission(render::FrameSlot slot, rhi::Device& device,
                                               ITransientLedgerSink& sink,
                                               rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto AbortSlotResources(render::FrameSlot slot, rhi::Device& device,
                                          ITransientLedgerSink& sink, rhi::GpuRetirementToken token)
        -> Result<void>;

    // Destroy all slot resources and detach from any lifecycle. Safe to call multiple times.
    // Must be called before the RHI device / GpuRuntime / lifecycle are destroyed.
    void Destroy(rhi::Device& device, ITransientLedgerSink& sink,
                 rhi::GpuRetirementToken alreadyCompletedToken) noexcept;

    [[nodiscard]] auto SlotCount() const noexcept -> std::uint32_t {
        return static_cast<std::uint32_t>(slots_.size());
    }
    [[nodiscard]] auto Policy() const noexcept -> TransientPoolPolicy { return policy_; }

    // Test/diagnostic accessors. Not for product code paths.
    [[nodiscard]] auto SlotState(render::FrameSlot slot) const
        -> Result<std::pair<bool, bool>>; // {inUse, everAllocated}

  private:
    // IFrameRetirementSubscriber: lifecycle pushes slot retirement. Backing/placed resources stay
    // cached for reuse; ledger records are released by Submit or by explicit teardown/abort.
    void OnFrameSlotRetired(render::FrameSlot slot, render::FrameSerial serial) override;
    void OnFrameSlotCanceled(render::FrameSlot slot, render::FrameSerial serial) override;

    [[nodiscard]] auto ValidateSlot(render::FrameSlot slot) const noexcept -> bool;
    [[nodiscard]] static auto IsActiveState(TransientSlotState state) noexcept -> bool;
    [[nodiscard]] auto FindEntry(render::FrameSlot slot, const TransientPlanKey& key)
        -> TransientSlotEntry*;
    [[nodiscard]] auto FindEntry(render::FrameSlot slot, const TransientPlanKey& key) const
        -> const TransientSlotEntry*;
    [[nodiscard]] auto ReleaseActiveLedgerRecords(TransientSlotEntry& entry,
                                                  ITransientLedgerSink& sink,
                                                  rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto ReleaseEntryResources(TransientSlotEntry& entry, rhi::Device& device,
                                             ITransientLedgerSink& sink,
                                             rhi::GpuRetirementToken token) -> Result<void>;

    std::uint32_t maxFramesInFlight_ = 0;
    TransientPoolPolicy policy_{};
    std::vector<TransientFrameSlotEntries> slots_;
    std::vector<TransientSlotEntry> queuedReleases_;
    TransientSlotEntry scratchWorkspace_;
    std::optional<render::FrameSlot> borrowedScratchSlot_;
    render::FrameLifecycle* subscribedLifecycle_ = nullptr;
    bool destroying_ = false;
};

} // namespace duct::render_transient_runtime
