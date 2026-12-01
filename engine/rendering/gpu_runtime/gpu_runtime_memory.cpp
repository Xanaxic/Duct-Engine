#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

namespace duct::gpu_runtime {

auto Runtime::CreateBuffer(const rhi::BufferDesc& desc) -> Result<rhi::BufferHandle> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::CreateBuffer"));

    auto createResult = state_->device->CreateBuffer(desc);
    if (createResult.IsErr()) {
        return Result<rhi::BufferHandle>::Err(std::move(createResult).TakeError());
    }
    auto handle = createResult.Unwrap();
    {
        std::lock_guard lock(state_->mutex);
        state_->buffers.push_back(State::BufferRecord{
            .handle = handle,
            .bytes = desc.size,
            .debugName = DebugNameOrEmpty(desc.debugName),
            .state = RhiRecordState::Live,
        });
    }
    return Result<rhi::BufferHandle>::Ok(handle);
}

auto Runtime::RetireBuffer(rhi::BufferHandle handle, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::RetireBuffer");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!handle.IsValid()) {
        return MakeInvalidDataHandle("BufferHandle");
    }
    if (!token.IsValid() ||
        token.frontier.deviceGeneration != state_->device->QueueDeviceGeneration()) {
        return MakeInvalidData("BufferHandle: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    auto recordIt = std::find_if(
        state_->buffers.begin(), state_->buffers.end(),
        [handle](const State::BufferRecord& record) { return record.handle == handle; });
    if (recordIt == state_->buffers.end() || recordIt->state != RhiRecordState::Live) {
        return MakeInvalidData("BufferHandle: handle is not owned by this GpuRuntime");
    }
    recordIt->state = RhiRecordState::Retiring;
    recordIt->retireToken = token;
    return Result<void>::Ok();
}

auto Runtime::CreateTexture(const rhi::TextureDesc& desc) -> Result<rhi::TextureHandle> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::CreateTexture"));

    auto createResult = state_->device->CreateTexture(desc);
    if (createResult.IsErr()) {
        return Result<rhi::TextureHandle>::Err(std::move(createResult).TakeError());
    }
    auto handle = createResult.Unwrap();
    {
        std::lock_guard lock(state_->mutex);
        state_->textures.push_back(State::TextureRecord{
            .handle = handle,
            .bytes = TextureDescEstimatedBytes(desc),
            .debugName = DebugNameOrEmpty(desc.debugName),
            .state = RhiRecordState::Live,
        });
    }
    return Result<rhi::TextureHandle>::Ok(handle);
}

auto Runtime::RetireTexture(rhi::TextureHandle handle, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::RetireTexture");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!handle.IsValid()) {
        return MakeInvalidDataHandle("TextureHandle");
    }
    if (!token.IsValid() ||
        token.frontier.deviceGeneration != state_->device->QueueDeviceGeneration()) {
        return MakeInvalidData("TextureHandle: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    auto recordIt = std::find_if(
        state_->textures.begin(), state_->textures.end(),
        [handle](const State::TextureRecord& record) { return record.handle == handle; });
    if (recordIt == state_->textures.end() || recordIt->state != RhiRecordState::Live) {
        return MakeInvalidData("TextureHandle: handle is not owned by this GpuRuntime");
    }
    recordIt->state = RhiRecordState::Retiring;
    recordIt->retireToken = token;
    return Result<void>::Ok();
}

auto Runtime::TryCreateBudgetedTexture(const rhi::TextureDesc& desc, std::uint64_t revision,
                                       std::uint64_t nativeBytes, std::uint64_t reserveBytes)
    -> Result<std::optional<rhi::TextureHandle>> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::TryCreateBudgetedTexture"));
    const auto remaining = RemainingTransientGrowth(revision);
    if (!remaining || *remaining < reserveBytes || nativeBytes > *remaining - reserveBytes)
        return Result<std::optional<rhi::TextureHandle>>::Ok(std::nullopt);
    {
        std::lock_guard lock(state_->mutex);
        const auto& sample = state_->localVramBudget;
        const auto available =
            sample.growthHeadroomBytes - state_->localGrowthBytesSinceBudgetSample;
        if (sample.revision != revision || available < reserveBytes ||
            nativeBytes > available - reserveBytes)
            return Result<std::optional<rhi::TextureHandle>>::Ok(std::nullopt);
        state_->localGrowthBytesSinceBudgetSample += nativeBytes;
    }
    auto image = state_->device->CreateTexture(desc);
    std::lock_guard lock(state_->mutex);
    const bool sameRevision = state_->localVramBudget.revision == revision;
    if (image.IsErr()) {
        if (sameRevision)
            state_->localGrowthBytesSinceBudgetSample -= nativeBytes;
        return Result<std::optional<rhi::TextureHandle>>::Err(std::move(image).TakeError());
    }
    state_->textures.push_back(State::TextureRecord{
        .handle = image.Unwrap(),
        .bytes = TextureDescEstimatedBytes(desc),
        .debugName = DebugNameOrEmpty(desc.debugName),
        .growthRevision = revision,
        .growthBytes = sameRevision ? nativeBytes : 0,
    });
    return Result<std::optional<rhi::TextureHandle>>::Ok(image.Unwrap());
}

