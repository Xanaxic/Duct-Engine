#include "engine/rendering/gpu_runtime/gpu_runtime.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <mutex>
#include <string>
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

[[nodiscard]] auto SamplerDescEqual(const rhi::SamplerDesc& lhs,
                                    const rhi::SamplerDesc& rhs) noexcept -> bool {
    return lhs.minFilter == rhs.minFilter && lhs.magFilter == rhs.magFilter &&
           lhs.mipFilter == rhs.mipFilter && lhs.addressU == rhs.addressU &&
           lhs.addressV == rhs.addressV && lhs.addressW == rhs.addressW &&
           lhs.mipLodBias == rhs.mipLodBias && lhs.minLod == rhs.minLod &&
           lhs.maxLod == rhs.maxLod && lhs.maxAnisotropy == rhs.maxAnisotropy &&
           lhs.compareOp == rhs.compareOp && lhs.enableCompare == rhs.enableCompare;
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
        std::uint64_t size = 0;
        const char* debugName = nullptr;
    };

    struct ReadbackRecord {
        GpuReadbackTicket ticket{};
        GpuTicketState state = GpuTicketState::Staged;
        rhi::GpuRetirementToken retireToken{};
        std::uint64_t size = 0;
        const char* debugName = nullptr;
    };

    rhi::RHIDevice* device = nullptr;
    const char* debugName = nullptr;
    DescriptorPoolCapacities descriptorCapacities{};
    DescriptorPoolCapacities descriptorHighWaterMarks{};
    BindlessTableCapacities bindlessCapacities{};
    BindlessTableCapacities bindlessHighWaterMarks{};
    GpuMemoryPressureLevel pressureLevel = GpuMemoryPressureLevel::Normal;

    mutable std::mutex mutex;
    std::vector<AllocationRecord> allocations;
    std::vector<DescriptorRecord> descriptors;
    std::vector<BindlessRecord> bindlessSlots;
    std::vector<SamplerCacheRecord> samplers;
    std::vector<UploadRecord> uploads;
    std::vector<ReadbackRecord> readbacks;
};

GpuRuntime::GpuRuntime(const GpuRuntimeCreateDesc& desc) : state_(std::make_shared<State>()) {
    state_->device = desc.device;
    state_->debugName = desc.debugName;
    state_->descriptorCapacities = desc.descriptorPools;
    state_->bindlessCapacities = desc.bindlessTables;
    state_->pressureLevel = desc.deterministicPressureLevel;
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

auto GpuRuntime::StageUpload(UploadPath path, std::uint64_t size, const char* debugName)
    -> Result<GpuUploadTicket> {
    if (size == 0) {
        return Result<GpuUploadTicket>::Err(ErrorCode::InvalidData,
                                            "GpuUploadTicket: size must be > 0");
    }

    std::lock_guard lock(state_->mutex);
    const auto index = static_cast<std::uint32_t>(state_->uploads.size());
    State::UploadRecord record;
    record.ticket = GpuUploadTicket{.index = index, .generation = 1};
    record.path = path;
    record.state = GpuTicketState::Staged;
    record.size = size;
    record.debugName = debugName;
    state_->uploads.push_back(record);
    return Result<GpuUploadTicket>::Ok(record.ticket);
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

auto GpuRuntime::EnqueueReadback(std::uint64_t size, const char* debugName)
    -> Result<GpuReadbackTicket> {
    if (size == 0) {
        return Result<GpuReadbackTicket>::Err(ErrorCode::InvalidData,
                                              "GpuReadbackTicket: size must be > 0");
    }

    std::lock_guard lock(state_->mutex);
    const auto index = static_cast<std::uint32_t>(state_->readbacks.size());
    State::ReadbackRecord record;
    record.ticket = GpuReadbackTicket{.index = index, .generation = 1};
    record.state = GpuTicketState::Staged;
    record.size = size;
    record.debugName = debugName;
    state_->readbacks.push_back(record);
    return Result<GpuReadbackTicket>::Ok(record.ticket);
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
            } else if (record.state == GpuTicketState::Submitted) {
                record.state = GpuTicketState::WaitingForGpu;
            }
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

} // namespace duct::gpu_runtime
