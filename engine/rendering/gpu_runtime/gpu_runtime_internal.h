#pragma once

#include "engine/rendering/gpu_runtime/gpu_runtime.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace duct::gpu_runtime {

// Private implementation details shared by the gpu_runtime translation units.
enum class DescriptorRecordState : std::uint8_t {
    Free,
    Allocated,
    Writing,
    Resident,
    Retired,
};

enum class BindlessRecordState : std::uint8_t {
    Free,
    Allocated,
    Resident,
    Retired,
};

enum class AllocationRecordState : std::uint8_t {
    Free,
    Live,
    Retiring,
};

enum class RhiRecordState : std::uint8_t {
    Live,
    Writing,
    Retiring,
};

enum class SamplerCacheRecordState : std::uint8_t {
    Live,
    Retiring,
};

[[nodiscard]] inline auto MakeInvalidData(std::string message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, std::move(message),
                             duct::ErrorSubsystem::Rendering);
}

// Attaches a failed staged-upload cleanup to a primary failure as a related error. The primary
// error stays the root and keeps its code and message; the cleanup error keeps its own context.
[[nodiscard]] inline auto WithFailedStagedUploads(Error&& primary, Result<void>&& cleanup)
    -> Error {
    if (cleanup.IsErr()) {
        return std::move(primary).WithRelated(
            std::move(cleanup).TakeError().WithContext("failing staged upload tickets"));
    }
    return std::move(primary);
}

[[nodiscard]] inline auto MakeInvalidDataHandle(const char* label) -> Result<void> {
    return MakeInvalidData(std::string(label) + ": stale or invalid handle");
}

[[nodiscard]] inline auto IsPowerOfTwo(std::uint64_t value) noexcept -> bool {
    return value != 0 && (value & (value - 1U)) == 0;
}

[[nodiscard]] inline auto AlignDown(std::uint64_t value, std::uint64_t alignment) noexcept
    -> std::uint64_t {
    return alignment <= 1 ? value : value - (value % alignment);
}

[[nodiscard]] inline auto AlignUp(std::uint64_t value, std::uint64_t alignment) noexcept
    -> std::uint64_t {
    if (alignment <= 1) {
        return value;
    }
    const std::uint64_t remainder = value % alignment;
    if (remainder == 0) {
        return value;
    }
    return value + (alignment - remainder);
}

[[nodiscard]] inline auto ComputeVisibilityRange(std::uint64_t offset, std::uint64_t size,
                                                 std::uint64_t atomSize) noexcept
    -> std::pair<std::uint64_t, std::uint64_t> {
    const std::uint64_t alignment = atomSize == 0 ? 1 : atomSize;
    const std::uint64_t alignedOffset = AlignDown(offset, alignment);
    const std::uint64_t alignedEnd = AlignUp(offset + size, alignment);
    return {alignedOffset, alignedEnd - alignedOffset};
}

[[nodiscard]] inline auto UploadBytesPerBlock(rhi::Format format) -> Result<std::uint32_t> {
    if (rhi::IsDepthFormat(format)) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: depth/stencil upload is unsupported",
            duct::ErrorSubsystem::Rendering);
    }
    const auto block = rhi::FormatBlockLayout(format);
    if (block.bytesPerBlock != 0 && !rhi::IsDepthFormat(format)) {
        return Result<std::uint32_t>::Ok(block.bytesPerBlock);
    }
    return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                      "Texture copy requires a supported color format",
                                      duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] inline auto TextureDescEstimatedBytes(const rhi::TextureDesc& desc) noexcept
    -> std::uint64_t {
    const auto block = rhi::FormatBlockLayout(desc.format);
    std::uint64_t total = 0;
    for (std::uint32_t mip = 0; mip < desc.mipLevels; ++mip) {
        const std::uint64_t width = (std::max)(1U, desc.width >> mip);
        const std::uint64_t height = (std::max)(1U, desc.height >> mip);
        const std::uint64_t depth = (std::max)(1U, desc.depth >> mip);
        total += block.RowBytes(static_cast<std::uint32_t>(width)) *
                 block.Rows(static_cast<std::uint32_t>(height)) * depth;
    }
    return total * (desc.arrayLayers == 0 ? 1U : desc.arrayLayers);
}

