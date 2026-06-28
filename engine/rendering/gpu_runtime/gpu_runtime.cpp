#include "engine/rendering/gpu_runtime/gpu_runtime.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <limits>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace duct::gpu_runtime {

namespace {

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

enum class SamplerCacheRecordState : std::uint8_t {
    Live,
    Retired,
};

[[nodiscard]] auto MakeInvalidData(std::string message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, std::move(message));
}

[[nodiscard]] auto MakeInvalidDataHandle(const char* label) -> Result<void> {
    return MakeInvalidData(std::string(label) + ": stale or invalid handle");
}

[[nodiscard]] auto IsPowerOfTwo(std::uint64_t value) noexcept -> bool {
    return value != 0 && (value & (value - 1U)) == 0;
}

[[nodiscard]] auto AlignDown(std::uint64_t value, std::uint64_t alignment) noexcept
    -> std::uint64_t {
    return alignment <= 1 ? value : value - (value % alignment);
}

[[nodiscard]] auto AlignUp(std::uint64_t value, std::uint64_t alignment) noexcept -> std::uint64_t {
    if (alignment <= 1) {
        return value;
    }
    const std::uint64_t remainder = value % alignment;
    if (remainder == 0) {
        return value;
    }
    return value + (alignment - remainder);
}

[[nodiscard]] auto ComputeVisibilityRange(std::uint64_t offset, std::uint64_t size,
                                          std::uint64_t atomSize) noexcept
    -> std::pair<std::uint64_t, std::uint64_t> {
    const std::uint64_t alignment = atomSize == 0 ? 1 : atomSize;
    const std::uint64_t alignedOffset = AlignDown(offset, alignment);
    const std::uint64_t alignedEnd = AlignUp(offset + size, alignment);
    return {alignedOffset, alignedEnd - alignedOffset};
}

[[nodiscard]] auto UploadBytesPerPixel(rhi::Format format) -> Result<std::uint32_t> {
    switch (format) {
    case rhi::Format::B8G8R8A8_UNorm:
    case rhi::Format::R8G8B8A8_UNorm:
    case rhi::Format::B8G8R8A8_SRGB:
    case rhi::Format::R8G8B8A8_SRGB:
    case rhi::Format::R16G16_SFloat:
        return Result<std::uint32_t>::Ok(4);
    case rhi::Format::R16G16B16A16_SFloat:
        return Result<std::uint32_t>::Ok(8);
    case rhi::Format::D32_SFloat:
    case rhi::Format::D16_UNorm:
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: depth/stencil upload is unsupported");
    case rhi::Format::Undefined:
        break;
    }
    return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                      "GpuTextureUploadLayout: format is unsupported");
}

[[nodiscard]] auto DescriptorScopeName(DescriptorScope scope) noexcept -> const char* {
    switch (scope) {
    case DescriptorScope::Global:
        return "Global";
    case DescriptorScope::Frame:
        return "Frame";
    case DescriptorScope::Transient:
        return "Transient";
    }
    return "Unknown";
}

