#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

namespace duct::gpu_runtime {

auto Runtime::ReadbackQueueCapacityBytes() const noexcept -> std::uint64_t {
    assert(state_);
    return state_->readbackQueueCapacityBytes;
}

auto Runtime::EnqueueReadback(const ReadbackDesc& desc) -> Result<ReadbackTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::EnqueueReadback");
    if (stateValidation.IsErr()) {
        return StateError<ReadbackTicket>(std::move(stateValidation));
    }
    if (desc.size == 0) {
        return Result<ReadbackTicket>::Err(ErrorCode::InvalidData,
                                           "GpuReadbackTicket: size must be > 0",
                                           duct::ErrorSubsystem::Rendering);
    }

    if (desc.buffer.IsValid()) {
        DUCT_TRY_ASSIGN(auto info, state_->device->GetBufferInfo(desc.buffer));
        if (info.memoryUsage != rhi::MemoryUsage::GpuToCpu || desc.byteOffset > info.size ||
            desc.size > info.size - desc.byteOffset)
            return Result<ReadbackTicket>::Err(
                ErrorCode::InvalidData,
                "Readback buffer is not host-readable or its range is too small",
                ErrorSubsystem::Rendering);
    }

    std::lock_guard lock(state_->mutex);
    const std::uint64_t inFlight = ReadbackQueueInFlightBytes(*state_);
    if (desc.size > state_->readbackQueueCapacityBytes - inFlight) {
        return Result<ReadbackTicket>::Err(ErrorCode::OutOfMemory,
                                           "GpuRuntime readback queue full: capacity=" +
                                               std::to_string(state_->readbackQueueCapacityBytes) +
                                               ", inFlight=" + std::to_string(inFlight) +
                                               ", requested=" + std::to_string(desc.size),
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
    record.ticket = ReadbackTicket{.index = index, .generation = generation};
    record.buffer = desc.buffer;
    record.state = TicketState::Staged;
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
    return Result<ReadbackTicket>::Ok(record.ticket);
}

auto Runtime::EnqueueReadback(std::uint64_t size, const char* debugName) -> Result<ReadbackTicket> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::EnqueueReadback");
    if (stateValidation.IsErr()) {
        return StateError<ReadbackTicket>(std::move(stateValidation));
    }
    return EnqueueReadback(ReadbackDesc{.size = size, .debugName = debugName});
}

auto Runtime::SubmitReadback(ReadbackTicket ticket, rhi::GpuRetirementToken token) -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::SubmitReadback");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!token.IsValid() ||
        token.frontier.deviceGeneration != state_->device->QueueDeviceGeneration()) {
        return MakeInvalidData("GpuReadbackTicket: retirement token must be valid");
    }

    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->readbacks.size()) {
        return MakeInvalidDataHandle("GpuReadbackTicket");
    }
    auto& record = state_->readbacks[ticket.index];
    if (!(record.ticket == ticket) || record.state != TicketState::Staged) {
        return MakeInvalidData("GpuReadbackTicket: readback must be Staged before submit");
    }
    record.state = TicketState::Submitted;
    record.retireToken = token;
    return Result<void>::Ok();
}

auto Runtime::MarkReadbackReady(ReadbackTicket ticket) -> Result<void> {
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
    if (record.state != TicketState::Submitted && record.state != TicketState::WaitingForGpu) {
        return MakeInvalidData("GpuReadbackTicket: readback is not waiting for GPU progress");
    }
    if (!state_->device->IsFrontierRetired(record.retireToken.frontier)) {
        if (record.state == TicketState::Submitted) {
            record.state = TicketState::WaitingForGpu;
        }
        return MakeInvalidData("GpuReadbackTicket: readback is not ready");
    }
    record.state = TicketState::Ready;
    return Result<void>::Ok();
}

