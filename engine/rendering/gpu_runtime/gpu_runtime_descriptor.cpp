#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

namespace duct::gpu_runtime {

auto GpuRuntime::AllocateDescriptor(const DescriptorSlotDesc& desc)
    -> Result<DescriptorAllocation> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::AllocateDescriptor");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<DescriptorAllocation>(std::move(stateValidation));
    }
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
                DescriptorHighWaterFor(state_->descriptorHighWaterMarks, desc.scope)),
            duct::ErrorSubsystem::Rendering);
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
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::BeginDescriptorWrite");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<DescriptorWriteToken>(std::move(stateValidation));
    }
    std::lock_guard lock(state_->mutex);
    if (!allocation.IsValid() || allocation.index >= state_->descriptors.size()) {
        return Result<DescriptorWriteToken>::Err(ErrorCode::InvalidData,
                                                 "DescriptorAllocation: stale or invalid handle",
                                                 duct::ErrorSubsystem::Rendering);
    }
    auto& record = state_->descriptors[allocation.index];
    if (!(record.allocation == allocation) || record.state == DescriptorRecordState::Free ||
        record.state == DescriptorRecordState::Retired) {
        return Result<DescriptorWriteToken>::Err(ErrorCode::InvalidData,
                                                 "DescriptorAllocation: stale or retired handle",
                                                 duct::ErrorSubsystem::Rendering);
    }
    if (record.state == DescriptorRecordState::Writing) {
        return Result<DescriptorWriteToken>::Err(
            ErrorCode::InvalidData,
            "DescriptorAllocation: same slot write already has an active token",
            duct::ErrorSubsystem::Rendering);
    }

    record.state = DescriptorRecordState::Writing;
    ++record.writeGeneration;
    return Result<DescriptorWriteToken>::Ok(DescriptorWriteToken{
        .allocation = allocation,
        .writeGeneration = record.writeGeneration,
    });
}

auto GpuRuntime::CommitDescriptorWrite(DescriptorWriteToken token) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::CommitDescriptorWrite");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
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
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::RetireDescriptor");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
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

auto GpuRuntime::AllocateBindGroup(const RuntimeBindGroupDesc& desc)
    -> Result<rhi::BindGroupHandle> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::AllocateBindGroup");
    if (stateValidation.IsErr()) {
        return Result<rhi::BindGroupHandle>::Err(std::move(stateValidation).TakeError());
    }
    if (!desc.layout.IsValid()) {
        return Result<rhi::BindGroupHandle>::Err(ErrorCode::InvalidData,
                                                 "RuntimeBindGroupDesc: layout must be valid",
                                                 duct::ErrorSubsystem::Rendering);
    }

    DescriptorAllocation descriptor{};
    {
        std::lock_guard lock(state_->mutex);
        auto descriptorResult =
            AllocateDescriptorRecordLocked(*state_, DescriptorSlotDesc{
                                                        .scope = desc.scope,
                                                        .kind = desc.kind,
                                                        .debugName = desc.debugName,
                                                    });
        if (descriptorResult.IsErr()) {
            return Result<rhi::BindGroupHandle>::Err(std::move(descriptorResult).TakeError());
        }
        descriptor = descriptorResult.Unwrap();
    }

    auto bindGroupResult = state_->device->AllocateBindGroup(desc.layout);
    if (bindGroupResult.IsErr()) {
        std::lock_guard lock(state_->mutex);
        FreeDescriptorRecordLocked(*state_, descriptor);
        return Result<rhi::BindGroupHandle>::Err(std::move(bindGroupResult).TakeError());
    }

    auto handle = bindGroupResult.Unwrap();
    {
        std::lock_guard lock(state_->mutex);
        if (descriptor.index >= state_->descriptors.size() ||
            !(state_->descriptors[descriptor.index].allocation == descriptor)) {
            state_->device->FreeBindGroup(handle);
            return Result<rhi::BindGroupHandle>::Err(
                ErrorCode::InvalidData,
                "RuntimeBindGroupDesc: descriptor allocation was invalidated during allocation",
                duct::ErrorSubsystem::Rendering);
        }
        state_->descriptors[descriptor.index].state = DescriptorRecordState::Resident;
        state_->bindGroups.push_back(State::BindGroupRecord{
            .handle = handle,
            .descriptor = descriptor,
            .state = RuntimeRhiRecordState::Live,
            .debugName = desc.debugName,
        });
    }
    return Result<rhi::BindGroupHandle>::Ok(handle);
}