[[nodiscard]] auto DescriptorKindName(DescriptorKind kind) noexcept -> const char* {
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

[[nodiscard]] auto BindlessKindName(BindlessResourceKind kind) noexcept -> const char* {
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

[[nodiscard]] auto BindlessTableName(BindlessResourceKind kind) noexcept -> const char* {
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

[[nodiscard]] auto AllocationResourceKindName(GpuAllocationResourceKind kind) noexcept
    -> const char* {
    switch (kind) {
    case GpuAllocationResourceKind::Unknown:
        return "Unknown";
    case GpuAllocationResourceKind::StagingChunk:
        return "StagingChunk";
    case GpuAllocationResourceKind::ReadbackChunk:
        return "ReadbackChunk";
    case GpuAllocationResourceKind::PlacedTransientBuffer:
        return "PlacedTransientBuffer";
    case GpuAllocationResourceKind::PlacedTransientTexture:
        return "PlacedTransientTexture";
    case GpuAllocationResourceKind::AccelerationStructure:
        return "AccelerationStructure";
    case GpuAllocationResourceKind::AccelerationStructureScratch:
        return "AccelerationStructureScratch";
    case GpuAllocationResourceKind::TiledTexture:
        return "TiledTexture";
    case GpuAllocationResourceKind::VirtualTexture:
        return "VirtualTexture";
    }
    return "Unknown";
}

[[nodiscard]] auto IsTransientSuballocation(GpuAllocationResourceKind kind) noexcept -> bool {
    return kind == GpuAllocationResourceKind::PlacedTransientBuffer ||
           kind == GpuAllocationResourceKind::PlacedTransientTexture;
}

[[nodiscard]] auto DebugNameOrEmpty(const char* debugName) -> std::string {
    return debugName == nullptr ? std::string{} : std::string(debugName);
}

[[nodiscard]] auto IsCriticalPressure(GpuMemoryPressureLevel level) noexcept -> bool {
    return static_cast<std::uint8_t>(level) >=
           static_cast<std::uint8_t>(GpuMemoryPressureLevel::Critical);
}

[[nodiscard]] auto DescriptorCapacityFor(const DescriptorPoolCapacities& capacities,
                                         DescriptorScope scope) noexcept -> std::uint32_t {
    switch (scope) {
    case DescriptorScope::Global:
        return capacities.global;
    case DescriptorScope::Frame:
        return capacities.frame;
    case DescriptorScope::Transient:
        return capacities.transient;
    }
    return 0;
}

[[nodiscard]] auto DescriptorHighWaterFor(const DescriptorPoolCapacities& highWater,
                                          DescriptorScope scope) noexcept -> std::uint32_t {
    return DescriptorCapacityFor(highWater, scope);
}

void SetDescriptorHighWater(DescriptorPoolCapacities& highWater, DescriptorScope scope,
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
    }
}

[[nodiscard]] auto BindlessCapacityFor(const BindlessTableCapacities& capacities,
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

void SetBindlessHighWater(BindlessTableCapacities& highWater, BindlessResourceKind kind,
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

[[nodiscard]] auto DescriptorExhaustedMessage(DescriptorScope scope, DescriptorKind kind,
                                              std::uint32_t capacity, std::uint32_t highWater)
    -> std::string {
    return std::string("GpuRuntime descriptor pool exhausted: scope=") +
           DescriptorScopeName(scope) + ", type=" + DescriptorKindName(kind) +
           ", capacity=" + std::to_string(capacity) + ", highWater=" + std::to_string(highWater);
}

[[nodiscard]] auto BindlessExhaustedMessage(BindlessResourceKind kind, std::uint32_t capacity,
                                            std::uint32_t highWater) -> std::string {
    return std::string("GpuRuntime bindless table exhausted: table=") + BindlessTableName(kind) +
           ", type=" + BindlessKindName(kind) + ", capacity=" + std::to_string(capacity) +
           ", highWater=" + std::to_string(highWater);
}

[[nodiscard]] auto StagingRingFullMessage(std::uint64_t capacity, std::uint64_t inFlight,
                                          std::uint64_t requested, rhi::GpuProgressValue retryAfter)
    -> std::string {
    return "GpuRuntime staging ring full: capacity=" + std::to_string(capacity) +
           ", inFlight=" + std::to_string(inFlight) + ", requested=" + std::to_string(requested) +
           ", retryAfterProgress=" + std::to_string(retryAfter.value);
}

[[nodiscard]] auto SamplerDescEqual(const rhi::SamplerDesc& lhs,
                                    const rhi::SamplerDesc& rhs) noexcept -> bool {
    return lhs.minFilter == rhs.minFilter && lhs.magFilter == rhs.magFilter &&
           lhs.mipFilter == rhs.mipFilter && lhs.addressU == rhs.addressU &&
           lhs.addressV == rhs.addressV && lhs.addressW == rhs.addressW &&
           lhs.mipLodBias == rhs.mipLodBias && lhs.minLod == rhs.minLod &&
           lhs.maxLod == rhs.maxLod && lhs.maxAnisotropy == rhs.maxAnisotropy &&
           lhs.compareOp == rhs.compareOp && lhs.enableCompare == rhs.enableCompare;
}

[[nodiscard]] auto MakeSetupDiagnostic(GpuRuntimeSetupFeature feature, bool supported,
                                       std::string owner, std::string message)
    -> GpuRuntimeSetupDiagnostic {
    return GpuRuntimeSetupDiagnostic{
        .feature = feature,
        .supported = supported,
        .severity =
            supported ? rhi::GpuDiagnosticSeverity::Info : rhi::GpuDiagnosticSeverity::Warning,
        .owner = std::move(owner),
        .message = std::move(message),
    };
}

[[nodiscard]] auto RequiresAccelerationStructureFeature(const GpuAllocationDesc& desc) noexcept
    -> bool {
    return desc.resourceKind == GpuAllocationResourceKind::AccelerationStructure ||
           desc.resourceKind == GpuAllocationResourceKind::AccelerationStructureScratch ||
           HasAnyFlag(desc.usage, GpuAllocationUsage::AccelerationStructureInput) ||
           HasAnyFlag(desc.usage, GpuAllocationUsage::AccelerationStructureScratch) ||
           HasAnyFlag(desc.usage, GpuAllocationUsage::AccelerationStructureOutput);
}

} // namespace

struct GpuRuntime::State {
    struct AllocationRecord {
        GpuAllocationHandle handle{};
        GpuAllocationDesc desc{};
        bool live = false;
    };

    struct DescriptorRecord {
        DescriptorAllocation allocation{};
        DescriptorRecordState state = DescriptorRecordState::Free;
        rhi::GpuRetirementToken retireToken{};
        std::uint32_t writeGeneration = 0;
        const char* debugName = nullptr;
    };

    struct BindlessRecord {
        BindlessSlotHandle handle{};
        BindlessRecordState state = BindlessRecordState::Free;
        rhi::GpuRetirementToken retireToken{};
        const char* debugName = nullptr;
    };

    struct SamplerCacheRecord {
        rhi::SamplerDesc desc{};
        rhi::SamplerHandle handle{};
        SamplerCacheRecordState state = SamplerCacheRecordState::Live;
        std::uint32_t refCount = 0;
        rhi::GpuRetirementToken retireToken{};
    };

    struct UploadRecord {
        GpuUploadTicket ticket{};
        UploadPath path = UploadPath::StagingCopy;
        GpuTicketState state = GpuTicketState::Staged;
        rhi::GpuRetirementToken retireToken{};
        GpuResourceSubrange target{};
        std::uint64_t size = 0;
        std::uint64_t stagingOffset = 0;
        std::uint64_t stagingAllocatedBytes = 0;
        bool ownsStagingBytes = false;
        bool flushRequired = false;
        std::uint64_t flushOffset = 0;
        std::uint64_t flushSize = 0;
        bool targetResidencyPublished = false;
        QueueOwnershipTransfer ownershipTransfer{};
        const char* debugName = nullptr;
    };

    struct ReadbackRecord {
        GpuReadbackTicket ticket{};
        GpuTicketState state = GpuTicketState::Staged;
        rhi::GpuRetirementToken retireToken{};
        std::uint64_t size = 0;
        std::uint64_t byteOffset = 0;
        bool invalidateRequired = false;
        std::uint64_t invalidateOffset = 0;
        std::uint64_t invalidateSize = 0;
        std::uint32_t mappingGeneration = 0;
        const char* debugName = nullptr;
    };

    struct StagingRingRecord {
        GpuUploadTicket ticket{};
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
        rhi::GpuRetirementToken retireToken{};
        bool submitted = false;
        bool active = false;
    };

    rhi::RHIDevice* device = nullptr;
    const char* debugName = nullptr;
    DescriptorPoolCapacities descriptorCapacities{};
    DescriptorPoolCapacities descriptorHighWaterMarks{};
    BindlessTableCapacities bindlessCapacities{};
    BindlessTableCapacities bindlessHighWaterMarks{};
    std::uint64_t stagingRingCapacityBytes = 0;
    std::uint64_t stagingRingAlignment = 1;
    std::uint64_t readbackQueueCapacityBytes = 0;
    GpuMemoryPressureLevel pressureLevel = GpuMemoryPressureLevel::Normal;
    std::function<rhi::GpuMemoryBudgetSnapshot()> budgetProvider{};

    mutable std::mutex mutex;
    std::vector<AllocationRecord> allocations;
    std::vector<DescriptorRecord> descriptors;
    std::vector<BindlessRecord> bindlessSlots;
    std::vector<SamplerCacheRecord> samplers;
    std::vector<UploadRecord> uploads;
    std::vector<ReadbackRecord> readbacks;
    std::vector<StagingRingRecord> stagingRingRecords;
};

[[nodiscard]] auto StagingRingInFlightBytes(const auto& state) noexcept -> std::uint64_t {
    std::uint64_t inFlight = 0;
    for (const auto& record : state.stagingRingRecords) {
        if (record.active) {
            inFlight += record.size;
        }
    }
    return inFlight;
}

[[nodiscard]] auto ReadbackQueueInFlightBytes(const auto& state) noexcept -> std::uint64_t {
    std::uint64_t inFlight = 0;
    for (const auto& record : state.readbacks) {
        if (record.state != GpuTicketState::Consumed && record.state != GpuTicketState::Failed) {
            inFlight += record.size;
        }
    }
    return inFlight;
}

[[nodiscard]] auto EarliestActiveStagingProgress(const auto& state) noexcept
    -> rhi::GpuProgressValue {
    rhi::GpuProgressValue earliest{};
    for (const auto& record : state.stagingRingRecords) {
        if (!record.active || !record.submitted || !record.retireToken.IsValid()) {
            continue;
        }
        if (!earliest.IsValid() || record.retireToken.progress < earliest) {
            earliest = record.retireToken.progress;
        }
    }
    return earliest;
}

[[nodiscard]] auto RangesOverlap(std::uint64_t aOffset, std::uint64_t aSize, std::uint64_t bOffset,
                                 std::uint64_t bSize) noexcept -> bool {
    return aOffset < bOffset + bSize && bOffset < aOffset + aSize;
}

[[nodiscard]] auto TryAllocateStagingRingRange(const auto& state, std::uint64_t alignedSize,
                                               std::uint64_t requiredAlignment)
    -> Result<std::uint64_t> {
    if (alignedSize > state.stagingRingCapacityBytes) {
        return Result<std::uint64_t>::Err(
            ErrorCode::OutOfMemory,
            StagingRingFullMessage(state.stagingRingCapacityBytes, StagingRingInFlightBytes(state),
                                   alignedSize, EarliestActiveStagingProgress(state)));
    }

    const std::uint64_t inFlight = StagingRingInFlightBytes(state);
    if (alignedSize > state.stagingRingCapacityBytes - inFlight) {
        return Result<std::uint64_t>::Err(
            ErrorCode::OutOfMemory,
            StagingRingFullMessage(state.stagingRingCapacityBytes, inFlight, alignedSize,
                                   EarliestActiveStagingProgress(state)));
    }

    for (std::uint64_t candidate = 0; candidate + alignedSize <= state.stagingRingCapacityBytes;
         candidate += requiredAlignment) {
        bool overlaps = false;
        for (const auto& record : state.stagingRingRecords) {
            if (record.active &&
                RangesOverlap(candidate, alignedSize, record.offset, record.size)) {
                overlaps = true;
                break;
            }
        }
        if (!overlaps) {
            return Result<std::uint64_t>::Ok(candidate);
        }
    }

    return Result<std::uint64_t>::Err(ErrorCode::OutOfMemory,
                                      StagingRingFullMessage(state.stagingRingCapacityBytes,
                                                             inFlight, alignedSize,
                                                             EarliestActiveStagingProgress(state)));
}

[[nodiscard]] auto ValidateUploadTarget(const GpuUploadDesc& desc) -> Result<void> {
    if (desc.size == 0) {
        return MakeInvalidData("GpuUploadTicket: size must be > 0");
    }
    if (!IsPowerOfTwo(desc.alignment)) {
        return MakeInvalidData("GpuUploadTicket: alignment must be a power of two");
    }
    if (desc.target.byteSize != 0 && desc.size > desc.target.byteSize) {
        return MakeInvalidData("GpuUploadTicket: upload size exceeds target subrange");
    }
    if (desc.target.kind == GpuUploadResourceKind::Texture) {
        auto textureValidation = rhi::Validate(desc.target.textureDesc);
        if (textureValidation.IsErr()) {
            return Result<void>::Err(textureValidation.GetError(),
                                     std::string(textureValidation.GetMessage()));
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

GpuRuntime::GpuRuntime(const GpuRuntimeCreateDesc& desc) : state_(std::make_shared<State>()) {
    state_->device = desc.device;
    state_->debugName = desc.debugName;
    state_->descriptorCapacities = desc.descriptorPools;
    state_->bindlessCapacities = desc.bindlessTables;
    state_->stagingRingCapacityBytes = desc.stagingRingCapacityBytes;
    state_->stagingRingAlignment = desc.stagingRingAlignment;
    state_->readbackQueueCapacityBytes = desc.readbackQueueCapacityBytes;
    state_->pressureLevel = desc.deterministicPressureLevel;
    state_->budgetProvider = desc.budgetProvider;
}

auto GpuRuntime::Create(const GpuRuntimeCreateDesc& desc) -> Result<GpuRuntime> {
    if (desc.device == nullptr) {
        return Result<GpuRuntime>::Err(ErrorCode::InvalidData,
                                       "GpuRuntimeCreateDesc: device must not be null");
    }
    if (desc.descriptorPools.global == 0 || desc.descriptorPools.frame == 0 ||
        desc.descriptorPools.transient == 0) {
        return Result<GpuRuntime>::Err(
            ErrorCode::InvalidData, "GpuRuntimeCreateDesc: descriptor pool capacities must be > 0");
    }
    if (desc.bindlessTables.sampledTextures == 0 || desc.bindlessTables.storageTextures == 0 ||
        desc.bindlessTables.buffers == 0 || desc.bindlessTables.samplers == 0) {
        return Result<GpuRuntime>::Err(
            ErrorCode::InvalidData, "GpuRuntimeCreateDesc: bindless table capacities must be > 0");
    }
    if (desc.stagingRingCapacityBytes == 0 || !IsPowerOfTwo(desc.stagingRingAlignment)) {
        return Result<GpuRuntime>::Err(
            ErrorCode::InvalidData,
            "GpuRuntimeCreateDesc: staging ring capacity and alignment must be valid");
    }
    if (desc.readbackQueueCapacityBytes == 0) {
        return Result<GpuRuntime>::Err(ErrorCode::InvalidData,
                                       "GpuRuntimeCreateDesc: readback queue capacity must be > 0");
    }
    return Result<GpuRuntime>::Ok(GpuRuntime(desc));
}

auto GpuRuntime::GetDevice() const noexcept -> rhi::RHIDevice& {
    return *state_->device;
}

auto GpuRuntime::DebugName() const noexcept -> const char* {
    return state_->debugName;
}

auto GpuRuntime::TrackAllocation(const GpuAllocationDesc& desc) -> Result<GpuAllocationHandle> {
    if (desc.size == 0) {
        return Result<GpuAllocationHandle>::Err(ErrorCode::InvalidData,
                                                "GpuAllocationDesc: size must be > 0");
    }
    if (!IsPowerOfTwo(desc.alignment)) {
        return Result<GpuAllocationHandle>::Err(
            ErrorCode::InvalidData, "GpuAllocationDesc: alignment must be power of two");
    }
    if (desc.usage == GpuAllocationUsage::None) {
        return Result<GpuAllocationHandle>::Err(ErrorCode::InvalidData,
                                                "GpuAllocationDesc: usage must not be None");
    }
    if (desc.resourceKind == GpuAllocationResourceKind::Unknown) {
        return Result<GpuAllocationHandle>::Err(ErrorCode::InvalidData,
                                                "GpuAllocationDesc: resource kind must be known");
    }
    const auto& profile = state_->device->GetFeatureProfile();
    if (HasAnyFlag(desc.usage, GpuAllocationUsage::DeviceAddressable) &&
        !profile.supportsBufferDeviceAddress) {
        return Result<GpuAllocationHandle>::Err(
            ErrorCode::InvalidData,
            "GpuAllocationDesc: DeviceAddressable usage requires named buffer-device-address / GPU "
            "virtual address capability");
    }
    if (RequiresAccelerationStructureFeature(desc) && !profile.supportsAccelerationStructures) {
        return Result<GpuAllocationHandle>::Err(
            ErrorCode::InvalidData,
            "GpuAllocationDesc: acceleration-structure memory requires setup-time AS support");
    }
    if (desc.allocationStrategy == GpuAllocationStrategy::SparseTiledBinding) {
        if (desc.resourceKind != GpuAllocationResourceKind::TiledTexture &&
            desc.resourceKind != GpuAllocationResourceKind::VirtualTexture) {
            return Result<GpuAllocationHandle>::Err(
                ErrorCode::InvalidData,
                "GpuAllocationDesc: sparse/tiled allocation strategy is only valid for tiled or "
                "virtual textures");
        }
        return Result<GpuAllocationHandle>::Err(
            ErrorCode::InvalidData,
            "GpuAllocationDesc: sparse/tiled binding is an independent future allocation strategy "
            "and is unsupported by current backend setup");
    }

    std::lock_guard lock(state_->mutex);
    for (auto& record : state_->allocations) {
        if (!record.live) {
            ++record.handle.generation;
            record.handle.kind = desc.resourceKind;
            record.desc = desc;
            record.live = true;
            return Result<GpuAllocationHandle>::Ok(record.handle);
        }
    }

    const auto index = static_cast<std::uint32_t>(state_->allocations.size());
    State::AllocationRecord record;
    record.handle = GpuAllocationHandle{
        .index = index,
        .generation = 1,
        .kind = desc.resourceKind,
    };
    record.desc = desc;
    record.live = true;
    state_->allocations.push_back(record);
    return Result<GpuAllocationHandle>::Ok(record.handle);
}

auto GpuRuntime::ReleaseAllocation(GpuAllocationHandle handle) -> Result<void> {
    std::lock_guard lock(state_->mutex);
    if (!handle.IsValid() || handle.index >= state_->allocations.size()) {
        return MakeInvalidDataHandle("GpuAllocationHandle");
    }
    auto& record = state_->allocations[handle.index];
    if (!record.live || !(record.handle == handle)) {
        return MakeInvalidDataHandle("GpuAllocationHandle");
    }
    record.live = false;
    return Result<void>::Ok();
}

auto GpuRuntime::AllocateDescriptor(const DescriptorSlotDesc& desc)
    -> Result<DescriptorAllocation> {
    std::lock_guard lock(state_->mutex);
    std::uint32_t activeInScope = 0;
    for (const auto& record : state_->descriptors) {
        if (record.state != DescriptorRecordState::Free && record.allocation.scope == desc.scope) {
            ++activeInScope;
        }
    }
    const std::uint32_t capacity = DescriptorCapacityFor(state_->descriptorCapacities, desc.scope);
    if (activeInScope >= capacity) {
        return Result<DescriptorAllocation>::Err(
            ErrorCode::DescriptorPoolExhausted,
            DescriptorExhaustedMessage(
                desc.scope, desc.kind, capacity,
                DescriptorHighWaterFor(state_->descriptorHighWaterMarks, desc.scope)));
    }

    for (auto& record : state_->descriptors) {
        if (record.state == DescriptorRecordState::Free) {
            record.allocation.scope = desc.scope;
            record.allocation.kind = desc.kind;
            record.state = DescriptorRecordState::Allocated;
            record.debugName = desc.debugName;
            record.retireToken = {};
            SetDescriptorHighWater(state_->descriptorHighWaterMarks, desc.scope, activeInScope + 1);
            return Result<DescriptorAllocation>::Ok(record.allocation);
        }
    }

    const auto index = static_cast<std::uint32_t>(state_->descriptors.size());
    State::DescriptorRecord record;
    record.allocation = DescriptorAllocation{
        .index = index,
        .generation = 1,
        .scope = desc.scope,
        .kind = desc.kind,
    };
    record.state = DescriptorRecordState::Allocated;
    record.debugName = desc.debugName;
    state_->descriptors.push_back(record);
    SetDescriptorHighWater(state_->descriptorHighWaterMarks, desc.scope, activeInScope + 1);
    return Result<DescriptorAllocation>::Ok(record.allocation);
}

auto GpuRuntime::BeginDescriptorWrite(DescriptorAllocation allocation)
    -> Result<DescriptorWriteToken> {
    std::lock_guard lock(state_->mutex);
    if (!allocation.IsValid() || allocation.index >= state_->descriptors.size()) {
        return Result<DescriptorWriteToken>::Err(ErrorCode::InvalidData,
                                                 "DescriptorAllocation: stale or invalid handle");
    }
    auto& record = state_->descriptors[allocation.index];
    if (!(record.allocation == allocation) || record.state == DescriptorRecordState::Free ||
        record.state == DescriptorRecordState::Retired) {
        return Result<DescriptorWriteToken>::Err(ErrorCode::InvalidData,
                                                 "DescriptorAllocation: stale or retired handle");
    }
    if (record.state == DescriptorRecordState::Writing) {
        return Result<DescriptorWriteToken>::Err(
            ErrorCode::InvalidData,
            "DescriptorAllocation: same slot write already has an active token");
    }

    record.state = DescriptorRecordState::Writing;
    ++record.writeGeneration;
    return Result<DescriptorWriteToken>::Ok(DescriptorWriteToken{
        .allocation = allocation,
        .writeGeneration = record.writeGeneration,
    });
}

auto GpuRuntime::CommitDescriptorWrite(DescriptorWriteToken token) -> Result<void> {
    std::lock_guard lock(state_->mutex);
    const auto allocation = token.allocation;
    if (!allocation.IsValid() || allocation.index >= state_->descriptors.size()) {
        return MakeInvalidDataHandle("DescriptorAllocation");
    }
    auto& record = state_->descriptors[allocation.index];
    if (!(record.allocation == allocation) || record.state != DescriptorRecordState::Writing ||
        record.writeGeneration != token.writeGeneration) {
        return MakeInvalidData("DescriptorAllocation: invalid descriptor write token");
    }

    record.state = DescriptorRecordState::Resident;
    return Result<void>::Ok();
}

auto GpuRuntime::RetireDescriptor(DescriptorAllocation allocation, rhi::GpuRetirementToken token)
    -> Result<void> {
    if (!token.IsValid()) {
        return MakeInvalidData("DescriptorAllocation: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    if (!allocation.IsValid() || allocation.index >= state_->descriptors.size()) {
        return MakeInvalidDataHandle("DescriptorAllocation");
    }
    auto& record = state_->descriptors[allocation.index];
    if (!(record.allocation == allocation) || record.state == DescriptorRecordState::Free ||
        record.state == DescriptorRecordState::Retired ||
        record.state == DescriptorRecordState::Writing) {
        return MakeInvalidDataHandle("DescriptorAllocation");
    }

    record.state = DescriptorRecordState::Retired;
    record.retireToken = token;
    return Result<void>::Ok();
}

auto GpuRuntime::AllocateBindlessSlot(const BindlessSlotDesc& desc) -> Result<BindlessSlotHandle> {
    std::lock_guard lock(state_->mutex);
    std::uint32_t activeInTable = 0;
    for (const auto& record : state_->bindlessSlots) {
        if (record.state != BindlessRecordState::Free && record.handle.kind == desc.kind) {
            ++activeInTable;
        }
    }
    const std::uint32_t capacity = BindlessCapacityFor(state_->bindlessCapacities, desc.kind);
    if (activeInTable >= capacity) {
        return Result<BindlessSlotHandle>::Err(
            ErrorCode::DescriptorPoolExhausted,
            BindlessExhaustedMessage(
                desc.kind, capacity,
                BindlessCapacityFor(state_->bindlessHighWaterMarks, desc.kind)));
    }

    for (auto& record : state_->bindlessSlots) {
        if (record.state == BindlessRecordState::Free) {
            record.handle.kind = desc.kind;
            record.state = BindlessRecordState::Allocated;
            record.debugName = desc.debugName;
            record.retireToken = {};
            SetBindlessHighWater(state_->bindlessHighWaterMarks, desc.kind, activeInTable + 1);
            return Result<BindlessSlotHandle>::Ok(record.handle);
        }
    }

    const auto index = static_cast<std::uint32_t>(state_->bindlessSlots.size());
    State::BindlessRecord record;
    record.handle = BindlessSlotHandle{
        .index = index,
        .generation = 1,
        .kind = desc.kind,
    };
    record.state = BindlessRecordState::Allocated;
    record.debugName = desc.debugName;
    state_->bindlessSlots.push_back(record);
    SetBindlessHighWater(state_->bindlessHighWaterMarks, desc.kind, activeInTable + 1);
    return Result<BindlessSlotHandle>::Ok(record.handle);
}

auto GpuRuntime::UpdateBindlessSlot(BindlessSlotHandle handle) -> Result<void> {
    std::lock_guard lock(state_->mutex);
    if (!handle.IsValid() || handle.index >= state_->bindlessSlots.size()) {
        return MakeInvalidDataHandle("BindlessSlotHandle");
    }
    auto& record = state_->bindlessSlots[handle.index];
    if (!(record.handle == handle) || record.state == BindlessRecordState::Free ||
        record.state == BindlessRecordState::Retired) {
        return MakeInvalidDataHandle("BindlessSlotHandle");
    }
    record.state = BindlessRecordState::Resident;
    return Result<void>::Ok();
}

auto GpuRuntime::FreeBindlessSlot(BindlessSlotHandle handle, rhi::GpuRetirementToken token)
    -> Result<void> {
    if (!token.IsValid()) {
        return MakeInvalidData("BindlessSlotHandle: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    if (!handle.IsValid() || handle.index >= state_->bindlessSlots.size()) {
        return MakeInvalidDataHandle("BindlessSlotHandle");
    }
    auto& record = state_->bindlessSlots[handle.index];
    if (!(record.handle == handle) || record.state == BindlessRecordState::Free ||
        record.state == BindlessRecordState::Retired) {
        return MakeInvalidDataHandle("BindlessSlotHandle");
    }
    record.state = BindlessRecordState::Retired;
    record.retireToken = token;
    return Result<void>::Ok();
}

auto GpuRuntime::AcquireSampler(const rhi::SamplerDesc& desc) -> Result<rhi::SamplerHandle> {
    std::lock_guard lock(state_->mutex);
    for (auto& record : state_->samplers) {
        if (SamplerDescEqual(record.desc, desc)) {
            record.state = SamplerCacheRecordState::Live;
            record.retireToken = {};
            ++record.refCount;
            return Result<rhi::SamplerHandle>::Ok(record.handle);
        }
    }

    auto createResult = state_->device->CreateSampler(desc);
    if (createResult.IsErr()) {
        return Result<rhi::SamplerHandle>::Err(createResult.GetError(),
                                               std::string(createResult.GetMessage()));
    }
    State::SamplerCacheRecord record;
    record.desc = desc;
    record.handle = createResult.Unwrap();
    record.refCount = 1;
    state_->samplers.push_back(record);
    return Result<rhi::SamplerHandle>::Ok(record.handle);
}

auto GpuRuntime::ReleaseSampler(rhi::SamplerHandle handle, rhi::GpuRetirementToken token)
    -> Result<void> {
    if (!token.IsValid()) {
        return MakeInvalidData("SamplerCache: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    auto recordIt = std::find_if(
        state_->samplers.begin(), state_->samplers.end(),
        [handle](const State::SamplerCacheRecord& record) { return record.handle == handle; });
    if (recordIt == state_->samplers.end()) {
        return MakeInvalidData("SamplerCache: stale or invalid sampler handle");
    }
    if (recordIt->refCount == 0) {
        return MakeInvalidData("SamplerCache: sampler release already retired");
    }

    --recordIt->refCount;
    if (recordIt->refCount == 0) {
        recordIt->state = SamplerCacheRecordState::Retired;
        recordIt->retireToken = token;
    }
    return Result<void>::Ok();
}

auto GpuRuntime::StageUpload(const GpuUploadDesc& desc) -> Result<GpuUploadTicket> {
    auto targetValidation = ValidateUploadTarget(desc);
    if (targetValidation.IsErr()) {
        return Result<GpuUploadTicket>::Err(targetValidation.GetError(),
                                            std::string(targetValidation.GetMessage()));
    }

    std::lock_guard lock(state_->mutex);
    if (desc.path == UploadPath::DirectWriteDeviceLocalHostVisible && desc.target.resident) {
        if (!desc.target.lastUseProgress.IsValid()) {
            return Result<GpuUploadTicket>::Err(
                ErrorCode::InvalidData,
                "GpuUploadTicket: direct-write update requires explicit last-use progress; use "
                "StagingCopy or a per-frame/ring-buffered update path");
        }
        if (!state_->device->IsGpuProgressRetired(desc.target.lastUseProgress)) {
            return Result<GpuUploadTicket>::Err(
                ErrorCode::InvalidData,
                "GpuUploadTicket: direct-write update requires retired last-use progress; use "
                "StagingCopy or a per-frame/ring-buffered update path");
        }
    }

    std::uint64_t stagingOffset = 0;
    std::uint64_t stagingAllocatedBytes = 0;
    bool ownsStagingBytes = false;
    if (desc.path == UploadPath::StagingCopy) {
        const std::uint64_t alignment = (std::max)(state_->stagingRingAlignment, desc.alignment);
        stagingAllocatedBytes = AlignUp(desc.size, alignment);
        auto offsetResult = TryAllocateStagingRingRange(*state_, stagingAllocatedBytes, alignment);
        if (offsetResult.IsErr()) {
            return Result<GpuUploadTicket>::Err(offsetResult.GetError(),
                                                std::string(offsetResult.GetMessage()));
        }
        stagingOffset = offsetResult.Unwrap();
        ownsStagingBytes = true;
    }

    const auto index = static_cast<std::uint32_t>(state_->uploads.size());
    State::UploadRecord record;
    record.ticket = GpuUploadTicket{.index = index, .generation = 1};
    record.path = desc.path;
    record.state = GpuTicketState::Staged;
    record.target = desc.target;
    record.size = desc.size;
    record.stagingOffset = stagingOffset;
    record.stagingAllocatedBytes = stagingAllocatedBytes;
    record.ownsStagingBytes = ownsStagingBytes;
    record.ownershipTransfer = desc.ownershipTransfer;
    record.debugName = desc.debugName;

    if (desc.path == UploadPath::DirectWriteDeviceLocalHostVisible &&
        desc.mappingCoherency == rhi::GpuMappingCoherency::ExplicitFlushRequired) {
        const auto [flushOffset, flushSize] =
            ComputeVisibilityRange(desc.target.byteOffset, desc.size,
                                   state_->device->GetFeatureProfile().limits.nonCoherentAtomSize);
        record.flushRequired = true;
        record.flushOffset = flushOffset;
        record.flushSize = flushSize;
    }

    state_->uploads.push_back(record);
    if (ownsStagingBytes) {
        State::StagingRingRecord ringRecord;
        ringRecord.ticket = record.ticket;
        ringRecord.offset = stagingOffset;
        ringRecord.size = stagingAllocatedBytes;
        ringRecord.active = true;
        state_->stagingRingRecords.push_back(ringRecord);
    }
    return Result<GpuUploadTicket>::Ok(record.ticket);
}

auto GpuRuntime::StageUpload(UploadPath path, std::uint64_t size, const char* debugName)
    -> Result<GpuUploadTicket> {
    return StageUpload(GpuUploadDesc{
        .path = path,
        .target = GpuResourceSubrange{.kind = GpuUploadResourceKind::Buffer, .byteSize = size},
        .size = size,
        .debugName = debugName,
    });
}

auto GpuRuntime::AdvanceUploadSubmittedFromWorker(GpuUploadTicket /*ticket*/,
                                                  rhi::GpuRetirementToken /*token*/)
    -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData,
                             "GpuUploadTicket: Submitted advancement is render-owner-only");
}

auto GpuRuntime::AdvanceUploadSubmittedByRenderOwner(GpuUploadTicket ticket,
                                                     rhi::GpuRetirementToken token)
    -> Result<void> {
    if (!token.IsValid()) {
        return MakeInvalidData("GpuUploadTicket: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return MakeInvalidDataHandle("GpuUploadTicket");
    }
    auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket) || record.state != GpuTicketState::Staged) {
        return MakeInvalidData("GpuUploadTicket: upload must be Staged before submit");
    }

    record.retireToken = token;
    record.state = GpuTicketState::Submitted;
    for (auto& ringRecord : state_->stagingRingRecords) {
        if (ringRecord.active && ringRecord.ticket == ticket) {
            ringRecord.retireToken = token;
            ringRecord.submitted = true;
            break;
        }
    }
    return Result<void>::Ok();
}

auto GpuRuntime::MarkUploadResident(GpuUploadTicket ticket) -> Result<void> {
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return MakeInvalidDataHandle("GpuUploadTicket");
    }
    auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return MakeInvalidDataHandle("GpuUploadTicket");
    }
    if (record.path == UploadPath::DirectWriteDeviceLocalHostVisible &&
        record.state == GpuTicketState::Staged) {
        record.state = GpuTicketState::Resident;
        record.targetResidencyPublished = true;
        return Result<void>::Ok();
    }
    if (record.state != GpuTicketState::Submitted &&
        record.state != GpuTicketState::WaitingForGpu) {
        return MakeInvalidData("GpuUploadTicket: upload is not waiting for GPU progress");
    }
    if (!state_->device->IsGpuProgressRetired(record.retireToken.progress)) {
        if (record.state == GpuTicketState::Submitted) {
            record.state = GpuTicketState::WaitingForGpu;
        }
        return MakeInvalidData("GpuUploadTicket: upload is not retired by GPU progress");
    }

    record.state = GpuTicketState::Resident;
    record.targetResidencyPublished = true;
    return Result<void>::Ok();
}

auto GpuRuntime::GetUploadState(GpuUploadTicket ticket) const -> Result<GpuTicketState> {
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return Result<GpuTicketState>::Err(ErrorCode::InvalidData,
                                           "GpuUploadTicket: stale or invalid handle");
    }
    const auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return Result<GpuTicketState>::Err(ErrorCode::InvalidData,
                                           "GpuUploadTicket: stale or invalid handle");
    }
    return Result<GpuTicketState>::Ok(record.state);
}

auto GpuRuntime::GetUploadInfo(GpuUploadTicket ticket) const -> Result<GpuUploadTicketInfo> {
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return Result<GpuUploadTicketInfo>::Err(ErrorCode::InvalidData,
                                                "GpuUploadTicket: stale or invalid handle");
    }
    const auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return Result<GpuUploadTicketInfo>::Err(ErrorCode::InvalidData,
                                                "GpuUploadTicket: stale or invalid handle");
    }
    return Result<GpuUploadTicketInfo>::Ok(GpuUploadTicketInfo{
        .ticket = record.ticket,
        .path = record.path,
        .state = record.state,
        .target = record.target,
        .size = record.size,
        .stagingOffset = record.stagingOffset,
        .stagingAllocatedBytes = record.stagingAllocatedBytes,
        .flushRequired = record.flushRequired,
        .flushOffset = record.flushOffset,
        .flushSize = record.flushSize,
        .targetResidencyPublished = record.targetResidencyPublished,
        .ownershipTransfer = record.ownershipTransfer,
    });
}

