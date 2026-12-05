#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace duct::gpu_runtime {

enum class AllocationResourceKind : std::uint8_t {
    Unknown,
    StagingChunk,
    ReadbackChunk,
    PlacedTransientBuffer,
    PlacedTransientTexture,
    AccelerationStructure,
    AccelerationStructureScratch,
    TiledTexture,
    VirtualTexture,
};

enum class AllocationStrategy : std::uint8_t {
    CommittedResource,
    BackingBlockPlaced,
    SparseTiledBinding,
};

enum class AllocationUsage : std::uint32_t {
    None = 0,
    ShaderRead = 1 << 0,
    ShaderWrite = 1 << 1,
    TransferSrc = 1 << 2,
    TransferDst = 1 << 3,
    Staging = 1 << 4,
    Readback = 1 << 5,
    DeviceAddressable = 1 << 6,
    AccelerationStructureInput = 1 << 7,
    AccelerationStructureScratch = 1 << 8,
    AccelerationStructureOutput = 1 << 9,
    TransientAliasable = 1 << 10,
};

[[nodiscard]] constexpr auto operator|(AllocationUsage a, AllocationUsage b) noexcept
    -> AllocationUsage {
    return static_cast<AllocationUsage>(static_cast<std::uint32_t>(a) |
                                        static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr auto operator&(AllocationUsage a, AllocationUsage b) noexcept
    -> AllocationUsage {
    return static_cast<AllocationUsage>(static_cast<std::uint32_t>(a) &
                                        static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr auto HasAnyFlag(AllocationUsage value, AllocationUsage flag) noexcept
    -> bool {
    return (value & flag) != AllocationUsage::None;
}

enum class DescriptorScope : std::uint8_t {
    Global,
    Frame,
    Transient,
    BindlessTable,
    SamplerCache,
};

enum class DescriptorKind : std::uint8_t {
    UniformBuffer,
    StorageBuffer,
    SampledTexture,
    StorageTexture,
    Sampler,
};

enum class BindlessResourceKind : std::uint8_t {
    SampledTexture,
    StorageTexture,
    Buffer,
    Sampler,
};

enum class UploadPath : std::uint8_t {
    StagingCopy,
    DirectWriteDeviceLocalHostVisible,
};

enum class TicketState : std::uint8_t {
    Staged,
    Submitted,
    WaitingForGpu,
    Resident,
    Ready,
    Mapped,
    Consumed,
    Failed,
};

using MemoryPressureLevel = rhi::GpuMemoryPressureLevel;

enum class SetupFeature : std::uint8_t {
    BufferDeviceAddress,
    AccelerationStructure,
    SparseTiledBinding,
    TextureCompression,
    DefragRelocation,
};

struct SetupDiagnostic {
    SetupFeature feature = SetupFeature::BufferDeviceAddress;
    bool supported = false;
    rhi::GpuDiagnosticSeverity severity = rhi::GpuDiagnosticSeverity::Warning;
    std::string owner{};
    std::string message{};
};

enum class UploadResourceKind : std::uint8_t {
    Buffer,
    Texture,
};

struct QueueOwnershipTransfer {
    bool required = false;
    rhi::GpuQueueClass sourceQueue = rhi::GpuQueueClass::Copy;
    rhi::GpuQueueClass destinationQueue = rhi::GpuQueueClass::Graphics;
    std::uint32_t sourceFamilyIndex = 0;
    std::uint32_t destinationFamilyIndex = 0;
};

struct AllocationHandle {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;
    AllocationResourceKind kind = AllocationResourceKind::Unknown;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const AllocationHandle& other) const noexcept -> bool {
        return index == other.index && generation == other.generation && kind == other.kind;
    }
};

struct DescriptorAllocation {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;
    DescriptorScope scope = DescriptorScope::Global;
    DescriptorKind kind = DescriptorKind::UniformBuffer;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const DescriptorAllocation& other) const noexcept -> bool {
        return index == other.index && generation == other.generation && scope == other.scope &&
               kind == other.kind;
    }
};

struct BindlessSlotHandle {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;
    BindlessResourceKind kind = BindlessResourceKind::SampledTexture;
    std::uint64_t deviceEpoch = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool {
        return index != kInvalidIndex && generation != 0 && deviceEpoch != 0;
    }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const BindlessSlotHandle& other) const noexcept -> bool {
        return index == other.index && generation == other.generation && kind == other.kind &&
               deviceEpoch == other.deviceEpoch;
    }
};

struct MaterialRowHandle {
    static constexpr std::uint32_t kCapacity = rhi::IndexedTableReservation::kRecordCount;
    static constexpr std::uint32_t kStride = rhi::IndexedTableReservation::kRecordStride;
    std::uint32_t index = BindlessSlotHandle::kInvalidIndex;
    std::uint32_t generation = 0;
    std::uint64_t deviceEpoch = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool {
        return index != BindlessSlotHandle::kInvalidIndex && generation != 0 && deviceEpoch != 0;
    }
    friend bool operator==(const MaterialRowHandle&, const MaterialRowHandle&) = default;
};

struct IndexedVersionBuffers {
    rhi::BufferHandle records;
    rhi::BufferHandle staging;
    std::uint64_t bytes = 0;
    bool recordsInitialized = false;
    bool hasDirtyRows = false;
};

struct ResidencyRetirement {
    MaterialRowHandle row{};
    std::span<const BindlessSlotHandle> slots{};
    std::span<const rhi::BufferHandle> buffers{};
    std::span<const rhi::TextureHandle> textures{};
    std::span<const rhi::BindGroupHandle> groups{};
    std::span<const rhi::SamplerHandle> samplers{};
};

class IndexedVersionLease {
  public:
    IndexedVersionLease() = default;
    IndexedVersionLease(const IndexedVersionLease&) = delete;
    auto operator=(const IndexedVersionLease&) -> IndexedVersionLease& = delete;
    IndexedVersionLease(IndexedVersionLease&& other) noexcept { Swap(other); }
    auto operator=(IndexedVersionLease&& other) noexcept -> IndexedVersionLease& {
        Swap(other);
        return *this;
    }
    [[nodiscard]] auto Group() const noexcept -> rhi::BindGroupHandle { return group_; }

  private:
    friend class Runtime;
    void Swap(IndexedVersionLease& other) noexcept {
        std::swap(group_, other.group_);
        std::swap(context_, other.context_);
        std::swap(epoch_, other.epoch_);
    }
    rhi::BindGroupHandle group_{};
    rhi::FrameResourceContext context_{};
    std::uint64_t epoch_ = 0;
};

struct UploadTicket {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const UploadTicket& other) const noexcept -> bool {
        return index == other.index && generation == other.generation;
    }
};