[[nodiscard]] inline auto DescriptorScopeName(DescriptorScope scope) noexcept -> const char* {
    switch (scope) {
    case DescriptorScope::Global:
        return "Global";
    case DescriptorScope::Frame:
        return "Frame";
    case DescriptorScope::Transient:
        return "Transient";
    case DescriptorScope::BindlessTable:
        return "BindlessTable";
    case DescriptorScope::SamplerCache:
        return "SamplerCache";
    }
    return "Unknown";
}

[[nodiscard]] inline auto DescriptorKindName(DescriptorKind kind) noexcept -> const char* {
    switch (kind) {
    case DescriptorKind::UniformBuffer:
        return "UniformBuffer";
    case DescriptorKind::StorageBuffer:
        return "StorageBuffer";
    case DescriptorKind::SampledTexture:
        return "SampledTexture";
    case DescriptorKind::StorageTexture:
        return "StorageTexture";
    case DescriptorKind::Sampler:
        return "Sampler";
    }
    return "Unknown";
}

[[nodiscard]] inline auto BindlessKindName(BindlessResourceKind kind) noexcept -> const char* {
    switch (kind) {
    case BindlessResourceKind::SampledTexture:
        return "SampledTexture";
    case BindlessResourceKind::StorageTexture:
        return "StorageTexture";
    case BindlessResourceKind::Buffer:
        return "Buffer";
    case BindlessResourceKind::Sampler:
        return "Sampler";
    }
    return "Unknown";
}

[[nodiscard]] inline auto BindlessTableName(BindlessResourceKind kind) noexcept -> const char* {
    switch (kind) {
    case BindlessResourceKind::SampledTexture:
        return "BindlessSampledTextures";
    case BindlessResourceKind::StorageTexture:
        return "BindlessStorageTextures";
    case BindlessResourceKind::Buffer:
        return "BindlessBuffers";
    case BindlessResourceKind::Sampler:
        return "BindlessSamplers";
    }
    return "BindlessUnknown";
}

[[nodiscard]] inline auto AllocationResourceKindName(AllocationResourceKind kind) noexcept -> const
    char* {
    switch (kind) {
    case AllocationResourceKind::Unknown:
        return "Unknown";
    case AllocationResourceKind::StagingChunk:
        return "StagingChunk";
    case AllocationResourceKind::ReadbackChunk:
        return "ReadbackChunk";
    case AllocationResourceKind::PlacedTransientBuffer:
        return "PlacedTransientBuffer";
    case AllocationResourceKind::PlacedTransientTexture:
        return "PlacedTransientTexture";
    case AllocationResourceKind::AccelerationStructure:
        return "AccelerationStructure";
    case AllocationResourceKind::AccelerationStructureScratch:
        return "AccelerationStructureScratch";
    case AllocationResourceKind::TiledTexture:
        return "TiledTexture";
    case AllocationResourceKind::VirtualTexture:
        return "VirtualTexture";
    }
    return "Unknown";
}

[[nodiscard]] inline auto IsTransientSuballocation(AllocationResourceKind kind) noexcept -> bool {
    return kind == AllocationResourceKind::PlacedTransientBuffer ||
           kind == AllocationResourceKind::PlacedTransientTexture;
}

[[nodiscard]] inline auto DebugNameOrEmpty(const char* debugName) -> std::string {
    return debugName == nullptr ? std::string{} : std::string(debugName);
}

[[nodiscard]] inline auto DescriptorCapacityFor(const DescriptorPoolCapacities& capacities,
                                                DescriptorScope scope) noexcept -> std::uint32_t {
    switch (scope) {
    case DescriptorScope::Global:
        return capacities.global;
    case DescriptorScope::Frame:
        return capacities.frame;
    case DescriptorScope::Transient:
        return capacities.transient;
    case DescriptorScope::BindlessTable:
        return capacities.bindlessTable;
    case DescriptorScope::SamplerCache:
        return capacities.samplerCache;
    }
    return 0;
}

[[nodiscard]] inline auto DescriptorHighWaterFor(const DescriptorPoolCapacities& highWater,
                                                 DescriptorScope scope) noexcept -> std::uint32_t {
    return DescriptorCapacityFor(highWater, scope);
}

