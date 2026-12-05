#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace duct::frame_graph {

class Builder;

// Opaque declaration-scope identity. Copies keep the epoch identity alive, not graph resources.
class Scope {
  public:
    Scope() = default;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return epoch_ != nullptr; }
    auto operator==(const Scope&) const noexcept -> bool = default;

  private:
    struct Epoch {};
    explicit Scope(std::shared_ptr<const Epoch> epoch) : epoch_(std::move(epoch)) {}
    std::shared_ptr<const Epoch> epoch_;
    friend class Builder;
};

enum class PassType : std::uint8_t {
    Graphics,
    Compute,
    Copy,
};

using ResourceHandle = std::uint32_t;
using FrameResourceId = ResourceHandle;
constexpr ResourceHandle kInvalidResourceHandle = 0xFFFFFFFF;
constexpr std::uint32_t kInvalidPassIndex = 0xFFFFFFFF;
constexpr std::uint32_t kInvalidFrameSlot = 0xFFFFFFFF;
constexpr std::uint32_t kInvalidResourceIndex = 0xFFFFFFFF;

enum class FrameAccessIntent : std::uint8_t {
    Read,
    Write,
    ReadWrite,
};

enum class FrameAccessStage : std::uint8_t {
    Unknown,
    VertexShader,
    FragmentShader,
    ComputeShader,
    ColorAttachment,
    DepthStencilAttachment,
    Transfer,
    AccelerationStructureBuild,
    VertexAndFragmentShader,
};

// Attachment, transfer, and unknown stages map to fragment. Only a real shader stage selects
// vertex or compute.
[[nodiscard]] auto ShaderReadStagesFor(FrameAccessStage stage) noexcept -> rhi::ShaderStageMask;

enum class FrameQueueIntent : std::uint8_t {
    Unknown,
    Graphics,
    Compute,
    Copy,
};

enum class ImportedResourceOwnership : std::uint8_t {
    Unknown,
    PresentationTarget,
    ExternalOwner,
};

enum class FrameResourceLifetime : std::uint8_t {
    Transient,
    ImportedPersistent,
    ImportedCurrentFrame,
    HistoryPersistent,
    Scratch,
};

enum class TransientInitializationPolicy : std::uint8_t {
    // No first-use initialization proof. Required to be Uninitialized only when the resource is
    // NOT aliasing a reused backing range. Aliasing a reused range requires FullOverwrite, Clear
    // or Discard — enforced by the physicalization planner, not by Compile().
    Uninitialized,
    // The first use of this resource fully overwrites every byte of its backing range (e.g. a
    // color attachment with LoadOp::Clear, or a full copy/write). Safe to alias a reused range.
    FullOverwrite,
    // The first use clears the backing range via a Clear pass. Safe to alias a reused range.
    Clear,
    // The first use declares the backing range content is discarded (LoadOp::DontCare on every
    // aspect). Safe to alias a reused range.
    Discard,
};

enum class FrameOutputKind : std::uint8_t {
    None,
    PresentationTarget,
    Viewport,
    Offscreen,
    Capture,
};

enum class FrameOutputPolicy : std::uint8_t {
    None,
    DirectPresent,
    SameFrame,
    OneFrameLatencyViewport,
};