struct ReadbackTicket {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const ReadbackTicket& other) const noexcept -> bool {
        return index == other.index && generation == other.generation;
    }
};

struct ResourceSubrange {
    UploadResourceKind kind = UploadResourceKind::Buffer;
    rhi::BufferHandle buffer{};
    rhi::TextureHandle texture{};
    rhi::TextureDesc textureDesc{};
    rhi::TextureSubresource subresource{};
    std::uint64_t byteOffset = 0;
    std::uint64_t byteSize = 0;
    rhi::GpuFrontier lastUse{};
    bool resident = false;
};

struct UploadDesc {
    UploadPath path = UploadPath::StagingCopy;
    ResourceSubrange target{};
    std::uint64_t size = 0;
    std::uint64_t alignment = 1;
    rhi::GpuMappingCoherency mappingCoherency = rhi::GpuMappingCoherency::PersistentMapped;
    QueueOwnershipTransfer ownershipTransfer{};
    const char* debugName = nullptr;
};

struct BufferUploadRequest {
    rhi::BufferHandle dst{};
    std::uint64_t dstOffset = 0;
    std::span<const std::byte> data{};
    const char* debugName = nullptr;
};

struct TextureUploadRequest {
    rhi::TextureHandle dst{};
    std::uint32_t mipLevel = 0;
    std::uint32_t arrayLayer = 0;
    std::uint32_t offsetX = 0;
    std::uint32_t offsetY = 0;
    std::uint32_t destinationOffsetZ = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
    std::uint64_t rowPitch = 0;
    std::uint64_t slicePitch = 0;
    rhi::Format format = rhi::Format::Undefined;
    std::span<const std::byte> data{};
    const char* debugName = nullptr;
};

using UploadSource = std::variant<BufferUploadRequest, TextureUploadRequest>;

enum class UploadBatchState : std::uint8_t {
    Invalid,
    Open,
    Prepared,
    Submitted,
    Aborted,
    Failed,
};

struct UploadBatchCompletion {
    std::uint64_t copyOperationCount = 0;
    std::uint64_t uploadedBytes = 0;
    std::vector<UploadTicket> tickets{};
};

class UploadBatch {
  public:
    ~UploadBatch();

    UploadBatch(UploadBatch&&) noexcept;
    auto operator=(UploadBatch&&) noexcept -> UploadBatch&;
    UploadBatch(const UploadBatch&) = delete;
    auto operator=(const UploadBatch&) -> UploadBatch& = delete;