inline void SetDescriptorHighWater(DescriptorPoolCapacities& highWater, DescriptorScope scope,
                                   std::uint32_t value) noexcept {
    switch (scope) {
    case DescriptorScope::Global:
        highWater.global = (std::max)(highWater.global, value);
        break;
    case DescriptorScope::Frame:
        highWater.frame = (std::max)(highWater.frame, value);
        break;
    case DescriptorScope::Transient:
        highWater.transient = (std::max)(highWater.transient, value);
        break;
    case DescriptorScope::BindlessTable:
        highWater.bindlessTable = (std::max)(highWater.bindlessTable, value);
        break;
    case DescriptorScope::SamplerCache:
        highWater.samplerCache = (std::max)(highWater.samplerCache, value);
        break;
    }
}

[[nodiscard]] inline auto BindlessCapacityFor(const BindlessTableCapacities& capacities,
                                              BindlessResourceKind kind) noexcept -> std::uint32_t {
    switch (kind) {
    case BindlessResourceKind::SampledTexture:
        return capacities.sampledTextures;
    case BindlessResourceKind::StorageTexture:
        return capacities.storageTextures;
    case BindlessResourceKind::Buffer:
        return capacities.buffers;
    case BindlessResourceKind::Sampler:
        return capacities.samplers;
    }
    return 0;
}

inline void SetBindlessHighWater(BindlessTableCapacities& highWater, BindlessResourceKind kind,
                                 std::uint32_t value) noexcept {
    switch (kind) {
    case BindlessResourceKind::SampledTexture:
        highWater.sampledTextures = (std::max)(highWater.sampledTextures, value);
        break;
    case BindlessResourceKind::StorageTexture:
        highWater.storageTextures = (std::max)(highWater.storageTextures, value);
        break;
    case BindlessResourceKind::Buffer:
        highWater.buffers = (std::max)(highWater.buffers, value);
        break;
    case BindlessResourceKind::Sampler:
        highWater.samplers = (std::max)(highWater.samplers, value);
        break;
    }
}

[[nodiscard]] inline auto DescriptorExhaustedMessage(DescriptorScope scope, DescriptorKind kind,
                                                     std::uint32_t capacity,
                                                     std::uint32_t highWater) -> std::string {
    return std::string("GpuRuntime descriptor pool exhausted: scope=") +
           DescriptorScopeName(scope) + ", type=" + DescriptorKindName(kind) +
           ", capacity=" + std::to_string(capacity) + ", highWater=" + std::to_string(highWater);
}

[[nodiscard]] inline auto BindlessExhaustedMessage(BindlessResourceKind kind,
                                                   std::uint32_t capacity, std::uint32_t highWater)
    -> std::string {
    return std::string("GpuRuntime bindless table exhausted: table=") + BindlessTableName(kind) +
           ", type=" + BindlessKindName(kind) + ", capacity=" + std::to_string(capacity) +
           ", highWater=" + std::to_string(highWater);
}

[[nodiscard]] inline auto StagingRingFullMessage(std::uint64_t capacity, std::uint64_t inFlight,
                                                 std::uint64_t requested,
                                                 rhi::GpuFrontier retryAfter) -> std::string {
    return "GpuRuntime staging ring full: capacity=" + std::to_string(capacity) +
           ", inFlight=" + std::to_string(inFlight) + ", requested=" + std::to_string(requested) +
           ", retryAfterFrontier=(" + std::to_string(retryAfter.values[0]) + "," +
           std::to_string(retryAfter.values[1]) + "," + std::to_string(retryAfter.values[2]) + ")";
}

[[nodiscard]] inline auto SamplerDescEqual(const rhi::SamplerDesc& lhs,
                                           const rhi::SamplerDesc& rhs) noexcept -> bool {
    return lhs.minFilter == rhs.minFilter && lhs.magFilter == rhs.magFilter &&
           lhs.mipFilter == rhs.mipFilter && lhs.addressU == rhs.addressU &&
           lhs.addressV == rhs.addressV && lhs.addressW == rhs.addressW &&
           lhs.mipLodBias == rhs.mipLodBias && lhs.minLod == rhs.minLod &&
           lhs.maxLod == rhs.maxLod && lhs.maxAnisotropy == rhs.maxAnisotropy &&
           lhs.compareOp == rhs.compareOp && lhs.enableCompare == rhs.enableCompare;
}