auto GpuRuntime::FailUpload(GpuUploadTicket ticket) -> Result<void> {
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->uploads.size()) {
        return MakeInvalidDataHandle("GpuUploadTicket");
    }
    auto& record = state_->uploads[ticket.index];
    if (!(record.ticket == ticket)) {
        return MakeInvalidDataHandle("GpuUploadTicket");
    }
    if (record.state == GpuTicketState::Resident || record.targetResidencyPublished) {
        return MakeInvalidData("GpuUploadTicket: resident upload cannot be failed");
    }
    record.state = GpuTicketState::Failed;
    record.targetResidencyPublished = false;
    for (auto& ringRecord : state_->stagingRingRecords) {
        if (ringRecord.active && ringRecord.ticket == ticket) {
            if (!ringRecord.submitted || !ringRecord.retireToken.IsValid()) {
                ringRecord.active = false;
            }
            break;
        }
    }
    return Result<void>::Ok();
}

auto GpuRuntime::EnqueueReadback(const GpuReadbackDesc& desc) -> Result<GpuReadbackTicket> {
    if (desc.size == 0) {
        return Result<GpuReadbackTicket>::Err(ErrorCode::InvalidData,
                                              "GpuReadbackTicket: size must be > 0");
    }

    std::lock_guard lock(state_->mutex);
    const std::uint64_t inFlight = ReadbackQueueInFlightBytes(*state_);
    if (desc.size > state_->readbackQueueCapacityBytes - inFlight) {
        return Result<GpuReadbackTicket>::Err(
            ErrorCode::OutOfMemory, "GpuRuntime readback queue full: capacity=" +
                                        std::to_string(state_->readbackQueueCapacityBytes) +
                                        ", inFlight=" + std::to_string(inFlight) +
                                        ", requested=" + std::to_string(desc.size));
    }

    const auto index = static_cast<std::uint32_t>(state_->readbacks.size());
    State::ReadbackRecord record;
    record.ticket = GpuReadbackTicket{.index = index, .generation = 1};
    record.state = GpuTicketState::Staged;
    record.size = desc.size;
    record.byteOffset = desc.byteOffset;
    record.debugName = desc.debugName;
    if (desc.mappingCoherency == rhi::GpuMappingCoherency::ExplicitInvalidateRequired) {
        const auto [invalidateOffset, invalidateSize] =
            ComputeVisibilityRange(desc.byteOffset, desc.size,
                                   state_->device->GetFeatureProfile().limits.nonCoherentAtomSize);
        record.invalidateRequired = true;
        record.invalidateOffset = invalidateOffset;
        record.invalidateSize = invalidateSize;
    }
    state_->readbacks.push_back(record);
    return Result<GpuReadbackTicket>::Ok(record.ticket);
}