struct TextureDesc {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // Full RHI texture dimension fields. These flow into the physicalize step's
    // rhi::TextureDesc (PlacedTextureDesc.texture) and into the TransientResourcePool reuse
    // key. They must be present at the FrameGraph layer so placed-resource allocation and
    // cross-frame reuse see the real RHI contract, not a width/height/format subset.
    std::uint32_t depth = 1;
    std::uint32_t mipLevels = 1;
    std::uint32_t arrayLayers = 1;
    rhi::TextureDimension dimension = rhi::TextureDimension::Texture2D;
    rhi::TextureUsage usage = rhi::TextureUsage::None;
    std::uint32_t samples = 1;
    rhi::Format format = rhi::Format::Undefined;
    // Creation-time attachment clear metadata is part of the physical resource contract. It must
    // survive compilation and participate in transient-pool reuse compatibility.
    std::optional<rhi::TextureOptimizedClearValue> optimizedClearValue = std::nullopt;
    rhi::ResourceState initialState = rhi::ResourceState::Undefined;
    // Explicit proof that a newly-created imported texture has no readable contents and its
    // first use fully overwrites it. This permits the first barrier to start at Undefined.
    bool discardContentsBeforeFirstWrite = false;
    const char* debugName = nullptr;
    ImportedResourceOwnership importedOwnership = ImportedResourceOwnership::Unknown;
    FrameResourceLifetime lifetime = FrameResourceLifetime::Transient;
    // A private persistent external import can leave both fields None to keep its last use state.
    FrameOutputKind outputKind = FrameOutputKind::None;
    FrameOutputPolicy outputPolicy = FrameOutputPolicy::None;
    std::uint64_t frameSerial = 0;
    std::uint32_t frameSlot = kInvalidFrameSlot;
    std::uint64_t extentSerial = 0;
    std::uint64_t lastProducedFrameSerial = 0;
    std::uint64_t lastProducedExtentSerial = 0;
    // Imported ShaderRead layout alone does not identify the producer's visibility scope.
    rhi::ShaderStageMask initialShaderReadStages = rhi::ShaderStageMask::Fragment;
    // None preserves the existing output policy; explicit exports name their next readers.
    rhi::ShaderStageMask finalShaderReadStages = rhi::ShaderStageMask::None;
};

namespace detail {
[[nodiscard]] inline auto ValidateVolumeTextureDesc(const TextureDesc& desc) -> Result<void> {
    return rhi::Validate(rhi::TextureDesc{.width = desc.width,
                                          .height = desc.height,
                                          .depth = desc.depth,
                                          .mipLevels = desc.mipLevels,
                                          .arrayLayers = desc.arrayLayers,
                                          .format = desc.format,
                                          .dimension = desc.dimension,
                                          .usage = desc.usage,
                                          .samples = desc.samples,
                                          .optimizedClearValue = desc.optimizedClearValue});
}
} // namespace detail

struct BufferDesc {
    std::uint64_t sizeBytes = 0;
    rhi::BufferUsage usage = rhi::BufferUsage::None;
    rhi::MemoryUsage memoryUsage = rhi::MemoryUsage::GpuOnly;
    rhi::ResourceState initialState = rhi::ResourceState::Undefined;
    const char* debugName = nullptr;
    ImportedResourceOwnership importedOwnership = ImportedResourceOwnership::Unknown;
    FrameResourceLifetime lifetime = FrameResourceLifetime::Transient;
    std::uint64_t frameSerial = 0;
    std::uint32_t frameSlot = kInvalidFrameSlot;
    // Explicit owner state after this graph; Undefined leaves the last access unchanged.
    rhi::ResourceState finalState = rhi::ResourceState::Undefined;
    rhi::ShaderStageMask initialShaderReadStages = rhi::ShaderStageMask::Fragment;
    bool concurrentQueueRead = false;
};

struct AccelerationStructureResourceDesc {
    std::uint64_t sizeBytes = 0;
    const char* debugName = nullptr;
    rhi::ResourceState initialState = rhi::ResourceState::Undefined;
    rhi::ShaderStageMask initialReadStages = rhi::ShaderStageMask::None;
};

// The bake owns the lease identity, not its native allocation. Graphs borrow it.
struct ScratchWorkspace {
    const std::uint64_t capacityBytes;
};

struct ScratchBufferLifetime {
    std::uint64_t sizeBytes = 0;
    const char* debugName = nullptr;
    std::weak_ptr<const ScratchWorkspace> workspace{};
};

enum class ResourceKind : std::uint8_t {
    ImportedPresentationTarget,
    ImportedTexture,
    TransientTexture,
    ImportedBuffer,
    TransientBuffer,
    HistoryTexture,
    HistoryBuffer,
    AccelerationStructure,
    ScratchBuffer,
};