[[nodiscard]] inline auto MakeSetupDiagnostic(SetupFeature feature, bool supported,
                                              std::string owner, std::string message)
    -> SetupDiagnostic {
    return SetupDiagnostic{
        .feature = feature,
        .supported = supported,
        .severity =
            supported ? rhi::GpuDiagnosticSeverity::Info : rhi::GpuDiagnosticSeverity::Warning,
        .owner = std::move(owner),
        .message = std::move(message),
    };
}

[[nodiscard]] inline auto RequiresAccelerationStructureFeature(const AllocationDesc& desc) noexcept
    -> bool {
    return desc.resourceKind == AllocationResourceKind::AccelerationStructure ||
           desc.resourceKind == AllocationResourceKind::AccelerationStructureScratch ||
           HasAnyFlag(desc.usage, AllocationUsage::AccelerationStructureInput) ||
           HasAnyFlag(desc.usage, AllocationUsage::AccelerationStructureScratch) ||
           HasAnyFlag(desc.usage, AllocationUsage::AccelerationStructureOutput);
}

struct Runtime::State {
    ~State();
    struct BufferRecord {
        rhi::BufferHandle handle{};
        std::uint64_t bytes = 0;
        std::string debugName;
        RhiRecordState state = RhiRecordState::Live;
        rhi::GpuRetirementToken retireToken{};
    };

    struct TextureRecord {
        rhi::TextureHandle handle{};
        std::uint64_t bytes = 0;
        std::string debugName;
        RhiRecordState state = RhiRecordState::Live;
        rhi::GpuRetirementToken retireToken{};
        std::uint64_t growthRevision = 0;
        std::uint64_t growthBytes = 0;
    };

    struct AllocationRecord {
        AllocationHandle handle{};
        AllocationDesc desc{};
        AllocationRecordState state = AllocationRecordState::Free;
        rhi::GpuRetirementToken retireToken{};
    };

    struct DescriptorRecord {
        DescriptorAllocation allocation{};
        DescriptorRecordState state = DescriptorRecordState::Free;
        rhi::GpuRetirementToken retireToken{};
        std::uint32_t writeGeneration = 0;
        std::string debugName;
    };

    struct BindlessRecord {
        BindlessSlotHandle handle{};
        BindlessRecordState state = BindlessRecordState::Free;
        rhi::GpuRetirementToken retireToken{};
        const char* debugName = nullptr;
        rhi::TextureHandle texture{};
        std::array<rhi::SamplerHandle, 2> samplers{};
        std::uint64_t revision = 0;
    };

    struct IndexedMaterialTable {
        struct Row {
            MaterialRowHandle handle{};
            BindlessRecordState state = BindlessRecordState::Free;
            std::vector<BindlessSlotHandle> dependencies;
            std::uint64_t revision = 0;
        };
        struct CopyRange {
            std::uint64_t offset = 0;
            std::uint64_t size = 0;
        };
        struct Version {
            rhi::BindGroupHandle group{};
            IndexedVersionBuffers buffers{};
            std::uint64_t serial = 0;
            std::uint64_t preparedRevision = 0;
            std::uint64_t submittedRevision = 0;
            std::uint32_t readers = 0;
            std::uint32_t dirtyRows = 0;
            rhi::GpuRetirementToken lastUse{};
            std::vector<CopyRange> copies;
            std::vector<std::pair<std::uint32_t, std::uint64_t>> stagedRows;
            std::vector<std::uint64_t> uploadedRows;
            std::array<std::vector<std::uint64_t>, 4> descriptorRevisions;
            std::vector<MaterialRowHandle> visibleRows;
            std::vector<BindlessSlotHandle> slots;
            std::vector<rhi::TextureHandle> textures;
            std::vector<rhi::SamplerHandle> samplers;

            void ClearSubmittedCopies() {
                if (readers == 0 && submittedRevision != 0) {
                    copies.clear();
                    stagedRows.clear();
                }
            }
        };
        void RetireRow(Row& row);
        ~IndexedMaterialTable();
        rhi::Device* device = nullptr;
        rhi::BindGroupLayoutHandle layout{};
        rhi::BufferHandle selector{};
        std::uint32_t stride = 0;
        std::uint32_t capacity = 0;
        std::vector<std::byte> bytes;
        std::vector<Row> rows;
        std::vector<std::uint32_t> freeRows;
        std::vector<Version> versions;
        std::vector<rhi::BindGroupWrite> writes;
        std::array<std::vector<bool>, 4> seen;
        std::uint64_t snapshotBuilds = 0;
        std::uint64_t submittedRowCopies = 0;
        std::uint64_t descriptorWrites = 0;
    };

