#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace duct::frame_graph {

class FrameGraphBuilder;

// Opaque declaration-scope identity. Copies keep the epoch identity alive, not graph resources.
class FrameGraphScope {
  public:
    FrameGraphScope() = default;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return epoch_ != nullptr; }
    auto operator==(const FrameGraphScope&) const noexcept -> bool = default;

  private:
    struct Epoch {};
    explicit FrameGraphScope(std::shared_ptr<const Epoch> epoch) : epoch_(std::move(epoch)) {}
    std::shared_ptr<const Epoch> epoch_;
    friend class FrameGraphBuilder;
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
};

enum class FrameAccessStage : std::uint8_t {
    Unknown,
    VertexShader,
    FragmentShader,
    ComputeShader,
    ColorAttachment,
    DepthStencilAttachment,
    Transfer,
};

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

enum class FrameGraphTransientInitializationPolicy : std::uint8_t {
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

enum class FrameGraphValidationErrorCode : std::uint8_t {
    UndeclaredResource,
    ConflictingDeclaration,
    InvalidImportedOwnership,
    InvalidExtent,
    InvalidOutputPolicy,
    StaleOutput,
    MissingAccessIntent,
    ReadBeforeWrite,
    MissingFinalState,
    QueueHazard,
    InvalidScratchLifetime,
};

struct FrameGraphValidationError {
    FrameGraphValidationErrorCode code = FrameGraphValidationErrorCode::UndeclaredResource;
    ResourceHandle resource = kInvalidResourceHandle;
    std::string passName;
    std::string message;
};

struct FrameGraphTextureDesc {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // Full RHI texture dimension fields. These flow into the physicalize step's
    // rhi::TextureDesc (RhiPlacedTextureDesc.texture) and into the TransientResourcePool reuse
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
    FrameOutputKind outputKind = FrameOutputKind::None;
    FrameOutputPolicy outputPolicy = FrameOutputPolicy::None;
    std::uint64_t frameSerial = 0;
    std::uint32_t frameSlot = kInvalidFrameSlot;
    std::uint64_t extentSerial = 0;
    std::uint64_t lastProducedFrameSerial = 0;
    std::uint64_t lastProducedExtentSerial = 0;
};

using FrameTextureDesc = FrameGraphTextureDesc;

struct FrameGraphBufferDesc {
    std::uint64_t sizeBytes = 0;
    rhi::BufferUsage usage = rhi::BufferUsage::None;
    rhi::MemoryUsage memoryUsage = rhi::MemoryUsage::GpuOnly;
    rhi::ResourceState initialState = rhi::ResourceState::Undefined;
    const char* debugName = nullptr;
    ImportedResourceOwnership importedOwnership = ImportedResourceOwnership::Unknown;
    FrameResourceLifetime lifetime = FrameResourceLifetime::Transient;
    std::uint64_t frameSerial = 0;
    std::uint32_t frameSlot = kInvalidFrameSlot;
};

using FrameBufferDesc = FrameGraphBufferDesc;

struct AccelerationStructureResourceDesc {
    std::uint64_t sizeBytes = 0;
    const char* debugName = nullptr;
};

struct ScratchBufferLifetime {
    std::uint64_t sizeBytes = 0;
    const char* debugName = nullptr;
};

enum class FrameGraphResourceKind : std::uint8_t {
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

enum class FrameGraphUseKind : std::uint8_t {
    Read,
    Write,
    ColorAttachment,
    DepthAttachment,
    DepthReadAttachment,
    AccelerationStructureBuild,
    AccelerationStructureUpdate,
    AccelerationStructureRead,
};

enum class FrameResourceState : std::uint16_t {
    Undefined,
    Common,
    Present,
    CopySrc,
    CopyDst,
    VertexBuffer,
    IndexBuffer,
    UniformBuffer,
    ShaderRead,
    ShaderWrite,
    ColorAttachment,
    DepthWrite,
    DepthRead,
    ResolveSrc,
    ResolveDst,
    AccelerationStructureBuild,
    AccelerationStructureRead,
    Scratch,
};

struct HistoryResourceDesc {
    bool initialized = false;
    FrameResourceState initialState = FrameResourceState::Common;
    std::uint64_t lastProducedFrameSerial = 0;
    std::uint64_t lastProducedExtentSerial = 0;
};

struct FrameGraphResourceUse {
    ResourceHandle resource = kInvalidResourceHandle;
    FrameResourceState state = FrameResourceState::Undefined;
    FrameGraphUseKind kind = FrameGraphUseKind::Read;
    FrameAccessIntent intent = FrameAccessIntent::Read;
    FrameAccessStage stage = FrameAccessStage::Unknown;
    FrameQueueIntent queue = FrameQueueIntent::Unknown;
    rhi::LoadOp loadOp = rhi::LoadOp::DontCare;
    rhi::StoreOp storeOp = rhi::StoreOp::DontCare;
    ResourceHandle scratch = kInvalidResourceHandle;
};

enum class FrameGraphPassCullReason : std::uint8_t {
    NotCulled,
    UsedOutput,
    ImportedOutput,
    PresentOutput,
    ExplicitSideEffect,
    UnusedOutputs,
};

struct FrameGraphPassCullingDiagnostic {
    std::uint32_t passIndex = kInvalidPassIndex;
    FrameGraphPassCullReason reason = FrameGraphPassCullReason::NotCulled;
    std::string message;
};

struct FrameGraphPassRecord {
    std::uint32_t passIndex = kInvalidPassIndex;
    std::uint32_t declarationIndex = kInvalidPassIndex;
    std::string name;
    PassType type = PassType::Graphics;
    bool hasSideEffects = false;
    bool culled = false;
    std::vector<FrameGraphResourceUse> uses;
};

struct FrameGraphResourceLifetimeInterval {
    std::uint32_t firstUsePassIndex = kInvalidPassIndex;
    std::uint32_t lastUsePassIndex = kInvalidPassIndex;
};

struct FrameGraphResourceRecord {
    ResourceHandle handle = kInvalidResourceHandle;
    FrameGraphResourceKind kind = FrameGraphResourceKind::TransientTexture;
    std::string name;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // Full RHI texture dimension fields, mirrored from FrameGraphTextureDesc. Physicalize and the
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
    FrameResourceState initialState = FrameResourceState::Undefined;
    FrameResourceState finalState = FrameResourceState::Undefined;
    FrameGraphResourceLifetimeInterval lifetimeInterval{};
    ResourceHandle scratchFor = kInvalidResourceHandle;
    bool historyInitialized = false;
    std::uint64_t historyLastProducedFrameSerial = 0;
    std::uint64_t historyLastProducedExtentSerial = 0;
};

struct FrameGraphBarrier {
    ResourceHandle resource = kInvalidResourceHandle;
    std::uint32_t beforePassIndex = kInvalidPassIndex;
    FrameResourceState srcState = FrameResourceState::Undefined;
    FrameResourceState dstState = FrameResourceState::Undefined;
    FrameQueueIntent srcQueue = FrameQueueIntent::Unknown;
    FrameQueueIntent dstQueue = FrameQueueIntent::Unknown;
    std::string reason;
};

struct FrameGraphQueueSyncPoint {
    ResourceHandle resource = kInvalidResourceHandle;
    std::uint32_t beforePassIndex = kInvalidPassIndex;
    FrameQueueIntent srcQueue = FrameQueueIntent::Unknown;
    FrameQueueIntent dstQueue = FrameQueueIntent::Unknown;
};

struct FrameGraphQueuePlan {
    std::vector<FrameGraphQueueSyncPoint> syncPoints;
};

struct FrameGraphExecutionPlan {
    std::vector<std::uint32_t> passes;
};

struct FrameGraphTransientAllocation {
    ResourceHandle resource = kInvalidResourceHandle;
    std::uint32_t allocationIndex = 0;
    FrameGraphResourceLifetimeInterval lifetimeInterval{};
    bool aliasesPhysicalMemory = false;