enum class UseKind : std::uint8_t {
    Read,
    Write,
    ColorAttachment,
    DepthAttachment,
    DepthReadAttachment,
    AccelerationStructureBuild,
    AccelerationStructureUpdate,
    AccelerationStructureRead,
    ReadWrite,
};

struct HistoryResourceDesc {
    bool initialized = false;
    // A resource without readable contents can still have a concrete state, e.g. D3D12 Common.
    rhi::ResourceState initialState = rhi::ResourceState::Undefined;
    std::uint64_t lastProducedFrameSerial = 0;
    std::uint64_t lastProducedExtentSerial = 0;
};

struct ResourceUse {
    ResourceHandle resource = kInvalidResourceHandle;
    rhi::ResourceState state = rhi::ResourceState::Undefined;
    UseKind kind = UseKind::Read;
    FrameAccessIntent intent = FrameAccessIntent::Read;
    FrameAccessStage stage = FrameAccessStage::Unknown;
    FrameQueueIntent queue = FrameQueueIntent::Unknown;
    rhi::LoadOp loadOp = rhi::LoadOp::DontCare;
    rhi::StoreOp storeOp = rhi::StoreOp::DontCare;
    ResourceHandle scratch = kInvalidResourceHandle;
    bool fullOverwrite = false;
};

enum class PassCullReason : std::uint8_t {
    NotCulled,
    UsedOutput,
    ImportedOutput,
    PresentOutput,
    ExplicitSideEffect,
    UnusedOutputs,
};

struct PassCullingDiagnostic {
    std::uint32_t passIndex = kInvalidPassIndex;
    PassCullReason reason = PassCullReason::NotCulled;
    std::string message;
};

struct PassRecord {
    std::uint32_t passIndex = kInvalidPassIndex;
    std::uint32_t declarationIndex = kInvalidPassIndex;
    std::string name;
    PassType type = PassType::Graphics;
    rhi::GpuQueueClass preferredQueue = rhi::GpuQueueClass::Graphics;
    rhi::GpuQueueClass executionQueue = rhi::GpuQueueClass::Graphics;
    bool hasSideEffects = false;
    bool culled = false;
    std::vector<ResourceUse> uses;
};

struct ResourceLifetimeInterval {
    std::uint32_t firstUsePassIndex = kInvalidPassIndex;
    std::uint32_t lastUsePassIndex = kInvalidPassIndex;

    auto operator==(const ResourceLifetimeInterval&) const noexcept -> bool = default;
};

struct ResourceRecord {
    ResourceHandle handle = kInvalidResourceHandle;
    ResourceKind kind = ResourceKind::TransientTexture;
    std::string name;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // Full RHI texture dimension fields, mirrored from TextureDesc. Physicalize and the
    // transient pool read them to construct the real rhi::TextureDesc and to compute a stable
    // cross-frame reuse signature.
    std::uint32_t depth = 1;
    std::uint32_t mipLevels = 1;
    std::uint32_t arrayLayers = 1;
    rhi::TextureDimension dimension = rhi::TextureDimension::Texture2D;
    rhi::TextureUsage textureUsage = rhi::TextureUsage::None;
    std::uint32_t samples = 1;
    rhi::Format format = rhi::Format::Undefined;
    std::optional<rhi::TextureOptimizedClearValue> optimizedClearValue = std::nullopt;
    rhi::PresentationTargetHandle presentationTarget{};
    rhi::TextureHandle texture{};
    rhi::BufferHandle buffer{};
    rhi::AccelerationStructureHandle accelerationStructure{};
    std::uint64_t sizeBytes = 0;
    rhi::BufferUsage bufferUsage = rhi::BufferUsage::None;
    rhi::MemoryUsage memoryUsage = rhi::MemoryUsage::GpuOnly;
    ImportedResourceOwnership importedOwnership = ImportedResourceOwnership::Unknown;
    FrameResourceLifetime lifetime = FrameResourceLifetime::Transient;
    FrameOutputKind outputKind = FrameOutputKind::None;
    FrameOutputPolicy outputPolicy = FrameOutputPolicy::None;
    std::uint64_t frameSerial = 0;
    std::uint32_t frameSlot = kInvalidFrameSlot;
    std::uint64_t extentSerial = 0;
    std::uint64_t lastProducedFrameSerial = 0;
    std::uint64_t lastProducedExtentSerial = 0;
    std::uint32_t firstWriterPassIndex = kInvalidPassIndex;
    std::uint32_t lastReaderPassIndex = kInvalidPassIndex;
    rhi::ResourceState initialState = rhi::ResourceState::Undefined;
    rhi::ResourceState finalState = rhi::ResourceState::Undefined;
    rhi::ShaderStageMask initialShaderReadStages = rhi::ShaderStageMask::Fragment;
    rhi::ShaderStageMask finalShaderReadStages = rhi::ShaderStageMask::None;
    ResourceLifetimeInterval lifetimeInterval{};
    ResourceHandle scratchFor = kInvalidResourceHandle;
    std::weak_ptr<const ScratchWorkspace> scratchWorkspace{};
    bool historyInitialized = false;
    bool concurrentQueueRead = false;
    std::uint64_t historyLastProducedFrameSerial = 0;
    std::uint64_t historyLastProducedExtentSerial = 0;
};

