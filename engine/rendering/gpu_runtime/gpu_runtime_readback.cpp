#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

namespace duct::gpu_runtime {

auto GpuRuntime::EnqueueReadback(const GpuReadbackDesc& desc) -> Result<GpuReadbackTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::EnqueueReadback");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuReadbackTicket>(std::move(stateValidation));
    }
    if (desc.size == 0) {
        return Result<GpuReadbackTicket>::Err(ErrorCode::InvalidData,
                                              "GpuReadbackTicket: size must be > 0",
                                              duct::ErrorSubsystem::Rendering);
    }

    std::lock_guard lock(state_->mutex);
    const std::uint64_t inFlight = ReadbackQueueInFlightBytes(*state_);
    if (desc.size > state_->readbackQueueCapacityBytes - inFlight) {
        return Result<GpuReadbackTicket>::Err(
            ErrorCode::OutOfMemory,
            "GpuRuntime readback queue full: capacity=" +
                std::to_string(state_->readbackQueueCapacityBytes) + ", inFlight=" +
                std::to_string(inFlight) + ", requested=" + std::to_string(desc.size),
            duct::ErrorSubsystem::Rendering);
    }

    std::uint32_t index = 0;
    std::uint32_t generation = 1;
    if (!state_->freeReadbackIndices.empty()) {
        index = state_->freeReadbackIndices.back();
        state_->freeReadbackIndices.pop_back();
        generation = state_->readbacks[index].ticket.generation + 1;
    } else {
        index = static_cast<std::uint32_t>(state_->readbacks.size());
    }
    State::ReadbackRecord record;
    record.ticket = GpuReadbackTicket{.index = index, .generation = generation};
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
    if (index < state_->readbacks.size()) {
        state_->readbacks[index] = record;
    } else {
        state_->readbacks.push_back(record);
    }
    return Result<GpuReadbackTicket>::Ok(record.ticket);
}

auto GpuRuntime::EnqueueReadback(std::uint64_t size, const char* debugName)
    -> Result<GpuReadbackTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::EnqueueReadback");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuReadbackTicket>(std::move(stateValidation));
    }
    return EnqueueReadback(GpuReadbackDesc{.size = size, .debugName = debugName});
}

auto GpuRuntime::SubmitReadback(GpuReadbackTicket ticket, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::SubmitReadback");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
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
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::MarkReadbackReady");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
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
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::BeginReadbackAccess");
    if (stateValidation.IsErr()) {
        return RuntimeStateError<GpuReadbackLease>(std::move(stateValidation));
    }
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->readbacks.size()) {
        return Result<GpuReadbackLease>::Err(ErrorCode::InvalidData,
                                             "GpuReadbackTicket: stale or invalid handle",
                                             duct::ErrorSubsystem::Rendering);
    }
    auto& record = state_->readbacks[ticket.index];
    if (!(record.ticket == ticket)) {
        return Result<GpuReadbackLease>::Err(ErrorCode::InvalidData,
                                             "GpuReadbackTicket: stale or invalid handle",
                                             duct::ErrorSubsystem::Rendering);
    }
    if (record.state != GpuTicketState::Ready) {
        return Result<GpuReadbackLease>::Err(
            ErrorCode::InvalidState, "GpuReadbackTicket: readback must be Ready before mapping",
            duct::ErrorSubsystem::Rendering);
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
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::EndReadbackAccess");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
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
    QueueReusableReadback(*state_, record);
    return Result<void>::Ok();
}

auto GpuRuntime::ConsumeReadback(GpuReadbackTicket ticket) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::ConsumeReadback");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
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
    QueueReusableReadback(*state_, record);
    return Result<void>::Ok();
}

} // namespace duct::gpu_runtime
