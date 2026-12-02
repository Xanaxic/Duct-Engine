#include "gpu_runtime_retirement.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

#include <string>

namespace duct::gpu_runtime {

auto UnusedResourceRetirementToken(rhi::Device& device, const char* debugName)
    -> Result<rhi::GpuRetirementToken> {
    DUCT_TRY_ASSIGN(const auto completed, device.PollCompletedFrontier());
    if (!completed.IsEmpty())
        return Result<rhi::GpuRetirementToken>::Ok({.frontier = completed});
    const auto submitted = device.LastSubmittedRetirementToken();
    if (submitted.IsValid())
        return Result<rhi::GpuRetirementToken>::Ok(submitted);
    return device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, debugName);
}

namespace {

[[nodiscard]] auto IssueCompletedToken(Runtime& runtime, const char* debugName)
    -> Result<rhi::GpuRetirementToken> {
    return runtime.GetDevice().IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                             debugName);
}

[[nodiscard]] auto RetireWithToken(Runtime& runtime, rhi::BufferHandle handle,
                                   rhi::GpuRetirementToken token) -> Result<void> {
    auto retireResult = runtime.RetireBuffer(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    runtime.CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireWithToken(Runtime& runtime, rhi::TextureHandle handle,
                                   rhi::GpuRetirementToken token) -> Result<void> {
    auto retireResult = runtime.RetireTexture(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    runtime.CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireWithToken(Runtime& runtime, rhi::BindGroupHandle handle,
                                   rhi::GpuRetirementToken token) -> Result<void> {
    auto retireResult = runtime.RetireBindGroup(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    runtime.CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireWithToken(Runtime& runtime, rhi::SamplerHandle handle,
                                   rhi::GpuRetirementToken token) -> Result<void> {
    auto retireResult = runtime.ReleaseSampler(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    runtime.CollectRetired();
    return Result<void>::Ok();
}

template <typename HandleT>
[[nodiscard]] auto RetireAfterCompletedWorkImpl(Runtime& runtime, HandleT handle,
                                                const char* debugName) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    return IssueCompletedToken(runtime, debugName).AndThen([&](auto token) {
        return RetireWithToken(runtime, handle, token);
    });
}

} // namespace

auto RetireAfterCompletedWork(Runtime& runtime, rhi::BufferHandle handle, const char* debugName)
    -> Result<void> {
    return RetireAfterCompletedWorkImpl(runtime, handle, debugName);
}

auto RetireAfterCompletedWork(Runtime& runtime, rhi::TextureHandle handle, const char* debugName)
    -> Result<void> {
    return RetireAfterCompletedWorkImpl(runtime, handle, debugName);
}

auto RetireAfterCompletedWork(Runtime& runtime, rhi::BindGroupHandle handle, const char* debugName)
    -> Result<void> {
    return RetireAfterCompletedWorkImpl(runtime, handle, debugName);
}

auto RetireAfterCompletedWork(Runtime& runtime, rhi::SamplerHandle handle, const char* debugName)
    -> Result<void> {
    return RetireAfterCompletedWorkImpl(runtime, handle, debugName);
}

void Runtime::CollectRetired() {
    assert(state_ && state_->device != nullptr);
    auto polled = state_->device->PollCompletedFrontier();
    if (polled.IsErr())
        return;
    const auto completed = polled.Unwrap();
    std::lock_guard lock(state_->mutex);

    const auto eachPinnedVersion = [&](const auto& predicate) {
        return state_->indexedTable &&
               std::ranges::any_of(state_->indexedTable->versions, [&](const auto& version) {
                   return (version.readers != 0 || version.lastUse.IsValid()) && predicate(version);
               });
    };
    if (state_->indexedTable) {
        auto& table = *state_->indexedTable;
        for (auto& version : table.versions) {
            if (version.readers == 0 && (!version.lastUse.IsValid() ||
                                         rhi::Completed(completed, version.lastUse.frontier))) {
                version.lastUse = {};
                version.visibleRows.clear();
                version.slots.clear();
                version.textures.clear();
                version.samplers.clear();
            }
        }
        for (auto& row : table.rows) {
            if (row.state == BindlessRecordState::Retired &&
                !eachPinnedVersion([&](const auto& version) {
                    return std::ranges::find(version.visibleRows, row.handle) !=
                           version.visibleRows.end();
                })) {
                row.state = BindlessRecordState::Free;
                if (++row.handle.generation == 0)
                    ++row.handle.generation;
                table.freeRows.push_back(row.handle.index);
            }
        }
    }
    for (std::size_t kind = 0; kind < state_->bindlessSlots.size(); ++kind) {
        for (auto& slot : state_->bindlessSlots[kind]) {
            if (slot.state == BindlessRecordState::Retired &&
                (!slot.retireToken.IsValid() ||
                 rhi::Completed(completed, slot.retireToken.frontier)) &&
                !eachPinnedVersion([&](const auto& version) {
                    return std::ranges::find(version.slots, slot.handle) != version.slots.end();
                })) {
                slot.state = BindlessRecordState::Free;
                if (++slot.handle.generation == 0)
                    ++slot.handle.generation;
                slot.retireToken = {};
                slot.texture.Reset();
                slot.samplers = {};
                state_->freeBindlessSlots[kind].push_back(slot.handle.index);
            }
        }
    }

    auto bufferIt = state_->buffers.begin();
    while (bufferIt != state_->buffers.end()) {
        if (bufferIt->state == RhiRecordState::Retiring &&
            rhi::Completed(completed, bufferIt->retireToken.frontier)) {
            state_->device->DestroyBuffer(bufferIt->handle);
            bufferIt = state_->buffers.erase(bufferIt);
        } else {
            ++bufferIt;
        }
    }

    auto textureIt = state_->textures.begin();
    while (textureIt != state_->textures.end()) {
        if (textureIt->state == RhiRecordState::Retiring &&
            rhi::Completed(completed, textureIt->retireToken.frontier) &&
            !eachPinnedVersion([&](const auto& version) {
                return std::ranges::find(version.textures, textureIt->handle) !=
                       version.textures.end();
            })) {
            state_->device->DestroyTexture(textureIt->handle);
            if (textureIt->growthBytes != 0 &&
                textureIt->growthRevision == state_->localVramBudget.revision) {
                state_->pendingBudgetAllocationReleases.push_back(
                    {textureIt->handle, textureIt->growthBytes});
            }
            textureIt = state_->textures.erase(textureIt);
        } else {
            ++textureIt;
        }
    }

    auto bindGroupIt = state_->bindGroups.begin();
    while (bindGroupIt != state_->bindGroups.end()) {
        if (bindGroupIt->state == RhiRecordState::Retiring &&
            rhi::Completed(completed, bindGroupIt->retireToken.frontier)) {
            state_->device->FreeBindGroup(bindGroupIt->handle);
            FreeDescriptorRecordLocked(*state_, bindGroupIt->descriptor);
            bindGroupIt = state_->bindGroups.erase(bindGroupIt);
        } else {
            ++bindGroupIt;
        }
    }

    for (auto& record : state_->allocations) {
        if (record.state == AllocationRecordState::Retiring &&
            rhi::Completed(completed, record.retireToken.frontier)) {
            record.state = AllocationRecordState::Free;
            ++record.handle.generation;
            record.retireToken = {};
        }
    }

    for (auto& record : state_->descriptors) {
        if (record.state == DescriptorRecordState::Retired &&
            rhi::Completed(completed, record.retireToken.frontier)) {
            record.state = DescriptorRecordState::Free;
            ++record.allocation.generation;
            record.retireToken = {};
            record.writeGeneration = 0;
        }
    }

    auto samplerIt = state_->samplers.begin();
    while (samplerIt != state_->samplers.end()) {
        if (samplerIt->state == SamplerCacheRecordState::Retiring && samplerIt->refCount == 0 &&
            rhi::Completed(completed, samplerIt->retireToken.frontier) &&
            !eachPinnedVersion([&](const auto& version) {
                return std::ranges::find(version.samplers, samplerIt->handle) !=
                       version.samplers.end();
            })) {
            state_->device->DestroySampler(samplerIt->handle);
            samplerIt = state_->samplers.erase(samplerIt);
        } else {
            ++samplerIt;
        }
    }

    for (auto& record : state_->uploads) {
        if (record.state == TicketState::Submitted || record.state == TicketState::WaitingForGpu) {
            if (rhi::Completed(completed, record.retireToken.frontier)) {
                record.state = TicketState::Resident;
                record.targetResidencyPublished = true;
                ReleaseStagingRingRecordLocked(*state_, record.ticket);
            } else if (record.state == TicketState::Submitted) {
                record.state = TicketState::WaitingForGpu;
            }
        }
    }
    // A failed upload that was already submitted has no live ticket in the loop above; its ring
    // bytes stay occupied until the device proves the submitted work retired.
    std::erase_if(state_->stagingRingRecords, [&](const auto& record) {
        return record.submitted && rhi::Completed(completed, record.retireToken.frontier);
    });

    for (auto& record : state_->readbacks) {
        if (record.state == TicketState::Submitted || record.state == TicketState::WaitingForGpu) {
            if (rhi::Completed(completed, record.retireToken.frontier)) {
                record.state = TicketState::Ready;
            } else if (record.state == TicketState::Submitted) {
                record.state = TicketState::WaitingForGpu;
            }
        }
    }
}

} // namespace duct::gpu_runtime