auto GpuRuntime::UpdateBindGroup(std::span<const rhi::BindGroupWrite> writes) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::UpdateBindGroup");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (writes.empty()) {
        return MakeInvalidData("BindGroupWrite: writes must not be empty");
    }

    std::vector<BindGroupWriteToken> tokens;
    tokens.reserve(writes.size());
    {
        std::lock_guard lock(state_->mutex);
        for (const auto& write : writes) {
            const auto recordIt =
                std::find_if(state_->bindGroups.begin(), state_->bindGroups.end(),
                             [handle = write.bindGroup](const State::BindGroupRecord& record) {
                                 return record.handle == handle;
                             });
            if (recordIt == state_->bindGroups.end() ||
                (recordIt->state != RuntimeRhiRecordState::Live &&
                 recordIt->state != RuntimeRhiRecordState::Writing)) {
                return MakeInvalidData(
                    "BindGroupWrite: bind group is not owned by this GpuRuntime");
            }
            const auto existingToken = std::find_if(tokens.begin(), tokens.end(),
                                                    [handle = write.bindGroup](const auto& token) {
                                                        return token.bindGroup == handle;
                                                    });
            if (existingToken != tokens.end()) {
                continue;
            }
            if (recordIt->state != RuntimeRhiRecordState::Live) {
                return MakeInvalidData(
                    "BindGroupWrite: bind group is not owned by this GpuRuntime");
            }
            recordIt->state = RuntimeRhiRecordState::Writing;
            ++recordIt->writeGeneration;
            tokens.push_back(BindGroupWriteToken{
                .bindGroup = write.bindGroup,
                .writeGeneration = recordIt->writeGeneration,
            });
        }
    }

    auto updateResult = state_->device->UpdateBindGroup(writes);
    Result<void> commitResult = Result<void>::Ok();
    for (const auto& token : tokens) {
        auto result = CommitBindGroupWrite(token);
        if (result.IsErr() && commitResult.IsOk()) {
            commitResult = Result<void>::Err(std::move(result).TakeError());
        }
    }
    if (updateResult.IsErr()) {
        return updateResult;
    }
    return commitResult;
}

auto GpuRuntime::BeginBindGroupWrite(rhi::BindGroupHandle handle) -> Result<BindGroupWriteToken> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::BeginBindGroupWrite");
    if (stateValidation.IsErr()) {
        return Result<BindGroupWriteToken>::Err(std::move(stateValidation).TakeError());
    }
    if (!handle.IsValid()) {
        return Result<BindGroupWriteToken>::Err(ErrorCode::InvalidData,
                                                "BindGroupHandle: stale or invalid handle",
                                                duct::ErrorSubsystem::Rendering);
    }

    std::lock_guard lock(state_->mutex);
    auto recordIt = std::find_if(
        state_->bindGroups.begin(), state_->bindGroups.end(),
        [handle](const State::BindGroupRecord& record) { return record.handle == handle; });
    if (recordIt == state_->bindGroups.end() || recordIt->state != RuntimeRhiRecordState::Live) {
        return Result<BindGroupWriteToken>::Err(
            ErrorCode::InvalidData, "BindGroupHandle: handle is not owned by this GpuRuntime",
            duct::ErrorSubsystem::Rendering);
    }

    recordIt->state = RuntimeRhiRecordState::Writing;
    ++recordIt->writeGeneration;
    return Result<BindGroupWriteToken>::Ok(BindGroupWriteToken{
        .bindGroup = handle,
        .writeGeneration = recordIt->writeGeneration,
    });
}

auto GpuRuntime::CommitBindGroupWrite(BindGroupWriteToken token) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::CommitBindGroupWrite");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    const auto handle = token.bindGroup;
    if (!handle.IsValid()) {
        return MakeInvalidDataHandle("BindGroupHandle");
    }

    std::lock_guard lock(state_->mutex);
    auto recordIt = std::find_if(
        state_->bindGroups.begin(), state_->bindGroups.end(),
        [handle](const State::BindGroupRecord& record) { return record.handle == handle; });
    if (recordIt == state_->bindGroups.end() || recordIt->state != RuntimeRhiRecordState::Writing ||
        recordIt->writeGeneration != token.writeGeneration) {
        return MakeInvalidData("BindGroupHandle: invalid bind group write token");
    }

    recordIt->state = RuntimeRhiRecordState::Live;
    return Result<void>::Ok();
}

auto GpuRuntime::RetireBindGroup(rhi::BindGroupHandle handle, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::RetireBindGroup");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!handle.IsValid()) {
        return MakeInvalidDataHandle("BindGroupHandle");
    }
    if (!token.IsValid()) {
        return MakeInvalidData("BindGroupHandle: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    auto recordIt = std::find_if(
        state_->bindGroups.begin(), state_->bindGroups.end(),
        [handle](const State::BindGroupRecord& record) { return record.handle == handle; });
    if (recordIt == state_->bindGroups.end() || recordIt->state != RuntimeRhiRecordState::Live) {
        return MakeInvalidData("BindGroupHandle: handle is not owned by this GpuRuntime");
    }
    recordIt->state = RuntimeRhiRecordState::Retiring;
    recordIt->retireToken = token;
    return Result<void>::Ok();
}

auto GpuRuntime::AllocateBindlessSlot(const BindlessSlotDesc& desc) -> Result<BindlessSlotHandle> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::AllocateBindlessSlot");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<BindlessSlotHandle>(std::move(stateValidation));
    }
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
                BindlessCapacityFor(state_->bindlessHighWaterMarks, desc.kind)),
            duct::ErrorSubsystem::Rendering);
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
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::UpdateBindlessSlot");
    if (stateValidation.IsErr()) {
        return stateValidation;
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
    record.state = BindlessRecordState::Resident;
    return Result<void>::Ok();
}

auto GpuRuntime::FreeBindlessSlot(BindlessSlotHandle handle, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::FreeBindlessSlot");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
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

} // namespace duct::gpu_runtime