    struct BindGroupRecord {
        rhi::BindGroupHandle handle{};
        DescriptorAllocation descriptor{};
        RhiRecordState state = RhiRecordState::Live;
        rhi::GpuRetirementToken retireToken{};
        std::uint32_t writeGeneration = 0;
        std::string debugName;
    };

    struct SamplerCacheRecord {
        rhi::SamplerDesc desc{};
        std::string debugName{};
        rhi::SamplerHandle handle{};
        SamplerCacheRecordState state = SamplerCacheRecordState::Live;
        std::uint32_t refCount = 0;
        rhi::GpuRetirementToken retireToken{};
    };

    struct UploadRecord {
        UploadTicket ticket{};
        UploadPath path = UploadPath::StagingCopy;
        TicketState state = TicketState::Staged;
        // Ticket progression token. Staging ranges live in the linked StagingRingRecord; this
        // token also carries direct-write submissions, which hold no ring range.
        rhi::GpuRetirementToken retireToken{};
        ResourceSubrange target{};
        std::uint64_t size = 0;
        bool flushRequired = false;
        std::uint64_t flushOffset = 0;
        std::uint64_t flushSize = 0;
        bool targetResidencyPublished = false;
        bool reusableQueued = false;
        QueueOwnershipTransfer ownershipTransfer{};
        const char* debugName = nullptr;
    };

    struct ReadbackRecord {
        ReadbackTicket ticket{};
        rhi::BufferHandle buffer{};
        TicketState state = TicketState::Staged;
        rhi::GpuRetirementToken retireToken{};
        std::uint64_t size = 0;
        std::uint64_t byteOffset = 0;
        bool invalidateRequired = false;
        std::uint64_t invalidateOffset = 0;
        std::uint64_t invalidateSize = 0;
        std::uint32_t mappingGeneration = 0;
        bool reusableQueued = false;
        const char* debugName = nullptr;
    };

    struct StagingRingRecord {
        UploadTicket ticket{};
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
        // The range keeps its own completion proof: a failed ticket frees its upload slot for
        // reuse while this reservation must stay until the submitted work retires.
        rhi::GpuRetirementToken retireToken{};
        bool submitted = false;
        // Synchronous chunks share a reservation identity, distinct from logical tickets.
        std::uint64_t reservation = 0;
    };

    rhi::Device* device = nullptr;
    const char* debugName = nullptr;
    DescriptorPoolCapacities descriptorCapacities{};
    DescriptorPoolCapacities descriptorHighWaterMarks{};
    BindlessTableCapacities bindlessCapacities{};
    BindlessTableCapacities bindlessHighWaterMarks{};
    std::uint64_t stagingRingCapacityBytes = 0;
    std::uint64_t stagingRingAlignment = 1;
    std::uint64_t stagingWriteCursor = 0;
    std::uint64_t nextStagingReservation = 1;
    rhi::BufferHandle stagingBuffer{};
    std::thread::id ownerThread{};
    StagingRingDiagnostics stagingDiagnostics{};
    rhi::GpuFrontier lastFrameUploadFrontier{};
    std::uint64_t readbackQueueCapacityBytes = 0;
    MemoryPressureLevel pressureLevel = MemoryPressureLevel::Normal;
    std::function<rhi::GpuMemoryBudgetSnapshot()> budgetProvider{};
    rhi::GpuMemoryBudgetSnapshot memoryBudget{};
    LocalVramBudget localVramBudget{};
    std::uint64_t localGrowthBytesSinceBudgetSample = 0;
    struct PendingBudgetAllocationRelease {
        BudgetAllocationHandle handle;
        std::uint64_t bytes;
    };
    std::vector<PendingBudgetAllocationRelease> pendingBudgetAllocationReleases;
    std::chrono::steady_clock::time_point nextMemoryBudgetSample{};
    bool samplingMemoryBudget = false;
    bool memoryBudgetDeviceLost = false;
    std::function<Result<void>(const rhi::BufferDesc&)> uploadStagingAllocationProbe{};
    std::function<Result<void>(std::string_view)> uploadStagingReservationProbe{};
    UploadSubmissionDiagnostics uploadSubmissionDiagnostics{};

