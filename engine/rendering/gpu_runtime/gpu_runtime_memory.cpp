#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

namespace duct::gpu_runtime {

auto GpuRuntime::CreateBuffer(const rhi::BufferDesc& desc) -> Result<rhi::BufferHandle> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::CreateBuffer");
    if (stateValidation.IsErr()) {
        return Result<rhi::BufferHandle>::Err(std::move(stateValidation).TakeError());
    }

    auto createResult = state_->device->CreateBuffer(desc);
    if (createResult.IsErr()) {
        return Result<rhi::BufferHandle>::Err(std::move(createResult).TakeError());
    }
    auto handle = createResult.Unwrap();
    {
        std::lock_guard lock(state_->mutex);
        state_->buffers.push_back(State::BufferRecord{
            .handle = handle,
            .desc = desc,
            .state = RuntimeRhiRecordState::Live,
        });
    }
    return Result<rhi::BufferHandle>::Ok(handle);
}

auto GpuRuntime::RetireBuffer(rhi::BufferHandle handle, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::RetireBuffer");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!handle.IsValid()) {
        return MakeInvalidDataHandle("BufferHandle");
    }
    if (!token.IsValid()) {
        return MakeInvalidData("BufferHandle: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    auto recordIt = std::find_if(
        state_->buffers.begin(), state_->buffers.end(),
        [handle](const State::BufferRecord& record) { return record.handle == handle; });
    if (recordIt == state_->buffers.end() || recordIt->state != RuntimeRhiRecordState::Live) {
        return MakeInvalidData("BufferHandle: handle is not owned by this GpuRuntime");
    }
    recordIt->state = RuntimeRhiRecordState::Retiring;
    recordIt->retireToken = token;
    return Result<void>::Ok();
}

auto GpuRuntime::CreateTexture(const rhi::TextureDesc& desc) -> Result<rhi::TextureHandle> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::CreateTexture");
    if (stateValidation.IsErr()) {
        return Result<rhi::TextureHandle>::Err(std::move(stateValidation).TakeError());
    }

    auto createResult = state_->device->CreateTexture(desc);
    if (createResult.IsErr()) {
        return Result<rhi::TextureHandle>::Err(std::move(createResult).TakeError());
    }
    auto handle = createResult.Unwrap();
    {
        std::lock_guard lock(state_->mutex);
        state_->textures.push_back(State::TextureRecord{
            .handle = handle,
            .desc = desc,
            .state = RuntimeRhiRecordState::Live,
        });
    }
    return Result<rhi::TextureHandle>::Ok(handle);
}

auto GpuRuntime::RetireTexture(rhi::TextureHandle handle, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::RetireTexture");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!handle.IsValid()) {
        return MakeInvalidDataHandle("TextureHandle");
    }
    if (!token.IsValid()) {
        return MakeInvalidData("TextureHandle: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    auto recordIt = std::find_if(
        state_->textures.begin(), state_->textures.end(),
        [handle](const State::TextureRecord& record) { return record.handle == handle; });
    if (recordIt == state_->textures.end() || recordIt->state != RuntimeRhiRecordState::Live) {
        return MakeInvalidData("TextureHandle: handle is not owned by this GpuRuntime");
    }
    recordIt->state = RuntimeRhiRecordState::Retiring;
    recordIt->retireToken = token;
    return Result<void>::Ok();
}

auto GpuRuntime::TrackAllocation(const GpuAllocationDesc& desc) -> Result<GpuAllocationHandle> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::TrackAllocation");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuAllocationHandle>(std::move(stateValidation));
    }
    if (desc.size == 0) {
        return Result<GpuAllocationHandle>::Err(ErrorCode::InvalidData,
                                                "GpuAllocationDesc: size must be > 0",
                                                duct::ErrorSubsystem::Rendering);
    }
    if (!IsPowerOfTwo(desc.alignment)) {
        return Result<GpuAllocationHandle>::Err(ErrorCode::InvalidData,
                                                "GpuAllocationDesc: alignment must be power of two",
                                                duct::ErrorSubsystem::Rendering);
    }
    if (desc.usage == GpuAllocationUsage::None) {
        return Result<GpuAllocationHandle>::Err(ErrorCode::InvalidData,
                                                "GpuAllocationDesc: usage must not be None",
                                                duct::ErrorSubsystem::Rendering);
    }
    if (desc.resourceKind == GpuAllocationResourceKind::Unknown) {
        return Result<GpuAllocationHandle>::Err(ErrorCode::InvalidData,
                                                "GpuAllocationDesc: resource kind must be known",
                                                duct::ErrorSubsystem::Rendering);
    }
    const auto& profile = state_->device->GetFeatureProfile();
    if (HasAnyFlag(desc.usage, GpuAllocationUsage::DeviceAddressable) &&
        !profile.supportsBufferDeviceAddress) {
        return Result<GpuAllocationHandle>::Err(
            ErrorCode::InvalidData,
            "GpuAllocationDesc: DeviceAddressable usage requires named buffer-device-address / GPU "
            "virtual address capability",
            duct::ErrorSubsystem::Rendering);
    }
    if (RequiresAccelerationStructureFeature(desc) && !profile.supportsAccelerationStructures) {
        return Result<GpuAllocationHandle>::Err(
            ErrorCode::InvalidData,
            "GpuAllocationDesc: acceleration-structure memory requires setup-time AS support",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.allocationStrategy == GpuAllocationStrategy::SparseTiledBinding) {
        if (desc.resourceKind != GpuAllocationResourceKind::TiledTexture &&
            desc.resourceKind != GpuAllocationResourceKind::VirtualTexture) {
            return Result<GpuAllocationHandle>::Err(
                ErrorCode::InvalidData,
                "GpuAllocationDesc: sparse/tiled allocation strategy is only valid for tiled or "
                "virtual textures",
                duct::ErrorSubsystem::Rendering);
        }
        return Result<GpuAllocationHandle>::Err(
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
    record.state = AllocationRecordState::Live;
    state_->allocations.push_back(record);
    return Result<GpuAllocationHandle>::Ok(record.handle);
}

auto GpuRuntime::ReleaseAllocation(GpuAllocationHandle handle, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::ReleaseAllocation");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!token.IsValid()) {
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
