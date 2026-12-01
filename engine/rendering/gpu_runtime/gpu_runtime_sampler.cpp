#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

namespace duct::gpu_runtime {

auto Runtime::AcquireSampler(const rhi::SamplerDesc& desc) -> Result<rhi::SamplerHandle> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::AcquireSampler");
    if (stateValidation.IsErr()) {
        return StateError<rhi::SamplerHandle>(std::move(stateValidation));
    }
    std::lock_guard lock(state_->mutex);
    for (auto& record : state_->samplers) {
        if (record.state == SamplerCacheRecordState::Live && SamplerDescEqual(record.desc, desc)) {
            ++record.refCount;
            return Result<rhi::SamplerHandle>::Ok(record.handle);
        }
    }

    auto createResult = state_->device->CreateSampler(desc);
    if (createResult.IsErr()) {
        return Result<rhi::SamplerHandle>::Err(std::move(createResult).TakeError());
    }
    State::SamplerCacheRecord record;
    record.desc = desc;
    record.desc.debugName = nullptr;
    record.debugName = DebugNameOrEmpty(desc.debugName);
    record.handle = createResult.Unwrap();
    record.refCount = 1;
    state_->samplers.push_back(std::move(record));
    return createResult;
}

auto Runtime::ReleaseSampler(rhi::SamplerHandle handle, rhi::GpuRetirementToken token)
    -> Result<void> {
    auto stateValidation = ValidateRuntimeState(state_, "GpuRuntime::ReleaseSampler");
    if (stateValidation.IsErr()) {
        return stateValidation;
    }
    if (!token.IsValid() ||
        token.frontier.deviceGeneration != state_->device->QueueDeviceGeneration()) {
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
        recordIt->state = SamplerCacheRecordState::Retiring;
        recordIt->retireToken = token;
    }
    return Result<void>::Ok();
}

} // namespace duct::gpu_runtime