    mutable std::mutex mutex;
    std::vector<BufferRecord> buffers;
    std::vector<TextureRecord> textures;
    std::vector<AllocationRecord> allocations;
    std::vector<DescriptorRecord> descriptors;
    std::array<std::vector<BindlessRecord>, 4> bindlessSlots;
    std::array<std::vector<std::uint32_t>, 4> freeBindlessSlots;
    std::unique_ptr<IndexedMaterialTable> indexedTable;
    std::uint64_t deviceEpoch = 0;
    std::uint64_t indexedRevision = 1;
    std::vector<BindGroupRecord> bindGroups;
    std::vector<SamplerCacheRecord> samplers;
    std::vector<UploadRecord> uploads;
    std::vector<ReadbackRecord> readbacks;
    std::vector<StagingRingRecord> stagingRingRecords;
    std::vector<std::uint32_t> freeUploadIndices;
    std::vector<std::uint32_t> freeReadbackIndices;
};

// Every stored record still reserves its range; records are erased only after completion proof.
[[nodiscard]] inline auto StagingRingInFlightBytes(const auto& state) noexcept -> std::uint64_t {
    std::uint64_t inFlight = 0;
    for (const auto& record : state.stagingRingRecords) {
        inFlight += record.size;
    }
    return inFlight;
}

[[nodiscard]] inline auto FindStagingRingRecordLocked(auto& state, UploadTicket ticket) {
    return std::find_if(state.stagingRingRecords.begin(), state.stagingRingRecords.end(),
                        [ticket](const auto& record) { return record.ticket == ticket; });
}

// Drops the CPU-side staging range record reserved by `ticket`. The caller must hold the state
// mutex and must already have completion proof (synchronous copy or retired GPU progress); ranges
// with pending GPU work must keep their record until CollectRetired observes the retirement.
inline void ReleaseStagingRingRecordLocked(auto& state, UploadTicket ticket) noexcept {
    const auto record = FindStagingRingRecordLocked(state, ticket);
    if (record != state.stagingRingRecords.end()) {
        state.stagingRingRecords.erase(record);
    }
}

[[nodiscard]] inline auto ReadbackQueueInFlightBytes(const auto& state) noexcept -> std::uint64_t {
    std::uint64_t inFlight = 0;
    for (const auto& record : state.readbacks) {
        if (record.state != TicketState::Consumed && record.state != TicketState::Failed) {
            inFlight += record.size;
        }
    }
    return inFlight;
}

inline void QueueReusableUpload(auto& state, auto& record) {
    if (!record.reusableQueued) {
        state.freeUploadIndices.push_back(record.ticket.index);
        record.reusableQueued = true;
    }
}

inline void QueueReusableReadback(auto& state, auto& record) {
    if (!record.reusableQueued) {
        state.freeReadbackIndices.push_back(record.ticket.index);
        record.reusableQueued = true;
    }
}

// Marks a staged ticket failed: publishes no residency, releases an unsubmitted ring range, and
// queues the ticket slot for reuse. Submitted ranges keep their StagingRingRecord until
// CollectRetired observes the retirement.
inline void FailUploadRecordLocked(auto& state, auto& record) {
    record.state = TicketState::Failed;
    record.targetResidencyPublished = false;
    const auto ringRecord = FindStagingRingRecordLocked(state, record.ticket);
    if (ringRecord != state.stagingRingRecords.end() &&
        (!ringRecord->submitted || !ringRecord->retireToken.IsValid())) {
        state.stagingDiagnostics.rollbackReleasedBytes += ringRecord->size;
        state.stagingRingRecords.erase(ringRecord);
    }
    QueueReusableUpload(state, record);
}