auto Runtime::TrackAllocation(const AllocationDesc& desc) -> Result<AllocationHandle> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::TrackAllocation");
    if (stateValidation.IsErr()) {
        return StateError<AllocationHandle>(std::move(stateValidation));
    }
    if (desc.size == 0) {
        return Result<AllocationHandle>::Err(ErrorCode::InvalidData,
                                             "GpuAllocationDesc: size must be > 0",
                                             duct::ErrorSubsystem::Rendering);
    }
    if (!IsPowerOfTwo(desc.alignment)) {
        return Result<AllocationHandle>::Err(ErrorCode::InvalidData,
                                             "GpuAllocationDesc: alignment must be power of two",
                                             duct::ErrorSubsystem::Rendering);
    }
    if (desc.usage == AllocationUsage::None) {
        return Result<AllocationHandle>::Err(ErrorCode::InvalidData,
                                             "GpuAllocationDesc: usage must not be None",
                                             duct::ErrorSubsystem::Rendering);
    }
    if (desc.resourceKind == AllocationResourceKind::Unknown) {
        return Result<AllocationHandle>::Err(ErrorCode::InvalidData,
                                             "GpuAllocationDesc: resource kind must be known",
                                             duct::ErrorSubsystem::Rendering);
    }
    const auto& profile = state_->device->GetFeatureProfile();
    if (HasAnyFlag(desc.usage, AllocationUsage::DeviceAddressable) &&
        !profile.supportsBufferDeviceAddress) {
        return Result<AllocationHandle>::Err(
            ErrorCode::InvalidData,
            "GpuAllocationDesc: DeviceAddressable usage requires named buffer-device-address / GPU "
            "virtual address capability",
            duct::ErrorSubsystem::Rendering);
    }
    if (RequiresAccelerationStructureFeature(desc) && !profile.supportsAccelerationStructures) {
        return Result<AllocationHandle>::Err(
            ErrorCode::InvalidData,
            "GpuAllocationDesc: acceleration-structure memory requires setup-time AS support",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.allocationStrategy == AllocationStrategy::SparseTiledBinding) {
        if (desc.resourceKind != AllocationResourceKind::TiledTexture &&
            desc.resourceKind != AllocationResourceKind::VirtualTexture) {
            return Result<AllocationHandle>::Err(
                ErrorCode::InvalidData,
                "GpuAllocationDesc: sparse/tiled allocation strategy is only valid for tiled or "
                "virtual textures",
                duct::ErrorSubsystem::Rendering);
        }
        return Result<AllocationHandle>::Err(
            ErrorCode::InvalidData,
            "GpuAllocationDesc: sparse/tiled binding is an independent future allocation strategy "
            "and is unsupported by current backend setup",
            duct::ErrorSubsystem::Rendering);
    }

    std::lock_guard lock(state_->mutex);
    for (auto& record : state_->allocations) {
        if (record.state == AllocationRecordState::Free) {
            record.handle.kind = desc.resourceKind;
            record.desc = desc;
            record.state = AllocationRecordState::Live;
            record.retireToken = {};
            return Result<AllocationHandle>::Ok(record.handle);
        }
    }

    const auto index = static_cast<std::uint32_t>(state_->allocations.size());
    State::AllocationRecord record;
    record.handle = AllocationHandle{
        .index = index,
        .generation = 1,
        .kind = desc.resourceKind,
    };
    record.desc = desc;
    record.state = AllocationRecordState::Live;
    state_->allocations.push_back(record);
    return Result<AllocationHandle>::Ok(record.handle);
}

auto Runtime::ReleaseAllocation(AllocationHandle handle, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::ReleaseAllocation");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!token.IsValid() ||
        token.frontier.deviceGeneration != state_->device->QueueDeviceGeneration()) {
        return MakeInvalidData("GpuAllocationHandle: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    if (!handle.IsValid() || handle.index >= state_->allocations.size()) {
        return MakeInvalidDataHandle("GpuAllocationHandle");
    }
    auto& record = state_->allocations[handle.index];
    if (record.state != AllocationRecordState::Live || !(record.handle == handle)) {
        return MakeInvalidDataHandle("GpuAllocationHandle");
    }
    record.state = AllocationRecordState::Retiring;
    record.retireToken = token;
    return Result<void>::Ok();
}

} // namespace duct::gpu_runtime