auto Runtime::BeginReadbackAccess(ReadbackTicket ticket) -> Result<ReadbackLease> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::BeginReadbackAccess");
    if (stateValidation.IsErr()) {
        return StateError<ReadbackLease>(std::move(stateValidation));
    }
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->readbacks.size()) {
        return Result<ReadbackLease>::Err(ErrorCode::InvalidData,
                                          "GpuReadbackTicket: stale or invalid handle",
                                          duct::ErrorSubsystem::Rendering);
    }
    auto& record = state_->readbacks[ticket.index];
    if (!(record.ticket == ticket)) {
        return Result<ReadbackLease>::Err(ErrorCode::InvalidData,
                                          "GpuReadbackTicket: stale or invalid handle",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (record.state != TicketState::Ready) {
        return Result<ReadbackLease>::Err(
            ErrorCode::InvalidState, "GpuReadbackTicket: readback must be Ready before mapping",
            duct::ErrorSubsystem::Rendering);
    }
    record.state = TicketState::Mapped;
    ++record.mappingGeneration;
    return Result<ReadbackLease>::Ok(ReadbackLease{
        .ticket = ticket,
        .generation = record.mappingGeneration,
        .size = record.size,
        .invalidateRequired = record.invalidateRequired,
        .invalidateOffset = record.invalidateOffset,
        .invalidateSize = record.invalidateSize,
    });
}

auto Runtime::EndReadbackAccess(ReadbackLease lease) -> Result<void> {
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
    if (!(record.ticket == ticket) || record.state != TicketState::Mapped ||
        record.mappingGeneration != lease.generation) {
        return MakeInvalidData("GpuReadbackTicket: invalid or expired readback mapping lease");
    }
    record.state = TicketState::Consumed;
    QueueReusableReadback(*state_, record);
    return Result<void>::Ok();
}

auto Runtime::ConsumeReadback(ReadbackTicket ticket) -> Result<void> {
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
    if (record.state != TicketState::Ready) {
        return MakeInvalidData("GpuReadbackTicket: readback must be Ready before consume");
    }
    record.state = TicketState::Consumed;
    QueueReusableReadback(*state_, record);
    return Result<void>::Ok();
}

auto Runtime::AbortReadback(ReadbackTicket ticket) -> Result<void> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::AbortReadback"));
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->readbacks.size())
        return MakeInvalidDataHandle("GpuReadbackTicket");
    auto& record = state_->readbacks[ticket.index];
    if (!(record.ticket == ticket) ||
        (record.state != TicketState::Staged && !state_->device->IsDeviceLost()))
        return MakeInvalidData(
            "Only an unsubmitted readback or a lost device generation may be aborted");
    record.state = TicketState::Failed;
    QueueReusableReadback(*state_, record);
    return Result<void>::Ok();
}

auto Runtime::GetReadbackState(ReadbackTicket ticket) const -> Result<TicketState> {
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::GetReadbackState"));
    std::lock_guard lock(state_->mutex);
    if (!ticket.IsValid() || ticket.index >= state_->readbacks.size() ||
        !(state_->readbacks[ticket.index].ticket == ticket))
        return Result<TicketState>::Err(ErrorCode::InvalidData, "Stale readback ticket",
                                        ErrorSubsystem::Rendering);
    return Result<TicketState>::Ok(state_->readbacks[ticket.index].state);
}

auto Runtime::ReadReadback(ReadbackTicket ticket, std::span<std::byte> bytes) -> Result<void> {
    bool consumed = false;
    return ReadReadbackImpl(ticket, bytes, consumed);
}

auto Runtime::ReadReadbackImpl(ReadbackTicket ticket, std::span<std::byte> bytes, bool& wasConsumed)
    -> Result<void> {
    wasConsumed = false;
    DUCT_TRY(ValidateRuntimeState(state_, "GpuRuntime::ReadReadback"));
    rhi::BufferHandle buffer{};
    rhi::GpuRetirementToken token{};
    std::uint64_t offset = 0;
    {
        std::lock_guard lock(state_->mutex);
        if (!ticket.IsValid() || ticket.index >= state_->readbacks.size())
            return MakeInvalidDataHandle("GpuReadbackTicket");
        const auto& record = state_->readbacks[ticket.index];
        if (!(record.ticket == ticket) || record.state != TicketState::Ready ||
            !record.buffer.IsValid() || bytes.size() != record.size)
            return MakeInvalidData(
                "Readback requires a Ready bound buffer and an exact output span");
        buffer = record.buffer;
        token = record.retireToken;
        offset = record.byteOffset;
    }
    DUCT_TRY_ASSIGN(auto lease, BeginReadbackAccess(ticket));
    auto read = state_->device->ReadCompletedBuffer(buffer, offset, bytes, token);
    auto consumed = EndReadbackAccess(lease);
    wasConsumed = consumed.IsOk();
    if (read.IsErr()) {
        auto error = std::move(read).TakeError();
        if (consumed.IsErr())
            error = std::move(error).WithRelated(std::move(consumed).TakeError());
        return Result<void>::Err(std::move(error));
    }
    return consumed;
}

auto Runtime::FinishReadback(ReadbackTicket& ticket, std::span<std::byte> bytes) -> Result<void> {
    DUCT_TRY_ASSIGN(auto state, GetReadbackState(ticket));
    if (state != TicketState::Ready)
        DUCT_TRY(MarkReadbackReady(ticket));
    bool consumed = false;
    auto result = Result<void>::Ok();
    if (bytes.empty()) {
        result = ConsumeReadback(ticket);
        consumed = result.IsOk();
    } else {
        result = ReadReadbackImpl(ticket, bytes, consumed);
    }
    if (consumed)
        ticket = {};
    return result;
}

auto Runtime::FinishReadback(ReadbackTicket& ticket, rhi::BufferHandle& buffer,
                             rhi::GpuRetirementToken submitted, std::span<std::byte> bytes)
    -> Result<void> {
    auto completed = ticket.IsValid() ? FinishReadback(ticket, bytes) : Result<void>::Ok();
    if (!ticket.IsValid() && buffer.IsValid()) {
        auto retired = RetireBuffer(buffer, submitted);
        if (retired.IsOk())
            buffer.Reset();
        else if (completed.IsErr())
            return Result<void>::Err(
                std::move(completed).TakeError().WithRelated(std::move(retired).TakeError()));
        else
            return retired;
    }
    return completed;
}

} // namespace duct::gpu_runtime