struct Barrier {
    ResourceHandle resource = kInvalidResourceHandle;
    std::uint32_t beforePassIndex = kInvalidPassIndex;
    rhi::ResourceState srcState = rhi::ResourceState::Undefined;
    rhi::ResourceState dstState = rhi::ResourceState::Undefined;
    // Stages that read this resource while it stayed in ShaderRead, up to this barrier.
    // Fragment when the source state is not a shader read.
    rhi::ShaderStageMask srcShaderReadStages = rhi::ShaderStageMask::Fragment;
    rhi::ShaderStageMask dstShaderReadStages = rhi::ShaderStageMask::Fragment;
    FrameQueueIntent srcQueue = FrameQueueIntent::Unknown;
    FrameQueueIntent dstQueue = FrameQueueIntent::Unknown;
    std::string reason;
};

struct QueueSyncPoint {
    ResourceHandle resource = kInvalidResourceHandle;
    std::uint32_t afterPassIndex = kInvalidPassIndex;
    std::uint32_t beforePassIndex = kInvalidPassIndex;
    std::uint32_t producerBatch = kInvalidPassIndex;
    std::uint32_t consumerBatch = kInvalidPassIndex;
    FrameQueueIntent srcQueue = FrameQueueIntent::Unknown;
    FrameQueueIntent dstQueue = FrameQueueIntent::Unknown;
    rhi::ResourceState before = rhi::ResourceState::Undefined;
    rhi::ResourceState after = rhi::ResourceState::Undefined;
    bool exclusiveHandoff = false;
};

struct QueueBatch {
    std::uint32_t batchId = kInvalidPassIndex;
    rhi::GpuQueueClass queue = rhi::GpuQueueClass::Graphics;
    std::vector<std::uint32_t> passes;
    std::vector<std::uint32_t> predecessors;
    // Greatest causally preceding batch on each lane (kInvalidPassIndex when absent).
    std::array<std::uint32_t, rhi::kGpuQueueCount> precedesThrough{};
    // Later lists are recorded before earlier batches are submitted. D3D12 uses the planned
    // predecessor state for resources carried between lists on the same actual lane.
    std::vector<Barrier> sameQueueEntries;
};

struct QueueResourceUse {
    ResourceHandle resource = kInvalidResourceHandle;
    std::array<ResourceLifetimeInterval, rhi::kGpuQueueCount> ranges{};
    std::uint32_t lastPass = kInvalidPassIndex;
    rhi::GpuQueueClass finalOwner = rhi::GpuQueueClass::Graphics;
    rhi::ResourceState finalState = rhi::ResourceState::Undefined;
};

