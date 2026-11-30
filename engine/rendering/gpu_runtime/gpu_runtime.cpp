#include "engine/rendering/gpu_runtime/gpu_runtime_internal.h"

#include <atomic>

namespace duct::gpu_runtime {

Runtime::State::~State() {
    if (stagingBuffer.IsValid() && !device->IsDeviceLost()) {
        device->DestroyBuffer(stagingBuffer);
    }
}

Runtime::Runtime(const CreateDesc& desc) : state_(std::make_shared<State>()) {
    static std::atomic<std::uint64_t> nextDeviceEpoch{1};
    state_->deviceEpoch = nextDeviceEpoch.fetch_add(1, std::memory_order_relaxed);
    state_->device = desc.device;
    state_->ownerThread = std::this_thread::get_id();
    state_->debugName = desc.debugName;
    state_->descriptorCapacities = desc.descriptorPools;
    state_->bindlessCapacities = desc.bindlessTables;
    state_->stagingRingCapacityBytes = desc.stagingRingCapacityBytes;
    state_->stagingRingAlignment = desc.stagingRingAlignment;
    state_->readbackQueueCapacityBytes = desc.readbackQueueCapacityBytes;
    state_->pressureLevel = desc.deterministicPressureLevel;
    state_->budgetProvider = desc.budgetProvider;
    state_->uploadStagingAllocationProbe = desc.uploadStagingAllocationProbe;
    state_->uploadStagingReservationProbe = desc.uploadStagingReservationProbe;
}

auto Runtime::Create(const CreateDesc& desc) -> Result<Runtime> {
    if (desc.device == nullptr) {
        return Result<Runtime>::Err(ErrorCode::InvalidData,
                                    "GpuRuntimeCreateDesc: device must not be null",
                                    duct::ErrorSubsystem::Rendering);
    }
    if (desc.descriptorPools.global == 0 || desc.descriptorPools.frame == 0 ||
        desc.descriptorPools.transient == 0 || desc.descriptorPools.bindlessTable == 0 ||
        desc.descriptorPools.samplerCache == 0) {
        return Result<Runtime>::Err(ErrorCode::InvalidData,
                                    "GpuRuntimeCreateDesc: descriptor pool capacities must be > 0",
                                    duct::ErrorSubsystem::Rendering);
    }
    if (desc.bindlessTables.sampledTextures == 0 || desc.bindlessTables.storageTextures == 0 ||
        desc.bindlessTables.buffers == 0 || desc.bindlessTables.samplers == 0) {
        return Result<Runtime>::Err(ErrorCode::InvalidData,
                                    "GpuRuntimeCreateDesc: bindless table capacities must be > 0",
                                    duct::ErrorSubsystem::Rendering);
    }
    if (desc.stagingRingCapacityBytes == 0 || !IsPowerOfTwo(desc.stagingRingAlignment)) {
        return Result<Runtime>::Err(
            ErrorCode::InvalidData,
            "GpuRuntimeCreateDesc: staging ring capacity and alignment must be valid",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.readbackQueueCapacityBytes == 0) {
        return Result<Runtime>::Err(ErrorCode::InvalidData,
                                    "GpuRuntimeCreateDesc: readback queue capacity must be > 0",
                                    duct::ErrorSubsystem::Rendering);
    }
    return Result<Runtime>::Ok(Runtime(desc));
}

auto Runtime::GetDevice() const noexcept -> rhi::Device& {
    assert(state_ && state_->device != nullptr);
    return *state_->device;
}

auto Runtime::DebugName() const noexcept -> const char* {
    assert(state_ && state_->device != nullptr);
    return state_->debugName;
}

} // namespace duct::gpu_runtime
