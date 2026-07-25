#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace duct::gpu_runtime {

enum class GpuAllocationResourceKind : std::uint8_t {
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

enum class GpuAllocationStrategy : std::uint8_t {
    CommittedResource,
    BackingBlockPlaced,
    SparseTiledBinding,
};

enum class GpuAllocationUsage : std::uint32_t {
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

[[nodiscard]] constexpr auto operator|(GpuAllocationUsage a, GpuAllocationUsage b) noexcept
    -> GpuAllocationUsage {
    return static_cast<GpuAllocationUsage>(static_cast<std::uint32_t>(a) |
                                           static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr auto operator&(GpuAllocationUsage a, GpuAllocationUsage b) noexcept
    -> GpuAllocationUsage {
    return static_cast<GpuAllocationUsage>(static_cast<std::uint32_t>(a) &
                                           static_cast<std::uint32_t>(b));
}

[[nodiscard]] constexpr auto HasAnyFlag(GpuAllocationUsage value, GpuAllocationUsage flag) noexcept
    -> bool {
    return (value & flag) != GpuAllocationUsage::None;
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

enum class GpuTicketState : std::uint8_t {
    Staged,
    Submitted,
    WaitingForGpu,
    Resident,
    Ready,
    Mapped,
    Consumed,
    Failed,
};

using GpuMemoryPressureLevel = rhi::GpuMemoryPressureLevel;

enum class GpuRuntimeSetupFeature : std::uint8_t {
    BufferDeviceAddress,
    AccelerationStructure,
    SparseTiledBinding,
    TextureCompression,
    DefragRelocation,
};

struct GpuRuntimeSetupDiagnostic {
    GpuRuntimeSetupFeature feature = GpuRuntimeSetupFeature::BufferDeviceAddress;
    bool supported = false;
    rhi::GpuDiagnosticSeverity severity = rhi::GpuDiagnosticSeverity::Warning;
    std::string owner{};
    std::string message{};
};

enum class GpuUploadResourceKind : std::uint8_t {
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

struct GpuAllocationHandle {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;
    GpuAllocationResourceKind kind = GpuAllocationResourceKind::Unknown;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const GpuAllocationHandle& other) const noexcept -> bool {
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

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const BindlessSlotHandle& other) const noexcept -> bool {
        return index == other.index && generation == other.generation && kind == other.kind;
    }
};

struct GpuUploadTicket {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const GpuUploadTicket& other) const noexcept -> bool {
        return index == other.index && generation == other.generation;
    }
};

struct GpuReadbackTicket {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != kInvalidIndex; }
    explicit operator bool() const noexcept { return IsValid(); }
    [[nodiscard]] auto operator==(const GpuReadbackTicket& other) const noexcept -> bool {
        return index == other.index && generation == other.generation;
    }
};

struct GpuResourceSubrange {
    GpuUploadResourceKind kind = GpuUploadResourceKind::Buffer;
    rhi::BufferHandle buffer{};
    rhi::TextureHandle texture{};
    rhi::TextureDesc textureDesc{};
    rhi::TextureSubresource subresource{};
    std::uint64_t byteOffset = 0;
    std::uint64_t byteSize = 0;
    rhi::GpuProgressValue lastUseProgress{};
    bool resident = false;
};

struct GpuUploadDesc {
    UploadPath path = UploadPath::StagingCopy;
    GpuResourceSubrange target{};
    std::uint64_t size = 0;
    std::uint64_t alignment = 1;
    rhi::GpuMappingCoherency mappingCoherency = rhi::GpuMappingCoherency::PersistentMapped;
    QueueOwnershipTransfer ownershipTransfer{};
    const char* debugName = nullptr;
};

struct GpuBufferUploadRequest {
    rhi::BufferHandle dst{};
    std::uint64_t dstOffset = 0;
    std::span<const std::byte> data{};
    const char* debugName = nullptr;
};

struct GpuTextureUploadRequest {
    rhi::TextureHandle dst{};
    std::uint32_t mipLevel = 0;
    std::uint32_t arrayLayer = 0;
    std::uint32_t offsetX = 0;
    std::uint32_t offsetY = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint64_t rowPitch = 0;
    std::uint64_t slicePitch = 0;
    rhi::Format format = rhi::Format::Undefined;
    std::span<const std::byte> data{};
    const char* debugName = nullptr;
};

enum class GpuUploadBatchState : std::uint8_t {
    Invalid,
    Open,
    Submitted,
    Aborted,
    Failed,
};

struct GpuUploadBatchCompletion {
    std::uint64_t copyOperationCount = 0;
    std::uint64_t uploadedBytes = 0;
    std::vector<GpuUploadTicket> tickets{};
};

class GpuUploadBatch {
  public:
    ~GpuUploadBatch();

    GpuUploadBatch(GpuUploadBatch&&) noexcept;
    auto operator=(GpuUploadBatch&&) noexcept -> GpuUploadBatch&;
    GpuUploadBatch(const GpuUploadBatch&) = delete;
    auto operator=(const GpuUploadBatch&) -> GpuUploadBatch& = delete;

    [[nodiscard]] auto GetState() const noexcept -> GpuUploadBatchState;
    [[nodiscard]] auto GetTickets() const noexcept -> std::span<const GpuUploadTicket>;

  private:
    friend class GpuRuntime;
    struct Impl;

    explicit GpuUploadBatch(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

struct GpuUploadVisibilityProof {
    bool gpuRetirementComplete = false;
    bool synchronousCopyComplete = false;
    bool directWriteVisible = false;
    bool nonCoherentRangeFlushed = false;
    std::uint64_t flushOffset = 0;
    std::uint64_t flushSize = 0;
};

struct GpuUploadTicketInfo {
    GpuUploadTicket ticket{};
    UploadPath path = UploadPath::StagingCopy;
    GpuTicketState state = GpuTicketState::Staged;
    GpuResourceSubrange target{};
    std::uint64_t size = 0;
    std::uint64_t stagingOffset = 0;
    std::uint64_t stagingAllocatedBytes = 0;
    bool flushRequired = false;
    std::uint64_t flushOffset = 0;
    std::uint64_t flushSize = 0;
    bool targetResidencyPublished = false;
    QueueOwnershipTransfer ownershipTransfer{};
};

struct GpuReadbackDesc {
    std::uint64_t size = 0;
    std::uint64_t byteOffset = 0;
    rhi::GpuMappingCoherency mappingCoherency = rhi::GpuMappingCoherency::PersistentMapped;
    const char* debugName = nullptr;
};

struct GpuReadbackLease {
    GpuReadbackTicket ticket{};
    std::uint32_t generation = 0;
    std::uint64_t size = 0;
    bool invalidateRequired = false;
    std::uint64_t invalidateOffset = 0;
    std::uint64_t invalidateSize = 0;
};

struct GpuTextureUploadLayoutDesc {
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

struct GpuTextureUploadLayoutInfo {
    std::uint64_t rowPitch = 0;
    std::uint64_t slicePitch = 0;
    std::uint64_t requiredBytes = 0;
    std::uint64_t copyRowPitch = 0;
    std::uint64_t copySlicePitch = 0;
    std::uint64_t copyRequiredBytes = 0;
    bool requiresStagingRepack = false;
};

struct DescriptorWriteToken {
    DescriptorAllocation allocation{};
    std::uint32_t writeGeneration = 0;
};

struct BindGroupWriteToken {
    rhi::BindGroupHandle bindGroup{};
    std::uint32_t writeGeneration = 0;
};

struct GpuAllocationDesc {
    std::uint64_t size = 0;
    std::uint64_t alignment = 1;
    rhi::GpuMemoryDomain domain = rhi::GpuMemoryDomain::DeviceLocal;
    GpuAllocationUsage usage = GpuAllocationUsage::None;
    GpuAllocationResourceKind resourceKind = GpuAllocationResourceKind::Unknown;
    GpuAllocationStrategy allocationStrategy = GpuAllocationStrategy::CommittedResource;
    rhi::GpuMemoryBudgetClass budgetClass = rhi::GpuMemoryBudgetClass::Default;
    rhi::RhiBackingBlockHandle backingBlock{};
    std::uint64_t backingOffset = 0;
    const char* debugName = nullptr;
};

struct DescriptorSlotDesc {
    DescriptorScope scope = DescriptorScope::Global;
    DescriptorKind kind = DescriptorKind::UniformBuffer;
    const char* debugName = nullptr;
};

struct RuntimeBindGroupDesc {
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

struct GpuRuntimeLedgerSnapshot {
    std::uint32_t runtimeAllocationCount = 0;
    std::uint32_t committedRhiResourceMirrorCount = 0;
    std::uint64_t liveRuntimeAllocationBytes = 0;
    std::uint32_t descriptorLiveCount = 0;
    std::uint32_t descriptorRetiredCount = 0;
    DescriptorPoolCapacities descriptorCapacities{};
    DescriptorPoolCapacities descriptorHighWaterMarks{};
    std::uint32_t bindlessLiveCount = 0;
    std::uint32_t bindlessRetiredCount = 0;
    BindlessTableCapacities bindlessCapacities{};
    BindlessTableCapacities bindlessHighWaterMarks{};
    std::uint32_t uploadTicketCount = 0;
    std::uint32_t readbackTicketCount = 0;
    std::uint64_t stagingRingCapacityBytes = 0;
    std::uint64_t stagingRingInFlightBytes = 0;
    std::uint64_t readbackQueueInFlightBytes = 0;
    GpuMemoryPressureLevel pressureLevel = GpuMemoryPressureLevel::Normal;
};

struct GpuUploadSubmissionDiagnostics {
    std::uint64_t directWriteOperationCount = 0;
    std::uint64_t directWriteBytes = 0;
    std::uint64_t stagingCopyOperationCount = 0;
    std::uint64_t stagingCopyBytes = 0;
    std::uint64_t blockingSubmissionCount = 0;
    std::uint64_t blockingSubmissionNanoseconds = 0;
    std::uint64_t maxCopyOperationsPerSubmission = 0;
};

struct GpuRuntimeLiveRecord {
    std::string owner{};
    std::string handleKind{};
    std::string debugName{};
    std::uint64_t bytes = 0;
    std::uint32_t handleIndex = 0;
    std::uint32_t handleGeneration = 0;
};

struct GpuRuntimeLeakReport {
    std::vector<GpuRuntimeLiveRecord> poolAllocations{};
    std::vector<GpuRuntimeLiveRecord> descriptorAllocations{};
    std::vector<GpuRuntimeLiveRecord> bindlessSlots{};
    std::vector<GpuRuntimeLiveRecord> uploadTickets{};
    std::vector<GpuRuntimeLiveRecord> readbackTickets{};
    std::vector<GpuRuntimeLiveRecord> transientSuballocations{};

    [[nodiscard]] auto HasLeaks() const noexcept -> bool {
        return !poolAllocations.empty() || !descriptorAllocations.empty() ||
               !bindlessSlots.empty() || !uploadTickets.empty() || !readbackTickets.empty() ||
               !transientSuballocations.empty();
    }
};

struct GpuRuntimePressureDiagnostics {
    rhi::GpuMemoryBudgetSnapshot memoryBudget{};
    std::vector<rhi::GpuPressureDiagnostic> descriptorDiagnostics{};
    std::vector<rhi::GpuPressureDiagnostic> uploadDiagnostics{};
    std::vector<rhi::GpuPressureDiagnostic> evictionRequests{};
};

struct GpuRuntimeCreateDesc {
    rhi::RHIDevice* device = nullptr;
    const char* debugName = nullptr;
    DescriptorPoolCapacities descriptorPools{};
    BindlessTableCapacities bindlessTables{};
    std::uint64_t stagingRingCapacityBytes = 64u * 1024u * 1024u;
    std::uint64_t stagingRingAlignment = 256;
    std::uint64_t readbackQueueCapacityBytes = 16u * 1024u * 1024u;
    GpuMemoryPressureLevel deterministicPressureLevel = GpuMemoryPressureLevel::Normal;
    std::function<rhi::GpuMemoryBudgetSnapshot()> budgetProvider{};
};

class GpuRuntime {
  public:
    GpuRuntime() noexcept = delete;
    GpuRuntime(GpuRuntime&&) noexcept = default;
    auto operator=(GpuRuntime&&) noexcept -> GpuRuntime& = default;
    GpuRuntime(const GpuRuntime&) = delete;
    auto operator=(const GpuRuntime&) -> GpuRuntime& = delete;

    [[nodiscard]] static auto Create(const GpuRuntimeCreateDesc& desc) -> Result<GpuRuntime>;

    [[nodiscard]] auto GetDevice() const noexcept -> rhi::RHIDevice&;
    [[nodiscard]] auto DebugName() const noexcept -> const char*;

    [[nodiscard]] auto CreateBuffer(const rhi::BufferDesc& desc) -> Result<rhi::BufferHandle>;
    [[nodiscard]] auto RetireBuffer(rhi::BufferHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto CreateTexture(const rhi::TextureDesc& desc) -> Result<rhi::TextureHandle>;
    [[nodiscard]] auto RetireTexture(rhi::TextureHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;

    [[nodiscard]] auto TrackAllocation(const GpuAllocationDesc& desc)
        -> Result<GpuAllocationHandle>;
    [[nodiscard]] auto ReleaseAllocation(GpuAllocationHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;

    [[nodiscard]] auto AllocateDescriptor(const DescriptorSlotDesc& desc)
        -> Result<DescriptorAllocation>;
    [[nodiscard]] auto BeginDescriptorWrite(DescriptorAllocation allocation)
        -> Result<DescriptorWriteToken>;
    [[nodiscard]] auto CommitDescriptorWrite(DescriptorWriteToken token) -> Result<void>;
    [[nodiscard]] auto RetireDescriptor(DescriptorAllocation allocation,
                                        rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto AllocateBindGroup(const RuntimeBindGroupDesc& desc)
        -> Result<rhi::BindGroupHandle>;
    [[nodiscard]] auto BeginBindGroupWrite(rhi::BindGroupHandle handle)
        -> Result<BindGroupWriteToken>;
    [[nodiscard]] auto CommitBindGroupWrite(BindGroupWriteToken token) -> Result<void>;
    [[nodiscard]] auto UpdateBindGroup(std::span<const rhi::BindGroupWrite> writes) -> Result<void>;
    [[nodiscard]] auto RetireBindGroup(rhi::BindGroupHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;

    [[nodiscard]] auto AllocateBindlessSlot(const BindlessSlotDesc& desc)
        -> Result<BindlessSlotHandle>;
    [[nodiscard]] auto UpdateBindlessSlot(BindlessSlotHandle handle) -> Result<void>;
    [[nodiscard]] auto FreeBindlessSlot(BindlessSlotHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;

    [[nodiscard]] auto AcquireSampler(const rhi::SamplerDesc& desc) -> Result<rhi::SamplerHandle>;
    [[nodiscard]] auto ReleaseSampler(rhi::SamplerHandle handle, rhi::GpuRetirementToken token)
        -> Result<void>;

    [[nodiscard]] auto StageUpload(const GpuUploadDesc& desc) -> Result<GpuUploadTicket>;
    [[nodiscard]] auto StageUpload(UploadPath path, std::uint64_t size, const char* debugName)
        -> Result<GpuUploadTicket>;
    [[nodiscard]] auto UploadBuffer(const GpuBufferUploadRequest& request)
        -> Result<GpuUploadTicket>;
    [[nodiscard]] auto UploadTexture2D(const GpuTextureUploadRequest& request)
        -> Result<GpuUploadTicket>;
    [[nodiscard]] auto BeginUploadBatch(const char* debugName = nullptr) -> Result<GpuUploadBatch>;
    [[nodiscard]] auto QueueUpload(GpuUploadBatch& batch, const GpuBufferUploadRequest& request)
        -> Result<void>;
    [[nodiscard]] auto QueueUpload(GpuUploadBatch& batch, const GpuTextureUploadRequest& request)
        -> Result<void>;
    [[nodiscard]] auto SubmitUploadBatch(GpuUploadBatch& batch) -> Result<GpuUploadBatchCompletion>;
    [[nodiscard]] auto ConsumeUploadBatch(GpuUploadBatch& batch) -> Result<void>;
    [[nodiscard]] auto AbortUploadBatch(GpuUploadBatch& batch) -> Result<void>;
    [[nodiscard]] auto AdvanceUploadSubmittedFromWorker(GpuUploadTicket ticket,
                                                        rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto AdvanceUploadSubmittedByRenderOwner(GpuUploadTicket ticket,
                                                           rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto MarkUploadResident(GpuUploadTicket ticket,
                                          const GpuUploadVisibilityProof& proof) -> Result<void>;
    [[nodiscard]] auto GetUploadState(GpuUploadTicket ticket) const -> Result<GpuTicketState>;
    [[nodiscard]] auto GetUploadInfo(GpuUploadTicket ticket) const -> Result<GpuUploadTicketInfo>;
    [[nodiscard]] auto ConsumeUpload(GpuUploadTicket ticket) -> Result<void>;
    [[nodiscard]] auto FailUpload(GpuUploadTicket ticket) -> Result<void>;

    [[nodiscard]] auto EnqueueReadback(const GpuReadbackDesc& desc) -> Result<GpuReadbackTicket>;
    [[nodiscard]] auto EnqueueReadback(std::uint64_t size, const char* debugName)
        -> Result<GpuReadbackTicket>;
    [[nodiscard]] auto SubmitReadback(GpuReadbackTicket ticket, rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto MarkReadbackReady(GpuReadbackTicket ticket) -> Result<void>;
    [[nodiscard]] auto BeginReadbackAccess(GpuReadbackTicket ticket) -> Result<GpuReadbackLease>;
    [[nodiscard]] auto EndReadbackAccess(GpuReadbackLease lease) -> Result<void>;
    [[nodiscard]] auto ConsumeReadback(GpuReadbackTicket ticket) -> Result<void>;
    [[nodiscard]] auto ValidateTextureUploadLayout(const GpuTextureUploadLayoutDesc& desc) const
        -> Result<GpuTextureUploadLayoutInfo>;

    void CollectRetired();

    [[nodiscard]] auto CaptureLedgerSnapshot() const -> GpuRuntimeLedgerSnapshot;
    [[nodiscard]] auto CaptureUploadSubmissionDiagnostics() const -> GpuUploadSubmissionDiagnostics;
    [[nodiscard]] auto CaptureMemoryBudgetSnapshot() const -> rhi::GpuMemoryBudgetSnapshot;
    [[nodiscard]] auto CapturePressureDiagnostics() const -> GpuRuntimePressureDiagnostics;
    [[nodiscard]] auto CaptureLeakReport() const -> GpuRuntimeLeakReport;
    [[nodiscard]] auto CaptureSetupDiagnostics() const -> std::vector<GpuRuntimeSetupDiagnostic>;

  private:
    struct State;

    explicit GpuRuntime(const GpuRuntimeCreateDesc& desc);
    [[nodiscard]] auto StageBatchUpload(const GpuUploadDesc& desc) -> Result<GpuUploadTicket>;
    [[nodiscard]] auto MarkBatchUploadsResident(std::span<const GpuUploadTicket> tickets)
        -> Result<void>;
    [[nodiscard]] auto FailBatchUploads(std::span<const GpuUploadTicket> tickets) -> Result<void>;

    std::shared_ptr<State> state_;
};

[[nodiscard]] auto RetireAfterAlreadyCompletedWork(GpuRuntime& runtime, rhi::BufferHandle handle,
                                                   const char* debugName) -> Result<void>;
[[nodiscard]] auto RetireAfterAlreadyCompletedWork(GpuRuntime& runtime, rhi::TextureHandle handle,
                                                   const char* debugName) -> Result<void>;
[[nodiscard]] auto RetireAfterAlreadyCompletedWork(GpuRuntime& runtime, rhi::BindGroupHandle handle,
                                                   const char* debugName) -> Result<void>;
[[nodiscard]] auto RetireAfterAlreadyCompletedWork(GpuRuntime& runtime, rhi::SamplerHandle handle,
                                                   const char* debugName) -> Result<void>;

} // namespace duct::gpu_runtime