struct QueuePlan {
    // Empty batches means the complete graph runs down the original Graphics path.
    std::vector<QueueBatch> batches;
    std::vector<std::uint32_t> passBatches;
    std::vector<QueueResourceUse> resources;
    std::vector<QueueSyncPoint> syncPoints;
};

struct ExecutionPlan {
    std::vector<std::uint32_t> passes;
};

struct TransientAllocation {
    ResourceHandle resource = kInvalidResourceHandle;
    std::uint32_t allocationIndex = 0;
    ResourceLifetimeInterval lifetimeInterval{};
    bool aliasesPhysicalMemory = false;

    // Logical physicalization fields. Populated by the physicalization planner (device-read-only),
    // not by Compile(). These describe the intended backing layout without holding any device
    // handle — physical Texture/Buffer handles live in Physicalization (created later by
    // the pool-backed Physicalize step).
    std::uint32_t aliasGroupIndex = kInvalidResourceIndex;
    std::uint64_t backingBlockSize = 0;
    std::uint64_t backingBlockAlignment = 0;
    std::uint64_t backingBlockOffset = 0;
    ResourceKind placedResourceKind = ResourceKind::TransientTexture;
    rhi::GpuMemoryBudgetClass budgetClass = rhi::GpuMemoryBudgetClass::Transient;
    TransientInitializationPolicy initializationPolicy =
        TransientInitializationPolicy::Uninitialized;
    // Opaque compatibility token from Device::MergePlacedRequirements. FrameGraph round-trips
    // it for backing block allocation; it never interprets the bits.
    std::uint32_t compatibilityKey = 0;
};

struct PlacedResourceRequirement {
    ResourceHandle resource = kInvalidResourceHandle;
    ResourceKind kind = ResourceKind::TransientTexture;
    rhi::PlacedResourceRequirements requirements{};
    ResourceLifetimeInterval lifetimeInterval{};
    TransientInitializationPolicy initializationPolicy =
        TransientInitializationPolicy::Uninitialized;
    rhi::TextureDesc textureDesc{};
    rhi::BufferDesc bufferDesc{};
    std::string debugName;
    std::uint64_t scratchRequestedBytes = 0;
    std::uint64_t scratchWorkspaceCapacity = 0;
};

struct TransientPlacement {
    ResourceHandle resource = kInvalidResourceHandle;
    std::uint32_t blockIndex = kInvalidResourceIndex;
    std::uint64_t offset = 0;
    std::uint64_t requiredSize = 0;
    std::uint64_t requiredAlignment = 1;
    TransientInitializationPolicy initPolicy = TransientInitializationPolicy::Uninitialized;
    bool aliasesPhysicalMemory = false;
};

struct TransientRangeOwner {
    ResourceHandle resource = kInvalidResourceHandle;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
};

// Canonical key that identifies a cached pool slot's intended physicalization. Two physicalize
// calls on the same slot with equal keys may reuse the cached backing block + placed resources;
// a mismatch may still reuse compatible native backing. The key carries only data that must stay
// identical for safe reuse — it deliberately excludes lifetime intervals (those bound which slot
// is used, not whether the cached allocation fits the new plan) and per-frame debug names.
struct TransientPlanKey {
    // Identity of the alias group as a sorted member handle set. Two plans with the same members
    // but different group indices still match — group index is per-plan bookkeeping, not a
    // physical property.
    std::vector<ResourceHandle> aliasGroupMembers;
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
        ResourceKind kind = ResourceKind::TransientTexture;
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

    [[nodiscard]] auto operator==(const TransientPlanKey& other) const noexcept -> bool = default;
};

struct PhysicalBlockMemberIndices {
    std::size_t placement = 0;
    std::size_t requirement = 0;
};

struct PhysicalBlockPlan {
    std::uint32_t blockIndex = 0;
    std::uint64_t capacity = 0;
    rhi::MergedBackingRequirement requirements;
    // Sorted by resource handle. Indices and key signatures use the same order.
    std::vector<ResourceHandle> members;
    std::vector<PhysicalBlockMemberIndices> memberIndices;
    TransientPlanKey key;
    std::vector<TransientRangeOwner> firstOwners;
    std::vector<TransientRangeOwner> lastOwners;
    const char* rejectionReason = nullptr;
    bool sharedScratchWorkspace = false;
};