auto GpuRuntime::EnqueueReadback(std::uint64_t size, const char* debugName)
    -> Result<GpuReadbackTicket> {
    return EnqueueReadback(GpuReadbackDesc{.size = size, .debugName = debugName});
}

auto GpuRuntime::SubmitReadback(GpuReadbackTicket ticket, rhi::GpuRetirementToken token)
    -> Result<void> {
    if (!token.IsValid()) {
        return MakeInvalidData("GpuReadbackTicket: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->readbacks.size()) {
        return MakeInvalidDataHandle("GpuReadbackTicket");
    }
    auto& record = state_->readbacks[ticket.index];
    if (!(record.ticket == ticket) || record.state != GpuTicketState::Staged) {
        return MakeInvalidData("GpuReadbackTicket: readback must be Staged before submit");
    }
    record.state = GpuTicketState::Submitted;
    record.retireToken = token;
    return Result<void>::Ok();
}

auto GpuRuntime::MarkReadbackReady(GpuReadbackTicket ticket) -> Result<void> {
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->readbacks.size()) {
        return MakeInvalidDataHandle("GpuReadbackTicket");
    }
    auto& record = state_->readbacks[ticket.index];
    if (!(record.ticket == ticket)) {
        return MakeInvalidDataHandle("GpuReadbackTicket");
    }
    if (record.state != GpuTicketState::Submitted &&
        record.state != GpuTicketState::WaitingForGpu) {
        return MakeInvalidData("GpuReadbackTicket: readback is not waiting for GPU progress");
    }
    if (!state_->device->IsGpuProgressRetired(record.retireToken.progress)) {
        if (record.state == GpuTicketState::Submitted) {
            record.state = GpuTicketState::WaitingForGpu;
        }
        return MakeInvalidData("GpuReadbackTicket: readback is not ready");
    }
    record.state = GpuTicketState::Ready;
    return Result<void>::Ok();
}