    // Logical physicalization fields. Populated by the physicalization planner (device-read-only),
    // not by Compile(). These describe the intended backing layout without holding any device
    // handle — physical Texture/Buffer handles live in FrameGraphPhysicalization (created later by
    // the pool-backed Physicalize step).
    std::uint32_t aliasGroupIndex = kInvalidResourceIndex;
    std::uint64_t backingBlockSize = 0;
    std::uint64_t backingBlockAlignment = 0;
    std::uint64_t backingBlockOffset = 0;
    FrameGraphResourceKind placedResourceKind = FrameGraphResourceKind::TransientTexture;
    rhi::GpuMemoryBudgetClass budgetClass = rhi::GpuMemoryBudgetClass::Transient;
    FrameGraphTransientInitializationPolicy initializationPolicy =
        FrameGraphTransientInitializationPolicy::Uninitialized;
    // Opaque compatibility token from RHIDevice::MergePlacedRequirements. FrameGraph round-trips
    // it for backing block allocation; it never interprets the bits.
    std::uint32_t compatibilityKey = 0;
};

struct FrameGraphPlacedResourceRequirement {
    ResourceHandle resource = kInvalidResourceHandle;
    FrameGraphResourceKind kind = FrameGraphResourceKind::TransientTexture;
    rhi::RhiPlacedResourceRequirements requirements{};
    FrameGraphResourceLifetimeInterval lifetimeInterval{};
    FrameGraphTransientInitializationPolicy initializationPolicy =
        FrameGraphTransientInitializationPolicy::Uninitialized;
    rhi::TextureDesc textureDesc{};
    rhi::BufferDesc bufferDesc{};
    std::string debugName;
};

struct FrameGraphAliasGroup {
    std::uint32_t groupIndex = 0;
    std::vector<ResourceHandle> members;
    std::uint64_t mergedBackingSize = 0;
    std::uint64_t mergedBackingAlignment = 0;
    std::uint32_t mergedCompatibilityKey = 0;
    rhi::GpuMemoryBudgetClass budgetClass = rhi::GpuMemoryBudgetClass::Transient;
    // Non-empty when the group could not be merged (RHI rejected the union). The planner splits
    // such candidates into sole-occupant groups and records the reason here for diagnostics.
    std::string rejectionReason{};
};

enum class FrameGraphAliasPolicy : std::uint8_t {
    // Compile() default. Compile is pure CPU and cannot query device capabilities or budget, so it
    // cannot enable physical aliasing. Every transient resource gets a sole-occupant allocation.
    ConservativeNoReuse,
    // A physicalization planner examined device capabilities and/or budget and decided aliasing
    // must stay disabled for this frame (e.g. budget pressure too high, or aliasing disabled by
    // policy).
    AliasDisabledByCapabilityOrBudget,
    // A physicalization planner examined device capabilities, budget and lifetime intervals and
    // produced alias groups that reuse backing ranges where safe.
    PhysicalAliasingEnabled,
};

struct FrameGraphAliasPlan {
    FrameGraphAliasPolicy policy = FrameGraphAliasPolicy::ConservativeNoReuse;
    std::string policyReason;
    std::vector<FrameGraphTransientAllocation> allocations;
    std::vector<FrameGraphAliasGroup> aliasGroups;
};

struct AccelerationStructureBarrier {
    ResourceHandle resource = kInvalidResourceHandle;
    ResourceHandle scratch = kInvalidResourceHandle;
    std::uint32_t buildPassIndex = kInvalidPassIndex;
    std::uint32_t readPassIndex = kInvalidPassIndex;
};

struct FrameGraphDebugDump {
    std::string text;
};

struct FrameGraphCompilePlan {
    std::vector<FrameGraphPassRecord> passes;
    std::vector<FrameGraphResourceRecord> resources;
    std::vector<std::uint32_t> resourceIndexByHandle;
    FrameGraphExecutionPlan execution;
    FrameGraphQueuePlan queuePlan;
    FrameGraphAliasPlan aliasPlan;
    std::vector<FrameGraphBarrier> barriers;
    std::vector<AccelerationStructureBarrier> accelerationStructureBarriers;
    std::vector<FrameGraphPassCullingDiagnostic> culling;
    FrameGraphDebugDump debugDump;
    std::vector<std::string> diagnostics;
    std::vector<FrameGraphValidationError> validationErrors;
};

[[nodiscard]] auto ToFrameResourceState(rhi::ResourceState state) noexcept -> FrameResourceState;
[[nodiscard]] auto ToRhiResourceState(FrameResourceState state) noexcept -> rhi::ResourceState;
[[nodiscard]] auto BuildFrameGraphDebugDump(const FrameGraphCompilePlan& plan,
                                            const std::string& failureReason = {})
    -> FrameGraphDebugDump;

[[nodiscard]] auto BuildFrameGraphCompilePlan(const FrameGraphBuilder& builder)
    -> Result<FrameGraphCompilePlan>;
[[nodiscard]] auto FindResourceRecord(FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> FrameGraphResourceRecord*;
[[nodiscard]] auto FindResourceRecord(const FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> const FrameGraphResourceRecord*;

[[nodiscard]] auto GetReads(const FrameGraphPassRecord& pass) -> std::vector<FrameGraphResourceUse>;
[[nodiscard]] auto GetWrites(const FrameGraphPassRecord& pass)
    -> std::vector<FrameGraphResourceUse>;
[[nodiscard]] auto GetColorAttachments(const FrameGraphPassRecord& pass)
    -> std::vector<FrameGraphResourceUse>;
[[nodiscard]] auto GetDepthAttachments(const FrameGraphPassRecord& pass)
    -> std::vector<FrameGraphResourceUse>;
// Query resource uses in the live execution plan. Culled passes are intentionally ignored so
// post-cull lifetime and physicalization decisions cannot be extended by dead work.
[[nodiscard]] auto FindFirstUse(const FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> const FrameGraphResourceUse*;
[[nodiscard]] auto FindLastUse(const FrameGraphCompilePlan& plan, ResourceHandle resource)
    -> const FrameGraphResourceUse*;

// ── Physicalization planning (device-read-only, no GPU resources created) ──

// Advisory budget input for the physicalization planner. The snapshot is captured early in the
// frame and may be stale by the time physicalization runs; DXGI and VMA budget semantics differ.
// The authoritative failure is the real RHI allocation failure at physicalization time, not this
// snapshot. The planner treats the snapshot as a pressure hint, not as a hard gate.
struct FrameGraphTransientBudgetInput {
    // Hard ceiling on total transient backing bytes the planner may reserve. Zero means
    // unbounded (planner will not reject on byte count alone; RHI allocation failure is
    // authoritative).
    std::uint64_t transientBudgetBytes = 0;
    // When false, the planner produces sole-occupant allocations (no alias reuse) regardless of
    // device capability. When true, the planner queries the device and forms alias groups.
    bool enableAliasing = true;
    const char* debugNamePrefix = nullptr;
    // Advisory snapshot. May be default-constructed when the caller has no budget provider.
    rhi::GpuMemoryBudgetSnapshot budgetSnapshot{};
};

// Result of BuildPhysicalizationPlan. Describes alias groups, per-resource backing layout and
// aliasing-barrier hazards WITHOUT creating any GPU resource. Physical Texture/Buffer handles are
// materialized later by the pool-backed Physicalize step into a separate FrameGraphPhysicalization
// object. This plan is immutable once produced.
struct FrameGraphPhysicalizationPlan {
    FrameGraphAliasPolicy policy = FrameGraphAliasPolicy::ConservativeNoReuse;
    std::string policyReason;
    std::vector<FrameGraphAliasGroup> aliasGroups;
    std::vector<FrameGraphTransientAllocation> allocations;
    std::vector<FrameGraphPlacedResourceRequirement> placedResourceRequirements;
    std::uint64_t totalTransientBytes = 0;
    std::uint64_t budgetBytes = 0;
    bool budgetExceeded = false;
    std::vector<std::string> diagnostics;
};

} // namespace duct::frame_graph
