#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

#include <string>

namespace duct::gpu_runtime {

namespace {

[[nodiscard]] auto IssueAlreadyCompletedRuntimeTokenForIdleOrSynchronousWork(GpuRuntime& runtime,
                                                                             const char* debugName)
    -> Result<rhi::GpuRetirementToken> {
    return runtime.GetDevice().IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        rhi::GpuQueueClass::Graphics, debugName);
}

[[nodiscard]] auto RetireWithToken(GpuRuntime& runtime, rhi::BufferHandle handle,
                                   rhi::GpuRetirementToken token) -> Result<void> {
    auto retireResult = runtime.RetireBuffer(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    runtime.CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireWithToken(GpuRuntime& runtime, rhi::TextureHandle handle,
                                   rhi::GpuRetirementToken token) -> Result<void> {
    auto retireResult = runtime.RetireTexture(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    runtime.CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireWithToken(GpuRuntime& runtime, rhi::BindGroupHandle handle,
                                   rhi::GpuRetirementToken token) -> Result<void> {
    auto retireResult = runtime.RetireBindGroup(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    runtime.CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireWithToken(GpuRuntime& runtime, rhi::SamplerHandle handle,
                                   rhi::GpuRetirementToken token) -> Result<void> {
    auto retireResult = runtime.ReleaseSampler(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    runtime.CollectRetired();
    return Result<void>::Ok();
}

template <typename HandleT>
[[nodiscard]] auto RetireAfterAlreadyCompletedWorkImpl(GpuRuntime& runtime, HandleT handle,
                                                       const char* debugName) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto tokenResult =
        IssueAlreadyCompletedRuntimeTokenForIdleOrSynchronousWork(runtime, debugName);
    if (tokenResult.IsErr()) {
        return Result<void>::Err(tokenResult.GetError(), std::string(tokenResult.GetMessage()));
    }
    return RetireWithToken(runtime, handle, tokenResult.Unwrap());
}

} // namespace

auto RetireAfterAlreadyCompletedWork(GpuRuntime& runtime, rhi::BufferHandle handle,
                                     const char* debugName) -> Result<void> {
    return RetireAfterAlreadyCompletedWorkImpl(runtime, handle, debugName);
}

auto RetireAfterAlreadyCompletedWork(GpuRuntime& runtime, rhi::TextureHandle handle,
                                     const char* debugName) -> Result<void> {
    return RetireAfterAlreadyCompletedWorkImpl(runtime, handle, debugName);
}

auto RetireAfterAlreadyCompletedWork(GpuRuntime& runtime, rhi::BindGroupHandle handle,
                                     const char* debugName) -> Result<void> {
    return RetireAfterAlreadyCompletedWorkImpl(runtime, handle, debugName);
}

auto RetireAfterAlreadyCompletedWork(GpuRuntime& runtime, rhi::SamplerHandle handle,
                                     const char* debugName) -> Result<void> {
    return RetireAfterAlreadyCompletedWorkImpl(runtime, handle, debugName);
}

void GpuRuntime::CollectRetired() {
    assert(state_ && state_->device != nullptr);
    std::lock_guard lock(state_->mutex);

    auto bufferIt = state_->buffers.begin();
    while (bufferIt != state_->buffers.end()) {
        if (bufferIt->state == RuntimeRhiRecordState::Retiring &&
            state_->device->IsGpuProgressRetired(bufferIt->retireToken.progress)) {
            state_->device->DestroyBuffer(bufferIt->handle);
            bufferIt = state_->buffers.erase(bufferIt);
        } else {
            ++bufferIt;
        }
    }

    auto textureIt = state_->textures.begin();
    while (textureIt != state_->textures.end()) {
        if (textureIt->state == RuntimeRhiRecordState::Retiring &&
            state_->device->IsGpuProgressRetired(textureIt->retireToken.progress)) {
            state_->device->DestroyTexture(textureIt->handle);
            textureIt = state_->textures.erase(textureIt);
        } else {
            ++textureIt;
        }
    }

    auto bindGroupIt = state_->bindGroups.begin();
    while (bindGroupIt != state_->bindGroups.end()) {
        if (bindGroupIt->state == RuntimeRhiRecordState::Retiring &&
            state_->device->IsGpuProgressRetired(bindGroupIt->retireToken.progress)) {
            state_->device->FreeBindGroup(bindGroupIt->handle);
            FreeDescriptorRecordLocked(*state_, bindGroupIt->descriptor);
            bindGroupIt = state_->bindGroups.erase(bindGroupIt);
        } else {
            ++bindGroupIt;
        }
    }

    for (auto& record : state_->allocations) {
        if (record.state == AllocationRecordState::Retiring &&
            state_->device->IsGpuProgressRetired(record.retireToken.progress)) {
            record.state = AllocationRecordState::Free;
            ++record.handle.generation;
            record.retireToken = {};
        }
    }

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
        if (samplerIt->state == SamplerCacheRecordState::Retiring && samplerIt->refCount == 0 &&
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

} // namespace duct::gpu_runtime