auto GpuRuntime::BeginReadbackAccess(GpuReadbackTicket ticket) -> Result<GpuReadbackLease> {
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->readbacks.size()) {
        return Result<GpuReadbackLease>::Err(ErrorCode::InvalidData,
                                             "GpuReadbackTicket: stale or invalid handle");
    }
    auto& record = state_->readbacks[ticket.index];
    if (!(record.ticket == ticket)) {
        return Result<GpuReadbackLease>::Err(ErrorCode::InvalidData,
                                             "GpuReadbackTicket: stale or invalid handle");
    }
    if (record.state != GpuTicketState::Ready) {
        return Result<GpuReadbackLease>::Err(
            ErrorCode::InvalidData, "GpuReadbackTicket: readback must be Ready before mapping");
    }
    record.state = GpuTicketState::Mapped;
    ++record.mappingGeneration;
    return Result<GpuReadbackLease>::Ok(GpuReadbackLease{
        .ticket = ticket,
        .generation = record.mappingGeneration,
        .size = record.size,
        .invalidateRequired = record.invalidateRequired,
        .invalidateOffset = record.invalidateOffset,
        .invalidateSize = record.invalidateSize,
    });
}

auto GpuRuntime::EndReadbackAccess(GpuReadbackLease lease) -> Result<void> {
    std::lock_guard lock(state_->mutex);
    const auto ticket = lease.ticket;
    if (!ticket.IsValid() || ticket.index >= state_->readbacks.size()) {
        return MakeInvalidDataHandle("GpuReadbackTicket");
    }
    auto& record = state_->readbacks[ticket.index];
    if (!(record.ticket == ticket) || record.state != GpuTicketState::Mapped ||
        record.mappingGeneration != lease.generation) {
        return MakeInvalidData("GpuReadbackTicket: invalid or expired readback mapping lease");
    }
    record.state = GpuTicketState::Consumed;
    return Result<void>::Ok();
}