// Batch ticket transitions validate every ticket before mutating any of them, so a rejected
// ticket leaves the whole batch unchanged. `validate` sees each resolved record; `apply` receives
// the state and the record of every validated ticket.
template <typename Validate, typename Apply>
[[nodiscard]] inline auto
ValidateAndApplyUploadTicketsLocked(auto& state, std::span<const UploadTicket> tickets,
                                    const char* invalidMessage, Validate&& validate, Apply&& apply)
    -> Result<void> {
    for (const auto ticket : tickets) {
        if (!ticket.IsValid() || ticket.index >= state.uploads.size()) {
            return MakeInvalidDataHandle("GpuUploadTicket");
        }
        const auto& record = state.uploads[ticket.index];
        if (!(record.ticket == ticket) || !validate(record)) {
            return MakeInvalidData(invalidMessage);
        }
    }
    for (const auto ticket : tickets) {
        apply(state, state.uploads[ticket.index]);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto ValidateRuntimeState(const auto& state, const char* operation)
    -> Result<void> {
    if (!state || state->device == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + ": GpuRuntime is not valid",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

template <typename T> [[nodiscard]] inline auto StateError(Result<void>&& validation) -> Result<T> {
    return Result<T>::Err(std::move(validation).TakeError());
}

[[nodiscard]] inline auto ActiveDescriptorCountForScope(const auto& state,
                                                        DescriptorScope scope) noexcept
    -> std::uint32_t {
    std::uint32_t active = 0;
    for (const auto& record : state.descriptors) {
        if (record.state != DescriptorRecordState::Free && record.allocation.scope == scope) {
            ++active;
        }
    }
    return active;
}

[[nodiscard]] inline auto AllocateDescriptorRecordLocked(auto& state,
                                                         const DescriptorSlotDesc& desc)
    -> Result<DescriptorAllocation> {
    const std::uint32_t activeInScope = ActiveDescriptorCountForScope(state, desc.scope);
    const std::uint32_t capacity = DescriptorCapacityFor(state.descriptorCapacities, desc.scope);
    if (activeInScope >= capacity) {
        return Result<DescriptorAllocation>::Err(
            ErrorCode::DescriptorPoolExhausted,
            DescriptorExhaustedMessage(
                desc.scope, desc.kind, capacity,
                DescriptorHighWaterFor(state.descriptorHighWaterMarks, desc.scope)),
            duct::ErrorSubsystem::Rendering);
    }

    for (auto& record : state.descriptors) {
        if (record.state == DescriptorRecordState::Free) {
            record.allocation.scope = desc.scope;
            record.allocation.kind = desc.kind;
            record.state = DescriptorRecordState::Allocated;
            record.debugName = DebugNameOrEmpty(desc.debugName);
            record.retireToken = {};
            SetDescriptorHighWater(state.descriptorHighWaterMarks, desc.scope, activeInScope + 1);
            return Result<DescriptorAllocation>::Ok(record.allocation);
        }
    }

    const auto index = static_cast<std::uint32_t>(state.descriptors.size());
    typename std::remove_reference_t<decltype(state.descriptors)>::value_type record;
    record.allocation = DescriptorAllocation{
        .index = index,
        .generation = 1,
        .scope = desc.scope,
        .kind = desc.kind,
    };
    record.state = DescriptorRecordState::Allocated;
    record.debugName = DebugNameOrEmpty(desc.debugName);
    state.descriptors.push_back(record);
    SetDescriptorHighWater(state.descriptorHighWaterMarks, desc.scope, activeInScope + 1);
    return Result<DescriptorAllocation>::Ok(record.allocation);
}

inline void FreeDescriptorRecordLocked(auto& state, DescriptorAllocation allocation) noexcept {
    if (!allocation.IsValid() || allocation.index >= state.descriptors.size()) {
        return;
    }
    auto& record = state.descriptors[allocation.index];
    if (!(record.allocation == allocation)) {
        return;
    }
    record.state = DescriptorRecordState::Free;
    ++record.allocation.generation;
    record.retireToken = {};
    record.writeGeneration = 0;
    record.debugName.clear();
}

[[nodiscard]] inline auto ActiveStagingFrontier(const auto& state) noexcept -> rhi::GpuFrontier {
    rhi::GpuFrontier active{};
    for (const auto& record : state.stagingRingRecords) {
        if (record.submitted)
            active = rhi::Join(active, record.retireToken.frontier);
    }
    return active;
}

struct StagingSpan {
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    bool wrapped = false;
};

// The active intervals are ordered by start. Scan gaps, not the alignment lattice.
[[nodiscard]] inline auto FindStagingSpanLocked(const auto& state, std::uint64_t alignment,
                                                std::uint64_t minimum, std::uint64_t& largest)
    -> StagingSpan {
    const auto scan = [&](std::uint64_t start) -> StagingSpan {
        const auto gap = [&](std::uint64_t end) -> StagingSpan {
            if (end <= start)
                return {};
            const auto padding = (alignment - start % alignment) % alignment;
            if (padding >= end - start)
                return {};
            const auto bytes = end - start - padding;
            largest = (std::max)(largest, bytes);
            return bytes >= minimum ? StagingSpan{start + padding, bytes} : StagingSpan{};
        };
        for (const auto& record : state.stagingRingRecords) {
            if (const auto result = gap(record.offset); result.size != 0)
                return result;
            start = (std::max)(start, record.offset + record.size);
        }
        return gap(state.stagingRingCapacityBytes);
    };
    if (const auto next = scan(state.stagingWriteCursor); next.size != 0)
        return next;
    if (state.stagingWriteCursor != 0) {
        auto next = scan(0);
        next.wrapped = next.size != 0;
        return next;
    }
    return {};
}

inline void ReserveStagingSpanLocked(auto& state, auto record, bool wrapped) {
    auto& entries = state.stagingRingRecords;
    const auto at = std::ranges::lower_bound(entries, record.offset, {}, &decltype(record)::offset);
    state.stagingWriteCursor = record.offset + record.size;
    entries.insert(at, record);
    state.stagingDiagnostics.peakOccupiedBytes =
        (std::max)(state.stagingDiagnostics.peakOccupiedBytes, StagingRingInFlightBytes(state));
    if (wrapped)
        ++state.stagingDiagnostics.wrapCount;
}

inline void RecordStagingBackpressureLocked(auto& state, std::uint64_t requested,
                                            std::uint64_t largest, const char* target) {
    StagingRingBackpressure record{
        .capacityBytes = state.stagingRingCapacityBytes,
        .requestedBytes = requested,
        .largestContiguousBytes = largest,
        .retryAfterFrontier = ActiveStagingFrontier(state),
        .target = target != nullptr ? target : "",
    };
    for (const auto& range : state.stagingRingRecords) {
        (range.submitted ? record.submittedBytes : record.reservedBytes) += range.size;
    }
    ++state.stagingDiagnostics.ringFullCount;
    state.stagingDiagnostics.lastBackpressure = std::move(record);
}

inline void ReleaseStagingReservationLocked(auto& state, std::uint64_t reservation,
                                            bool rollback) noexcept {
    assert(reservation != 0);
    std::erase_if(state.stagingRingRecords, [&](const auto& range) {
        if (range.reservation != reservation || range.submitted)
            return false;
        if (rollback)
            state.stagingDiagnostics.rollbackReleasedBytes += range.size;
        return true;
    });
}

[[nodiscard]] inline auto ValidateUploadTarget(const UploadDesc& desc) -> Result<void> {
    if (desc.size == 0) {
        return MakeInvalidData("GpuUploadTicket: size must be > 0");
    }
    if (!IsPowerOfTwo(desc.alignment)) {
        return MakeInvalidData("GpuUploadTicket: alignment must be a power of two");
    }
    if (desc.target.byteSize != 0 && desc.size > desc.target.byteSize) {
        return MakeInvalidData("GpuUploadTicket: upload size exceeds target subrange");
    }
    if (desc.target.kind == UploadResourceKind::Texture) {
        auto textureValidation = rhi::Validate(desc.target.textureDesc);
        if (textureValidation.IsErr()) {
            return Result<void>::Err(std::move(textureValidation).TakeError());
        }
        if (rhi::IsDepthFormat(desc.target.textureDesc.format)) {
            return MakeInvalidData("GpuUploadTicket: depth/stencil texture upload is unsupported");
        }
        if (desc.target.subresource.mipLevel >= desc.target.textureDesc.mipLevels) {
            return MakeInvalidData("GpuUploadTicket: texture mipLevel exceeds mipLevels");
        }
        if (desc.target.subresource.arrayLayer >= desc.target.textureDesc.arrayLayers) {
            return MakeInvalidData("GpuUploadTicket: texture arrayLayer exceeds arrayLayers");
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::gpu_runtime