struct AliasHandoff {
    std::vector<ResourceHandle> beforeResources;
    ResourceHandle afterResource = kInvalidResourceHandle;
    std::uint32_t blockIndex = kInvalidResourceIndex;
    std::uint64_t overlapOffset = 0;
    std::uint64_t overlapSize = 0;
    std::uint32_t activationPass = kInvalidPassIndex;
};

enum class AliasPolicy : std::uint8_t {
    // Compile() default. Compile is pure CPU and cannot query device capabilities or budget, so it
    // cannot enable physical aliasing. Every transient resource with a post-cull live use gets a
    // sole-occupant allocation.
    ConservativeNoReuse,
    // A physicalization planner examined device capabilities and/or budget and decided aliasing
    // must stay disabled for this frame (e.g. budget pressure too high, or aliasing disabled by
    // policy).
    AliasDisabledByCapabilityOrBudget,
    // A physicalization planner examined device capabilities, budget and lifetime intervals and
    // produced alias groups that reuse backing ranges where safe.
    PhysicalAliasingEnabled,
};

struct AliasPlan {
    AliasPolicy policy = AliasPolicy::ConservativeNoReuse;
    std::string policyReason;
    std::vector<TransientAllocation> allocations;
};

struct AccelerationStructureBarrier {
    ResourceHandle resource = kInvalidResourceHandle;
    ResourceHandle scratch = kInvalidResourceHandle;
    std::uint32_t buildPassIndex = kInvalidPassIndex;
    std::uint32_t readPassIndex = kInvalidPassIndex;
};

struct DebugDump {
    std::string text;
};

struct CompilePlan {
    std::vector<PassRecord> passes;
    std::vector<ResourceRecord> resources;
    std::vector<std::uint32_t> resourceIndexByHandle;
    ExecutionPlan execution;
    QueuePlan queuePlan;
    AliasPlan aliasPlan;
    std::vector<Barrier> barriers;
    std::vector<AccelerationStructureBarrier> accelerationStructureBarriers;
    std::vector<PassCullingDiagnostic> culling;
    DebugDump debugDump;
};

struct PhysicalizationPlan;
// Supply the actual device plan when available; the compile plan only describes conservative
// allocations and cannot contain device merge rejections.
[[nodiscard]] auto BuildDebugDump(const CompilePlan& plan, const std::string& failureReason = {},
                                  const PhysicalizationPlan* physicalization = nullptr)
    -> DebugDump;

[[nodiscard]] auto BuildCompilePlan(const Builder& builder, const rhi::QueueTopology& topology = {})
    -> Result<CompilePlan>;
[[nodiscard]] auto HappensBefore(const QueuePlan& plan, std::uint32_t before, std::uint32_t after)
    -> bool;
[[nodiscard]] auto FindResourceRecord(CompilePlan& plan, ResourceHandle resource)
    -> ResourceRecord*;
[[nodiscard]] auto FindResourceRecord(const CompilePlan& plan, ResourceHandle resource)
    -> const ResourceRecord*;

[[nodiscard]] auto GetReads(const PassRecord& pass) -> std::vector<ResourceUse>;
[[nodiscard]] auto GetWrites(const PassRecord& pass) -> std::vector<ResourceUse>;
[[nodiscard]] auto GetColorAttachments(const PassRecord& pass) -> std::vector<ResourceUse>;
[[nodiscard]] auto GetDepthAttachments(const PassRecord& pass) -> std::vector<ResourceUse>;
// Query resource uses in the live execution plan. Culled passes are intentionally ignored so
// post-cull lifetime and physicalization decisions cannot be extended by dead work.
[[nodiscard]] auto FindFirstUse(const CompilePlan& plan, ResourceHandle resource)
    -> const ResourceUse*;