auto GpuRuntime::ConsumeReadback(GpuReadbackTicket ticket) -> Result<void> {
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->readbacks.size()) {
        return MakeInvalidDataHandle("GpuReadbackTicket");
    }
    auto& record = state_->readbacks[ticket.index];
    if (!(record.ticket == ticket)) {
        return MakeInvalidDataHandle("GpuReadbackTicket");
    }
    if (record.state != GpuTicketState::Ready) {
        return MakeInvalidData("GpuReadbackTicket: readback must be Ready before consume");
    }
    record.state = GpuTicketState::Consumed;
    return Result<void>::Ok();
}

auto GpuRuntime::ValidateTextureUploadLayout(const GpuTextureUploadLayoutDesc& desc) const
    -> Result<GpuTextureUploadLayoutInfo> {
    if (desc.width == 0 || desc.height == 0 || desc.depth == 0) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: width/height/depth must be > 0");
    }
    if (desc.blockCompressed) {
        if (desc.blockWidth == 0 || desc.blockHeight == 0 || desc.bytesPerBlock == 0) {
            return Result<GpuTextureUploadLayoutInfo>::Err(
                ErrorCode::InvalidData,
                "GpuTextureUploadLayout: block-compressed metadata is incomplete");
        }
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData,
            "GpuTextureUploadLayout: block-compressed uploads are unsupported in RF-10.6");
    }

    auto bppResult = UploadBytesPerPixel(desc.format);
    if (bppResult.IsErr()) {
        return Result<GpuTextureUploadLayoutInfo>::Err(bppResult.GetError(),
                                                       std::string(bppResult.GetMessage()));
    }
    const std::uint64_t bytesPerPixel = bppResult.Unwrap();
    if (desc.width > (std::numeric_limits<std::uint64_t>::max)() / bytesPerPixel) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: row pitch overflow");
    }

    const auto& limits = state_->device->GetFeatureProfile().limits;
    const std::uint64_t tightRowPitch = static_cast<std::uint64_t>(desc.width) * bytesPerPixel;
    const std::uint64_t rowPitch = desc.rowPitch == 0 ? tightRowPitch : desc.rowPitch;
    if (rowPitch < tightRowPitch) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: rowPitch is smaller than tight row");
    }
    if (rowPitch % limits.bufferCopyRowPitchAlignment != 0) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData,
            "GpuTextureUploadLayout: rowPitch violates RHI buffer copy row alignment");
    }
    if (rowPitch > (std::numeric_limits<std::uint64_t>::max)() / desc.height) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: slice pitch overflow");
    }
    const std::uint64_t tightSlicePitch = rowPitch * desc.height;
    const std::uint64_t slicePitch = desc.slicePitch == 0 ? tightSlicePitch : desc.slicePitch;
    if (slicePitch < tightSlicePitch) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: slicePitch is smaller than rows");
    }
    if (slicePitch > (std::numeric_limits<std::uint64_t>::max)() / desc.depth) {
        return Result<GpuTextureUploadLayoutInfo>::Err(
            ErrorCode::InvalidData, "GpuTextureUploadLayout: required size overflow");
    }
    return Result<GpuTextureUploadLayoutInfo>::Ok(GpuTextureUploadLayoutInfo{
        .rowPitch = rowPitch,
        .slicePitch = slicePitch,
        .requiredBytes = slicePitch * desc.depth,
    });
}