    [[nodiscard]] auto GetState() const noexcept -> UploadBatchState;
    [[nodiscard]] auto GetTickets() const noexcept -> std::span<const UploadTicket>;

  private:
    friend class Runtime;
    struct Impl;

    explicit UploadBatch(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

enum class FrameUploadStatus : std::uint8_t { Complete, BudgetLimited, RingBusy };

class FrameUploadPlan {
  public:
    FrameUploadPlan() noexcept;
    ~FrameUploadPlan();
    FrameUploadPlan(FrameUploadPlan&&) noexcept;
    auto operator=(FrameUploadPlan&&) noexcept -> FrameUploadPlan&;
    FrameUploadPlan(const FrameUploadPlan&) = delete;
    auto operator=(const FrameUploadPlan&) -> FrameUploadPlan& = delete;

    [[nodiscard]] auto SourceBuffer() const noexcept -> rhi::BufferHandle;
    [[nodiscard]] auto Copies() const noexcept -> std::span<const rhi::BlockingCopyCommand>;

  private:
    friend class Runtime;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct FrameUploadPreparation {
    FrameUploadPlan plan{};
    FrameUploadStatus status = FrameUploadStatus::Complete;
    std::uint64_t footprintBytes = 0;
    rhi::GpuFrontier retryAfterFrontier{};
};

struct UploadVisibilityProof {
    bool gpuRetirementComplete = false;
    bool synchronousCopyComplete = false;
    bool directWriteVisible = false;
    bool nonCoherentRangeFlushed = false;
    std::uint64_t flushOffset = 0;
    std::uint64_t flushSize = 0;
};

struct UploadTicketInfo {
    UploadTicket ticket{};
    UploadPath path = UploadPath::StagingCopy;
    TicketState state = TicketState::Staged;
    ResourceSubrange target{};
    std::uint64_t size = 0;
    // Live staging ring reservation while the ticket holds one; zero after the reservation is
    // released on completion proof.
    std::uint64_t stagingOffset = 0;
    std::uint64_t stagingAllocatedBytes = 0;
    bool flushRequired = false;
    std::uint64_t flushOffset = 0;
    std::uint64_t flushSize = 0;
    bool targetResidencyPublished = false;
    QueueOwnershipTransfer ownershipTransfer{};
};

struct ReadbackDesc {
    std::uint64_t size = 0;
    std::uint64_t byteOffset = 0;
    rhi::GpuMappingCoherency mappingCoherency = rhi::GpuMappingCoherency::PersistentMapped;
    const char* debugName = nullptr;
    rhi::BufferHandle buffer{};
};

struct ReadbackLease {
    ReadbackTicket ticket{};
    std::uint32_t generation = 0;
    std::uint64_t size = 0;
    bool invalidateRequired = false;
    std::uint64_t invalidateOffset = 0;
    std::uint64_t invalidateSize = 0;
};

struct TextureUploadLayoutDesc {
    rhi::Format format = rhi::Format::Undefined;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 1;
    std::uint64_t rowPitch = 0;
    std::uint64_t slicePitch = 0;
    bool blockCompressed = false;
    std::uint32_t blockWidth = 0;
    std::uint32_t blockHeight = 0;
    std::uint32_t bytesPerBlock = 0;
};

struct TextureUploadLayoutInfo {
    std::uint64_t rowPitch = 0;
    std::uint64_t slicePitch = 0;
    std::uint64_t requiredBytes = 0;
    std::uint64_t copyRowPitch = 0;
    std::uint64_t copySlicePitch = 0;
    std::uint64_t copyRequiredBytes = 0;
    std::uint64_t copyOffsetAlignment = 1;
    bool requiresStagingRepack = false;
};

struct UploadBatchCursor {
    std::size_t copy = 0;
    // Bytes for a buffer, or block rows (including preceding Z slices) for a texture.
    std::uint64_t offset = 0;
    bool complete = false;
};

struct DescriptorWriteToken {
    DescriptorAllocation allocation{};
    std::uint32_t writeGeneration = 0;
};

struct BindGroupWriteToken {
    rhi::BindGroupHandle bindGroup{};
    std::uint32_t writeGeneration = 0;
};

struct AllocationDesc {
    std::uint64_t size = 0;
    std::uint64_t alignment = 1;
    rhi::GpuMemoryDomain domain = rhi::GpuMemoryDomain::DeviceLocal;
    AllocationUsage usage = AllocationUsage::None;
    AllocationResourceKind resourceKind = AllocationResourceKind::Unknown;
    AllocationStrategy allocationStrategy = AllocationStrategy::CommittedResource;
    rhi::GpuMemoryBudgetClass budgetClass = rhi::GpuMemoryBudgetClass::Default;
    rhi::BackingBlockHandle backingBlock{};
    std::uint64_t backingOffset = 0;
    const char* debugName = nullptr;
};

struct DescriptorSlotDesc {
    DescriptorScope scope = DescriptorScope::Global;
    DescriptorKind kind = DescriptorKind::UniformBuffer;
    const char* debugName = nullptr;
};

struct BindGroupDesc {
    rhi::BindGroupLayoutHandle layout{};
    DescriptorScope scope = DescriptorScope::Global;
    DescriptorKind kind = DescriptorKind::UniformBuffer;
    const char* debugName = nullptr;
};

struct BindlessSlotDesc {
    BindlessResourceKind kind = BindlessResourceKind::SampledTexture;
    const char* debugName = nullptr;
};

struct DescriptorPoolCapacities {
    std::uint32_t global = 1024;
    std::uint32_t frame = 1024;
    std::uint32_t transient = 1024;
    std::uint32_t bindlessTable = 1024;
    std::uint32_t samplerCache = 1024;
};

struct BindlessTableCapacities {
    std::uint32_t sampledTextures = 1024;
    std::uint32_t storageTextures = 1024;
    std::uint32_t buffers = 1024;
    std::uint32_t samplers = 1024;
};

struct StagingRingBackpressure {
    std::uint64_t capacityBytes = 0;
    std::uint64_t requestedBytes = 0;
    std::uint64_t largestContiguousBytes = 0;
    std::uint64_t reservedBytes = 0;
    std::uint64_t submittedBytes = 0;
    rhi::GpuFrontier retryAfterFrontier{};
    std::string target{};
};

struct StagingRingDiagnostics {
    std::uint64_t physicalBytes = 0;
    std::uint64_t creationCount = 0;
    std::uint64_t reservedBytes = 0;
    std::uint64_t submittedBytes = 0;
    std::uint64_t occupiedBytes = 0;
    std::uint64_t peakOccupiedBytes = 0;
    std::uint64_t wrapCount = 0;
    std::uint64_t ringFullCount = 0;
    std::uint64_t rollbackReleasedBytes = 0;
    std::optional<StagingRingBackpressure> lastBackpressure;
};

struct LedgerSnapshot {
    std::uint32_t runtimeAllocationCount = 0;
    std::uint32_t runtimeAllocationLiveCount = 0;
    std::uint32_t runtimeAllocationRetiringCount = 0;
    std::uint32_t committedRhiResourceMirrorCount = 0;
    // Bytes of live runtime allocation records (Live and Retiring) that still reserve GPU memory
    // through this runtime; collected records drop out.
    std::uint64_t liveRuntimeAllocationBytes = 0;
    // Estimated bytes of the committed RHI buffers/textures behind
    // committedRhiResourceMirrorCount: buffer desc sizes plus texture layout estimates. Bind
    // groups hold no byte estimate.
    std::uint64_t committedRhiMirrorBytes = 0;
    std::uint32_t descriptorLiveCount = 0;
    std::uint32_t descriptorRetiredCount = 0;
    DescriptorPoolCapacities descriptorCapacities{};
    DescriptorPoolCapacities descriptorHighWaterMarks{};
    std::uint32_t bindlessLiveCount = 0;
    std::uint32_t bindlessRetiredCount = 0;
    std::uint32_t indexedMaterialVersionCount = 0;
    std::uint32_t indexedSelectorUploads = 0;
    std::uint64_t indexedMaterialRowCopies = 0;
    std::uint64_t indexedMaterialDescriptorWrites = 0;
    std::uint64_t indexedMaterialSnapshotBuilds = 0;
    BindlessTableCapacities bindlessCapacities{};
    BindlessTableCapacities bindlessHighWaterMarks{};
    std::uint32_t uploadTicketCount = 0;
    std::uint32_t readbackTicketCount = 0;
    std::uint64_t stagingRingCapacityBytes = 0;
    // CPU-side staging range metadata: stored records still reserving ring bytes, and stored
    // record slots. Distinct from stagingRingInFlightBytes, which is the logical GPU staging byte
    // occupancy of the same records.
    std::uint32_t stagingRingRecordCount = 0;
    std::uint32_t stagingRingRecordCapacity = 0;
    std::uint64_t stagingRingInFlightBytes = 0;
    StagingRingDiagnostics stagingRing{};
    std::uint64_t readbackQueueInFlightBytes = 0;
    MemoryPressureLevel pressureLevel = MemoryPressureLevel::Normal;
};

struct UploadSubmissionDiagnostics {
    std::uint64_t directWriteOperationCount = 0;
    std::uint64_t directWriteBytes = 0;
    std::uint64_t stagingCopyOperationCount = 0;
    std::uint64_t stagingCopyBytes = 0;
    std::uint64_t blockingSubmissionCount = 0;
    std::uint64_t blockingSubmissionNanoseconds = 0;
    std::uint64_t blockingWaitNanoseconds = 0;
    std::uint64_t maxCopyOperationsPerSubmission = 0;
    std::uint64_t frameUploadSubmissionCount = 0;
    std::uint64_t frameCopyOperationCount = 0;
    std::uint64_t frameCopyBytes = 0;
};

struct LiveRecord {
    std::string owner{};
    std::string handleKind{};
    std::string debugName{};
    std::uint64_t bytes = 0;
    std::uint32_t handleIndex = 0;
    std::uint32_t handleGeneration = 0;
};

struct LeakReport {
    std::vector<LiveRecord> poolAllocations{};
    std::vector<LiveRecord> descriptorAllocations{};
    std::vector<LiveRecord> bindlessSlots{};
    std::vector<LiveRecord> uploadTickets{};
    std::vector<LiveRecord> readbackTickets{};
    std::vector<LiveRecord> transientSuballocations{};

    [[nodiscard]] auto HasLeaks() const noexcept -> bool {
        return !poolAllocations.empty() || !descriptorAllocations.empty() ||
               !bindlessSlots.empty() || !uploadTickets.empty() || !readbackTickets.empty() ||
               !transientSuballocations.empty();
    }
};

struct LocalVramBudget {
    bool available = false;
    std::uint64_t revision = 0;
    // Usage/budget describe the limiting device-local heap, not summed capacities.
    std::uint64_t usageBytes = 0;
    std::uint64_t budgetBytes = 0;
    std::uint64_t growthHeadroomBytes = 0;
    rhi::GpuMemoryPressureLevel pressure = rhi::GpuMemoryPressureLevel::Normal;
};

struct PressureDiagnostics {
    rhi::GpuMemoryBudgetSnapshot memoryBudget{};
    std::vector<rhi::GpuPressureDiagnostic> descriptorDiagnostics{};
    std::vector<rhi::GpuPressureDiagnostic> uploadDiagnostics{};
    std::vector<rhi::GpuPressureDiagnostic> evictionRequests{};
};

struct CreateDesc {
    rhi::Device* device = nullptr;
    const char* debugName = nullptr;
    DescriptorPoolCapacities descriptorPools{};
    BindlessTableCapacities bindlessTables{};
    std::uint64_t stagingRingCapacityBytes = 64u * 1024u * 1024u;
    std::uint64_t stagingRingAlignment = 256;
    std::uint64_t readbackQueueCapacityBytes = 16u * 1024u * 1024u;
    MemoryPressureLevel deterministicPressureLevel = MemoryPressureLevel::Normal;
    std::function<rhi::GpuMemoryBudgetSnapshot()> budgetProvider{};
    // Optional fault probe for integration tests, called on the upload owner before staging
    // allocation. An Err follows the real allocation-failure cleanup; production leaves it empty.
    std::function<Result<void>(const rhi::BufferDesc&)> uploadStagingAllocationProbe{};
    // Fault probe at the actual reservation/write boundary, including reuse of a warmed ring.
    std::function<Result<void>(std::string_view)> uploadStagingReservationProbe{};
};

class Runtime {
  public:
    Runtime() noexcept = delete;
    Runtime(Runtime&&) noexcept = default;
    auto operator=(Runtime&&) noexcept -> Runtime& = default;
    Runtime(const Runtime&) = delete;
    auto operator=(const Runtime&) -> Runtime& = delete;

    [[nodiscard]] static auto Create(const CreateDesc& desc) -> Result<Runtime>;

    [[nodiscard]] auto GetDevice() const noexcept -> rhi::Device&;
    [[nodiscard]] auto DebugName() const noexcept -> const char*;

    [[nodiscard]] auto CreateBuffer(const rhi::BufferDesc& desc) -> Result<rhi::BufferHandle>;
    [[nodiscard]] auto RetireBuffer(rhi::BufferHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto CreateTexture(const rhi::TextureDesc& desc) -> Result<rhi::TextureHandle>;
    [[nodiscard]] auto RetireTexture(rhi::TextureHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;

    [[nodiscard]] auto TrackAllocation(const AllocationDesc& desc) -> Result<AllocationHandle>;
    [[nodiscard]] auto ReleaseAllocation(AllocationHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;

    [[nodiscard]] auto AllocateDescriptor(const DescriptorSlotDesc& desc)
        -> Result<DescriptorAllocation>;
    [[nodiscard]] auto BeginDescriptorWrite(DescriptorAllocation allocation)
        -> Result<DescriptorWriteToken>;
    [[nodiscard]] auto CommitDescriptorWrite(DescriptorWriteToken token) -> Result<void>;
    [[nodiscard]] auto RetireDescriptor(DescriptorAllocation allocation,
                                        rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto AllocateBindGroup(const BindGroupDesc& desc) -> Result<rhi::BindGroupHandle>;
    [[nodiscard]] auto BeginBindGroupWrite(rhi::BindGroupHandle handle)
        -> Result<BindGroupWriteToken>;
    [[nodiscard]] auto CommitBindGroupWrite(BindGroupWriteToken token) -> Result<void>;
    [[nodiscard]] auto UpdateBindGroup(std::span<const rhi::BindGroupWrite> writes) -> Result<void>;
    [[nodiscard]] auto RetireBindGroup(rhi::BindGroupHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;

    [[nodiscard]] auto AllocateBindlessSlot(const BindlessSlotDesc& desc)
        -> Result<BindlessSlotHandle>;
    [[nodiscard]] auto UpdateBindlessSlot(BindlessSlotHandle handle,
                                          rhi::SampledTextureBinding texture) -> Result<void>;
    [[nodiscard]] auto UpdateSamplerPair(BindlessSlotHandle handle, rhi::SamplerHandle base,
                                         rhi::SamplerHandle biased) -> Result<void>;
    [[nodiscard]] auto FreeBindlessSlot(BindlessSlotHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto EnsureIndexedMaterialTable(std::uint32_t rowStride,
                                                  std::uint32_t rowCapacity)
        -> Result<rhi::BindGroupLayoutHandle>;
    [[nodiscard]] auto IndexedSelectorBuffer() const noexcept -> rhi::BufferHandle;
    [[nodiscard]] auto GetIndexedVersionBuffers(rhi::FrameResourceContext context) const
        -> Result<IndexedVersionBuffers>;
    [[nodiscard]] auto AllocateIndexedRow() -> Result<MaterialRowHandle>;
    [[nodiscard]] auto WriteIndexedRow(MaterialRowHandle row, std::span<const std::byte> bytes,
                                       std::span<const BindlessSlotHandle> dependencies)
        -> Result<void>;
    [[nodiscard]] auto FreeIndexedRow(MaterialRowHandle row) -> Result<void>;
    [[nodiscard]] auto PrepareIndexedVersion(rhi::FrameResourceContext context)
        -> Result<IndexedVersionLease>;
    [[nodiscard]] auto HasRecordingIndexedReaders() const -> bool;
    [[nodiscard]] auto RetireResidency(const ResidencyRetirement& records,
                                       rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto EncodeIndexedCopies(const IndexedVersionLease& lease,
                                           rhi::CommandList& commands) -> Result<void>;
    [[nodiscard]] auto SubmitIndexedVersion(IndexedVersionLease&& lease,
                                            rhi::GpuRetirementToken token) -> Result<void>;
    void CancelIndexedVersion(IndexedVersionLease&& lease) noexcept;

    [[nodiscard]] auto AcquireSampler(const rhi::SamplerDesc& desc) -> Result<rhi::SamplerHandle>;
    [[nodiscard]] auto ReleaseSampler(rhi::SamplerHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;

    [[nodiscard]] auto StageUpload(const UploadDesc& desc) -> Result<UploadTicket>;
    [[nodiscard]] auto StageUpload(UploadPath path, std::uint64_t size, const char* debugName)
        -> Result<UploadTicket>;
    [[nodiscard]] auto UploadBuffer(const BufferUploadRequest& request) -> Result<UploadTicket>;
    [[nodiscard]] auto UploadTexture2D(const TextureUploadRequest& request) -> Result<UploadTicket>;
    [[nodiscard]] auto BeginUploadBatch(const char* debugName = nullptr) -> Result<UploadBatch>;
    [[nodiscard]] auto QueueUpload(UploadBatch& batch, const BufferUploadRequest& request)
        -> Result<void>;
    [[nodiscard]] auto QueueUpload(UploadBatch& batch, const TextureUploadRequest& request)
        -> Result<void>;
    [[nodiscard]] auto SubmitUploadBatch(UploadBatch& batch) -> Result<UploadBatchCompletion>;
    [[nodiscard]] auto ConsumeUploadBatch(UploadBatch& batch) -> Result<void>;
    [[nodiscard]] auto AbortUploadBatch(UploadBatch& batch) -> Result<void>;
    [[nodiscard]] auto MeasureUploadBatch(const UploadBatch& batch) const -> Result<std::uint64_t>;
    [[nodiscard]] auto StagingRingCapacityBytes() const noexcept -> std::uint64_t;
    [[nodiscard]] auto AvailableFrameUploadBytes() -> std::uint64_t;
    // Queues bounded work without consuming the source. The owner commits the returned cursor
    // only after the frame is actually submitted.
    [[nodiscard]] auto QueueUploadPrefix(UploadBatch& frame, std::span<const UploadSource> source,
                                         UploadBatchCursor cursor, std::uint64_t budgetBytes,
                                         bool allowOversizeRow) -> Result<UploadBatchCursor>;
    [[nodiscard]] auto PrepareFrameUploads(UploadBatch& batch, std::uint64_t budgetBytes)
        -> Result<FrameUploadPreparation>;
    // Partition exact staged spans before sealing the frame transaction. No restaging and no
    // second footprint allowance: each span belongs to just one resulting reservation.
    [[nodiscard]] auto SplitCopyQueueUploads(FrameUploadPlan& plan,
                                             std::span<const std::uint8_t> onCopyQueue)
        -> Result<FrameUploadPlan>;
    [[nodiscard]] auto EncodeFrameUploads(const FrameUploadPlan& plan, rhi::CommandList& commands,
                                          rhi::GpuQueueClass queue = rhi::GpuQueueClass::Graphics)
        -> Result<void>;
    [[nodiscard]] auto SubmitFrameUploads(FrameUploadPlan&& plan, rhi::GpuRetirementToken token)
        -> Result<void>;
    void CancelFrameUploads(FrameUploadPlan&& plan) noexcept;
    [[nodiscard]] auto AdvanceUploadSubmittedFromWorker(UploadTicket ticket,
                                                        rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto AdvanceUploadSubmittedByRenderOwner(UploadTicket ticket,
                                                           rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto MarkUploadResident(UploadTicket ticket, const UploadVisibilityProof& proof)
        -> Result<void>;
    [[nodiscard]] auto GetUploadState(UploadTicket ticket) const -> Result<TicketState>;
    [[nodiscard]] auto GetUploadInfo(UploadTicket ticket) const -> Result<UploadTicketInfo>;
    [[nodiscard]] auto ConsumeUpload(UploadTicket ticket) -> Result<void>;
    [[nodiscard]] auto FailUpload(UploadTicket ticket) -> Result<void>;

    // Immutable queue budget, used by streaming exporters to bound each outstanding transfer.
    [[nodiscard]] auto ReadbackQueueCapacityBytes() const noexcept -> std::uint64_t;
    [[nodiscard]] auto EnqueueReadback(const ReadbackDesc& desc) -> Result<ReadbackTicket>;
    [[nodiscard]] auto EnqueueReadback(std::uint64_t size, const char* debugName)
        -> Result<ReadbackTicket>;
    [[nodiscard]] auto SubmitReadback(ReadbackTicket ticket, rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto MarkReadbackReady(ReadbackTicket ticket) -> Result<void>;
    [[nodiscard]] auto BeginReadbackAccess(ReadbackTicket ticket) -> Result<ReadbackLease>;
    [[nodiscard]] auto EndReadbackAccess(ReadbackLease lease) -> Result<void>;
    [[nodiscard]] auto ConsumeReadback(ReadbackTicket ticket) -> Result<void>;
    [[nodiscard]] auto AbortReadback(ReadbackTicket ticket) -> Result<void>;
    [[nodiscard]] auto GetReadbackState(ReadbackTicket ticket) const -> Result<TicketState>;
    // Reads and consumes a Ready ticket's bound buffer without a submission or GPU wait.
    [[nodiscard]] auto ReadReadback(ReadbackTicket ticket, std::span<std::byte> bytes)
        -> Result<void>;
    // Complete a retired submission. Empty output discards the data. Clears the ticket only
    // after consumption, including native read failure; pre-consumption errors retain it.
    [[nodiscard]] auto FinishReadback(ReadbackTicket& ticket, std::span<std::byte> bytes = {})
        -> Result<void>;
    // One-shot readback storage also retires before the read error is propagated.
    [[nodiscard]] auto FinishReadback(ReadbackTicket& ticket, rhi::BufferHandle& buffer,
                                      rhi::GpuRetirementToken submitted,
                                      std::span<std::byte> bytes = {}) -> Result<void>;
    [[nodiscard]] auto ValidateTextureUploadLayout(const TextureUploadLayoutDesc& desc) const
        -> Result<TextureUploadLayoutInfo>;

    void CollectRetired();

    [[nodiscard]] auto CaptureLedgerSnapshot() const -> LedgerSnapshot;
    [[nodiscard]] auto CountNamedBindings(std::string_view bufferName,
                                          std::string_view bindGroupName) const noexcept
        -> std::pair<std::size_t, std::size_t>;
    [[nodiscard]] auto CaptureUploadSubmissionDiagnostics() const -> UploadSubmissionDiagnostics;
    void RefreshMemoryBudgetIfDue(std::chrono::steady_clock::time_point now);
    [[nodiscard]] auto GetLocalVramBudget() const -> LocalVramBudget;
    // Optional growth uses the same revision ledger as transient backing. An empty return
    // is admission denial; backend creation failures retain their original error.
    [[nodiscard]] auto TryCreateBudgetedTexture(const rhi::TextureDesc& desc,
                                                std::uint64_t revision, std::uint64_t nativeBytes,
                                                std::uint64_t reserveBytes)
        -> Result<std::optional<rhi::TextureHandle>>;
    [[nodiscard]] auto RemainingTransientGrowth(std::uint64_t sampleRevision) const
        -> std::optional<std::uint64_t>;
    void AccountTransientBacking(std::uint64_t sampleRevision, std::uint64_t newBytes);
    using BudgetAllocationHandle =
        std::variant<rhi::BackingBlockHandle, rhi::TextureHandle, rhi::BufferHandle>;
    void TrackBudgetAllocationRelease(BudgetAllocationHandle handle, std::uint64_t sampleRevision,
                                      std::uint64_t bytes);
    [[nodiscard]] auto CaptureMemoryBudgetSnapshot() const -> rhi::GpuMemoryBudgetSnapshot;
    [[nodiscard]] auto CapturePressureDiagnostics() const -> PressureDiagnostics;
    [[nodiscard]] auto CaptureLeakReport() const -> LeakReport;
    [[nodiscard]] auto CaptureSetupDiagnostics() const -> std::vector<SetupDiagnostic>;

  private:
    struct State;

    friend class UploadBatch;
    friend class FrameUploadPlan;
    struct StagingUpload;
    struct StagingChunk;

    explicit Runtime(const CreateDesc& desc);
    void RefreshMemoryBudget(std::chrono::steady_clock::time_point now, bool initialOnly) const;
    [[nodiscard]] auto ReadReadbackImpl(ReadbackTicket ticket, std::span<std::byte> bytes,
                                        bool& consumed) -> Result<void>;
    [[nodiscard]] auto StageBlockingUpload(const UploadDesc& desc) -> Result<UploadTicket>;
    [[nodiscard]] auto EnsureStagingBuffer() -> Result<void>;
    [[nodiscard]] auto PublishBlockingUploads(std::span<const UploadTicket> tickets)
        -> Result<void>;
    [[nodiscard]] auto FailStagedUploads(std::span<const UploadTicket> tickets) -> Result<void>;
    [[nodiscard]] auto ValidateOpenUploadBatch(const UploadBatch& batch,
                                               const char* operation) const -> Result<void>;
    [[nodiscard]] auto PrepareTextureUpload(const TextureUploadRequest& request,
                                            bool allowVolume) const -> Result<StagingUpload>;
    [[nodiscard]] auto UploadStaged(const StagingUpload& upload, const char* debugName,
                                    const char* operation, const char* stagingName)
        -> Result<UploadTicket>;
    [[nodiscard]] auto SubmitStagingUploads(std::span<const StagingUpload> uploads,
                                            std::span<const UploadTicket> tickets,
                                            const char* operation, const char* stagingName)
        -> Result<UploadBatchCompletion>;

    std::shared_ptr<State> state_;
};

[[nodiscard]] auto RetireAfterCompletedWork(Runtime& runtime, rhi::BufferHandle handle,
                                            const char* debugName) -> Result<void>;
[[nodiscard]] auto RetireAfterCompletedWork(Runtime& runtime, rhi::TextureHandle handle,
                                            const char* debugName) -> Result<void>;
[[nodiscard]] auto RetireAfterCompletedWork(Runtime& runtime, rhi::BindGroupHandle handle,
                                            const char* debugName) -> Result<void>;
[[nodiscard]] auto RetireAfterCompletedWork(Runtime& runtime, rhi::SamplerHandle handle,
                                            const char* debugName) -> Result<void>;

} // namespace duct::gpu_runtime