[[nodiscard]] auto FindLastUse(const CompilePlan& plan, ResourceHandle resource)
    -> const ResourceUse*;

// ── Physicalization planning (device-read-only, no GPU resources created) ──

// Explicit transient budget and aliasing policy for the physicalization planner.
// Actual RHI allocation failures remain authoritative even when this budget admits the plan.
struct TransientBudgetInput {
    // Hard ceiling on total transient backing bytes the planner may reserve. Zero means
    // not configured (planner will not reject on byte count alone; RHI allocation failure is
    // authoritative).
    std::uint64_t transientBudgetBytes = 0;
    // When false, the planner produces sole-occupant allocations (no alias reuse) regardless of
    // device capability. When true, the planner queries the device and forms alias groups.
    bool enableAliasing = true;
    const char* debugNamePrefix = nullptr;
    bool packOffsets = true;
};

struct TransientMemoryDiagnostics {
    std::uint64_t sampleRevision = 0;
    std::optional<std::uint64_t> growthBudgetBytes = std::nullopt;
    std::uint64_t requiredBackingBytes = 0;
    std::uint64_t reusedBackingBytes = 0;
    std::uint64_t newBackingBytes = 0;
    std::uint64_t trimmedCachedBytes = 0;
    std::uint64_t logicalRequirementBytes = 0;
    std::uint64_t plannedBlockBytes = 0;
    std::uint64_t occupiedUnionBytes = 0;
    std::uint64_t freshBlockBytes = 0;
    std::uint64_t reusedBlockBytes = 0;
    std::uint64_t retiringBlockBytes = 0;
    std::uint64_t scratchRequestedBytes = 0;
    std::uint64_t scratchPeakPhysicalGrowthBytes = 0;
    std::size_t plannedBlockCount = 0;
    std::size_t placedCount = 0;
    std::size_t aliasHandoffCount = 0;
    std::size_t planCacheHitCount = 0;
    std::size_t planRebuildCount = 0;
    std::size_t nativeRequirementQueryCount = 0;
    std::size_t finalStateBarrierVisits = 0;

    [[nodiscard]] auto TimeReusedBytes() const noexcept -> std::uint64_t {
        return logicalRequirementBytes - occupiedUnionBytes;
    }
    [[nodiscard]] auto BlockHoleBytes() const noexcept -> std::uint64_t {
        return plannedBlockBytes - occupiedUnionBytes;
    }
    [[nodiscard]] auto NetOccupancyRatio() const noexcept -> std::optional<double> {
        if (logicalRequirementBytes == 0)
            return std::nullopt;
        return static_cast<double>(plannedBlockBytes) /
               static_cast<double>(logicalRequirementBytes);
    }
    [[nodiscard]] auto NetSavingsRatio() const noexcept -> std::optional<double> {
        if (const auto occupancy = NetOccupancyRatio())
            return 1.0 - *occupancy;
        return std::nullopt;
    }
};

// Result of BuildPhysicalizationPlan. Describes alias groups, per-resource backing layout and
// aliasing-barrier hazards WITHOUT creating any GPU resource. Physical Texture/Buffer handles are
// materialized later by the pool-backed Physicalize step into a separate Physicalization
// object. This plan is immutable once produced.
struct PhysicalizationPlan {
    AliasPolicy policy = AliasPolicy::ConservativeNoReuse;
    std::string policyReason;
    std::vector<PhysicalBlockPlan> blocks;
    std::vector<TransientPlacement> placements;
    std::vector<AliasHandoff> handoffs;
    std::uint64_t logicalBytes = 0;
    std::uint64_t backingBytes = 0;
    std::uint64_t occupiedBytes = 0;
    std::uint64_t zeroOffsetReferenceBytes = 0;
    std::uint64_t scratchRequestedBytes = 0;
    ResourceHandle sharedScratchResource = kInvalidResourceHandle;
    std::size_t additionalRequirementQueries = 0;
    std::vector<PlacedResourceRequirement> placedResourceRequirements;
};

} // namespace duct::frame_graph