void GpuRuntime::CollectRetired() {
    std::lock_guard lock(state_->mutex);

    for (auto& record : state_->descriptors) {
        if (record.state == DescriptorRecordState::Retired &&
            state_->device->IsGpuProgressRetired(record.retireToken.progress)) {
            record.state = DescriptorRecordState::Free;
            ++record.allocation.generation;
            record.retireToken = {};
            record.writeGeneration = 0;
        }
    }

    for (auto& record : state_->bindlessSlots) {
        if (record.state == BindlessRecordState::Retired &&
            state_->device->IsGpuProgressRetired(record.retireToken.progress)) {
            record.state = BindlessRecordState::Free;
            ++record.handle.generation;
            record.retireToken = {};
        }
    }

    auto samplerIt = state_->samplers.begin();
    while (samplerIt != state_->samplers.end()) {
        if (samplerIt->state == SamplerCacheRecordState::Retired && samplerIt->refCount == 0 &&
            state_->device->IsGpuProgressRetired(samplerIt->retireToken.progress)) {
            state_->device->DestroySampler(samplerIt->handle);
            samplerIt = state_->samplers.erase(samplerIt);
        } else {
            ++samplerIt;
        }
    }

    for (auto& record : state_->uploads) {
        if (record.state == GpuTicketState::Submitted ||
            record.state == GpuTicketState::WaitingForGpu) {
            if (state_->device->IsGpuProgressRetired(record.retireToken.progress)) {
                record.state = GpuTicketState::Resident;
                record.targetResidencyPublished = true;
                for (auto& ringRecord : state_->stagingRingRecords) {
                    if (ringRecord.active && ringRecord.ticket == record.ticket) {
                        ringRecord.active = false;
                        break;
                    }
                }
            } else if (record.state == GpuTicketState::Submitted) {
                record.state = GpuTicketState::WaitingForGpu;
            }
        }
    }
    for (auto& ringRecord : state_->stagingRingRecords) {
        if (ringRecord.active && ringRecord.submitted &&
            state_->device->IsGpuProgressRetired(ringRecord.retireToken.progress)) {
            ringRecord.active = false;
        }
    }

    for (auto& record : state_->readbacks) {
        if (record.state == GpuTicketState::Submitted ||
            record.state == GpuTicketState::WaitingForGpu) {
            if (state_->device->IsGpuProgressRetired(record.retireToken.progress)) {
                record.state = GpuTicketState::Ready;
            } else if (record.state == GpuTicketState::Submitted) {
                record.state = GpuTicketState::WaitingForGpu;
            }
        }
    }
}

auto GpuRuntime::CaptureLedgerSnapshot() const -> GpuRuntimeLedgerSnapshot {
    std::lock_guard lock(state_->mutex);
    GpuRuntimeLedgerSnapshot snapshot;
    snapshot.descriptorCapacities = state_->descriptorCapacities;
    snapshot.descriptorHighWaterMarks = state_->descriptorHighWaterMarks;
    snapshot.bindlessCapacities = state_->bindlessCapacities;
    snapshot.bindlessHighWaterMarks = state_->bindlessHighWaterMarks;
    snapshot.stagingRingCapacityBytes = state_->stagingRingCapacityBytes;
    snapshot.stagingRingInFlightBytes = StagingRingInFlightBytes(*state_);
    snapshot.readbackQueueInFlightBytes = ReadbackQueueInFlightBytes(*state_);
    snapshot.pressureLevel = state_->pressureLevel;

    for (const auto& record : state_->allocations) {
        if (record.live) {
            ++snapshot.runtimeAllocationCount;
            snapshot.liveRuntimeAllocationBytes += record.desc.size;
        }
    }
    for (const auto& record : state_->descriptors) {
        if (record.state == DescriptorRecordState::Retired) {
            ++snapshot.descriptorRetiredCount;
        } else if (record.state != DescriptorRecordState::Free) {
            ++snapshot.descriptorLiveCount;
        }
    }
    for (const auto& record : state_->bindlessSlots) {
        if (record.state == BindlessRecordState::Retired) {
            ++snapshot.bindlessRetiredCount;
        } else if (record.state != BindlessRecordState::Free) {
            ++snapshot.bindlessLiveCount;
        }
    }
    for (const auto& record : state_->uploads) {
        if (record.state != GpuTicketState::Consumed && record.state != GpuTicketState::Failed) {
            ++snapshot.uploadTicketCount;
        }
    }
    for (const auto& record : state_->readbacks) {
        if (record.state != GpuTicketState::Consumed && record.state != GpuTicketState::Failed) {
            ++snapshot.readbackTicketCount;
        }
    }
    return snapshot;
}

auto GpuRuntime::CaptureMemoryBudgetSnapshot() const -> rhi::GpuMemoryBudgetSnapshot {
    std::function<rhi::GpuMemoryBudgetSnapshot()> provider;
    GpuMemoryPressureLevel deterministicPressure = GpuMemoryPressureLevel::Normal;
    {
        std::lock_guard lock(state_->mutex);
        provider = state_->budgetProvider;
        deterministicPressure = state_->pressureLevel;
    }

    if (provider) {
        auto snapshot = provider();
        rhi::FinalizeBudgetSnapshot(snapshot);
        return snapshot;
    }

    rhi::GpuMemoryBudgetSnapshot snapshot;
    snapshot.pressureLevel = deterministicPressure;
    if (deterministicPressure != GpuMemoryPressureLevel::Normal) {
        snapshot.diagnostics.push_back(rhi::GpuPressureDiagnostic{
            .kind = rhi::GpuPressureDiagnosticKind::Budget,
            .severity = IsCriticalPressure(deterministicPressure)
                            ? rhi::GpuDiagnosticSeverity::Error
                            : rhi::GpuDiagnosticSeverity::Warning,
            .pressureLevel = deterministicPressure,
            .owner = "GpuRuntime",
            .handleKind = "BudgetProvider",
            .message = "deterministic pressure level supplied without an RHI budget provider",
        });
    }
    return snapshot;
}

auto GpuRuntime::CapturePressureDiagnostics() const -> GpuRuntimePressureDiagnostics {
    GpuRuntimePressureDiagnostics diagnostics;
    diagnostics.memoryBudget = CaptureMemoryBudgetSnapshot();

    std::lock_guard lock(state_->mutex);
    const auto addDescriptorDiagnostic = [&](DescriptorScope scope, std::uint32_t live,
                                             std::uint32_t capacity) {
        if (capacity == 0 || live * 100U < capacity * 80U) {
            return;
        }
        const bool critical = live >= capacity;
        diagnostics.descriptorDiagnostics.push_back(rhi::GpuPressureDiagnostic{
            .kind = rhi::GpuPressureDiagnosticKind::Descriptor,
            .severity =
                critical ? rhi::GpuDiagnosticSeverity::Error : rhi::GpuDiagnosticSeverity::Warning,
            .pressureLevel =
                critical ? GpuMemoryPressureLevel::Critical : GpuMemoryPressureLevel::Warning,
            .owner = "GpuRuntime",
            .handleKind = "DescriptorPool",
            .debugName = DescriptorScopeName(scope),
            .message = "descriptor pool usage crossed pressure threshold",
            .bytes = live,
            .handleIndex = capacity,
        });
    };

    DescriptorPoolCapacities liveByScope{};
    for (const auto& record : state_->descriptors) {
        if (record.state == DescriptorRecordState::Free) {
            continue;
        }
        switch (record.allocation.scope) {
        case DescriptorScope::Global:
            ++liveByScope.global;
            break;
        case DescriptorScope::Frame:
            ++liveByScope.frame;
            break;
        case DescriptorScope::Transient:
            ++liveByScope.transient;
            break;
        }
    }
    addDescriptorDiagnostic(DescriptorScope::Global, liveByScope.global,
                            state_->descriptorCapacities.global);
    addDescriptorDiagnostic(DescriptorScope::Frame, liveByScope.frame,
                            state_->descriptorCapacities.frame);
    addDescriptorDiagnostic(DescriptorScope::Transient, liveByScope.transient,
                            state_->descriptorCapacities.transient);

    const std::uint64_t stagingInFlight = StagingRingInFlightBytes(*state_);
    if (state_->stagingRingCapacityBytes != 0 &&
        stagingInFlight * 100U >= state_->stagingRingCapacityBytes * 80U) {
        const bool critical = stagingInFlight >= state_->stagingRingCapacityBytes;
        diagnostics.uploadDiagnostics.push_back(rhi::GpuPressureDiagnostic{
            .kind = rhi::GpuPressureDiagnosticKind::Upload,
            .severity =
                critical ? rhi::GpuDiagnosticSeverity::Error : rhi::GpuDiagnosticSeverity::Warning,
            .pressureLevel =
                critical ? GpuMemoryPressureLevel::Critical : GpuMemoryPressureLevel::Warning,
            .owner = "GpuRuntime",
            .handleKind = "StagingRing",
            .debugName = "upload staging ring",
            .message = "staging ring usage crossed pressure threshold",
            .bytes = stagingInFlight,
        });
    }
    return diagnostics;
}

auto GpuRuntime::CaptureSetupDiagnostics() const -> std::vector<GpuRuntimeSetupDiagnostic> {
    const auto& profile = state_->device->GetFeatureProfile();
    const std::string owner = std::string("GpuRuntime/") + rhi::BackendName(profile.backend);

    std::vector<GpuRuntimeSetupDiagnostic> diagnostics;
    diagnostics.push_back(MakeSetupDiagnostic(
        GpuRuntimeSetupFeature::BufferDeviceAddress, profile.supportsBufferDeviceAddress, owner,
        profile.supportsBufferDeviceAddress
            ? "buffer-device-address / GPU virtual address capability is available"
            : "DeviceAddressable buffers require buffer-device-address / GPU virtual address "
              "capability; current backend setup reports unsupported"));
    diagnostics.push_back(MakeSetupDiagnostic(
        GpuRuntimeSetupFeature::AccelerationStructure, profile.supportsAccelerationStructures,
        owner,
        profile.supportsAccelerationStructures
            ? "acceleration-structure allocation domains are available"
            : "acceleration-structure BLAS/TLAS and scratch paths are unsupported by current "
              "backend setup"));
    diagnostics.push_back(MakeSetupDiagnostic(
        GpuRuntimeSetupFeature::SparseTiledBinding, profile.supportsSparseTiledResources, owner,
        profile.supportsSparseTiledResources
            ? "sparse/tiled texture binding is available as an independent allocation strategy"
            : "sparse/tiled binding remains an independent allocation strategy and is unsupported "
              "by current backend setup"));
    diagnostics.push_back(MakeSetupDiagnostic(
        GpuRuntimeSetupFeature::TextureCompression, profile.supportsTextureCompression, owner,
        profile.supportsTextureCompression
            ? "texture compression profile/block layout capability is available"
            : "compressed texture residency requires explicit texture compression profile and "
              "block layout support; current backend setup reports unsupported"));
    diagnostics.push_back(MakeSetupDiagnostic(
        GpuRuntimeSetupFeature::DefragRelocation, profile.supportsDefragRelocation, owner,
        profile.supportsDefragRelocation
            ? "backing-block defrag relocation with descriptor rebind is available"
            : "backing-block relocation/descriptor-rebind defrag seam is defined but unsupported "
              "by current backend setup"));
    return diagnostics;
}

auto GpuRuntime::CaptureLeakReport() const -> GpuRuntimeLeakReport {
    std::lock_guard lock(state_->mutex);
    GpuRuntimeLeakReport report;

    for (const auto& record : state_->allocations) {
        if (!record.live) {
            continue;
        }
        GpuRuntimeLiveRecord live{
            .owner = "GpuRuntime",
            .handleKind = AllocationResourceKindName(record.handle.kind),
            .debugName = DebugNameOrEmpty(record.desc.debugName),
            .bytes = record.desc.size,
            .handleIndex = record.handle.index,
            .handleGeneration = record.handle.generation,
        };
        if (IsTransientSuballocation(record.handle.kind)) {
            report.transientSuballocations.push_back(std::move(live));
        } else {
            report.poolAllocations.push_back(std::move(live));
        }
    }

    for (const auto& record : state_->descriptors) {
        if (record.state == DescriptorRecordState::Free) {
            continue;
        }
        report.descriptorAllocations.push_back(GpuRuntimeLiveRecord{
            .owner = "GpuRuntime",
            .handleKind = "Descriptor",
            .debugName = DebugNameOrEmpty(record.debugName),
            .handleIndex = record.allocation.index,
            .handleGeneration = record.allocation.generation,
        });
    }
    for (const auto& record : state_->bindlessSlots) {
        if (record.state == BindlessRecordState::Free) {
            continue;
        }
        report.bindlessSlots.push_back(GpuRuntimeLiveRecord{
            .owner = "GpuRuntime",
            .handleKind = BindlessKindName(record.handle.kind),
            .debugName = DebugNameOrEmpty(record.debugName),
            .handleIndex = record.handle.index,
            .handleGeneration = record.handle.generation,
        });
    }
    for (const auto& record : state_->uploads) {
        if (record.state == GpuTicketState::Consumed || record.state == GpuTicketState::Failed) {
            continue;
        }
        report.uploadTickets.push_back(GpuRuntimeLiveRecord{
            .owner = "GpuRuntime",
            .handleKind = "UploadTicket",
            .debugName = DebugNameOrEmpty(record.debugName),
            .bytes = record.size,
            .handleIndex = record.ticket.index,
            .handleGeneration = record.ticket.generation,
        });
    }
    for (const auto& record : state_->readbacks) {
        if (record.state == GpuTicketState::Consumed || record.state == GpuTicketState::Failed) {
            continue;
        }
        report.readbackTickets.push_back(GpuRuntimeLiveRecord{
            .owner = "GpuRuntime",
            .handleKind = "ReadbackTicket",
            .debugName = DebugNameOrEmpty(record.debugName),
            .bytes = record.size,
            .handleIndex = record.ticket.index,
            .handleGeneration = record.ticket.generation,
        });
    }
    return report;
}

} // namespace duct::gpu_runtime
