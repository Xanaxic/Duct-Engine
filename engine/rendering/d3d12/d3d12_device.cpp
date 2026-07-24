#include "d3d12_device_internal.h"

#include "d3d12_adapter.h"
#include "d3d12_debug.h"
#include "d3d12_descriptor_storage.h"
#include "d3d12_device_lost.h"
#include "d3d12_frame_executor.h"
#include "d3d12_gpu_allocator.h"
#include "d3d12_pipeline.h"
#include "d3d12_present_status.h"
#include "d3d12_presentation_target.h"
#include "d3d12_resource_registry.h"
#include "d3d12_resource_state.h"
#include "d3d12_validation_diagnostics.h"
#include "d3d12_window.h"
#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/presentation_target_registry_internal.h"
#include "engine/rendering/rhi/presentation_target_retirement_internal.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <d3d12.h>
#include <dwmapi.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12 {

namespace {

[[nodiscard]] auto ToD3D12DescriptorStorageBudget(const RHIDescriptorHeapBudget& budget) noexcept
    -> D3D12DescriptorStorageBudget {
    return D3D12DescriptorStorageBudget{
        .viewDescriptors = budget.viewDescriptors,
        .samplerDescriptors = budget.samplerDescriptors,
    };
}

} // namespace

using Microsoft::WRL::ComPtr;
using namespace device_detail;

D3D12Device::Impl::~Impl() {
    Destroy();
}

void D3D12Device::Impl::Destroy() noexcept {
    if (device_ != nullptr && commandQueue_ != nullptr) {
        auto waitResult = WaitForGpu();
        if (waitResult.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, waitResult.GetError());
            if (validationDiagnostics_.has_value()) {
                validationDiagnostics_->RecordInfrastructureFailure(
                    waitResult.GetError().Message());
            }
        }
    }

    currentCommandList_.reset();
    frameExecutor_.Shutdown();
    presentationTargets_.clear();
    commandQueue_.Reset();
    ReleaseAllRegisteredResources();
    auto allocatorReset = gpuAllocator_.Reset();
    if (allocatorReset.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, allocatorReset.GetError());
        if (validationDiagnostics_.has_value()) {
            validationDiagnostics_->RecordInfrastructureFailure(
                allocatorReset.GetError().Message());
        }
    }
    descriptorStorage_ = D3D12DescriptorStorage{};
    if (validationDiagnostics_.has_value()) {
        validationDiagnostics_->DrainAndReleaseDeviceMessages();
    }
    device_.Reset();
    adapter_.Reset();
    factory_.Reset();
    if (validationDiagnostics_.has_value()) {
        validationDiagnostics_->FinalizeAfterDeviceTeardown();
    }
}

void D3D12Device::Impl::ReleaseAllRegisteredResources() noexcept {
    registries_.graphicsPipelines.ForEachRecord(
        [](std::uint32_t, D3D12GraphicsPipelineRecord& record) {
            record.pipeline = D3D12GraphicsPipeline{};
        });
    registries_.pipelineLayouts.ForEachRecord([](std::uint32_t, D3D12PipelineLayoutRecord& record) {
        record.rootSignature = D3D12RootSignature{};
        record.rootSignaturePlan = D3D12RootSignaturePlan{};
        record.bindGroupLayouts.clear();
        record.pushConstantRanges.clear();
    });
    registries_.shaderModules.ForEachRecord([](std::uint32_t, D3D12ShaderModuleRecord& record) {
        record.module = D3D12ShaderModule{};
    });
    registries_.buffers.ForEachRecord([this](std::uint32_t, D3D12BufferRecord& record) {
        record.resource.Reset();
        if (record.allocation.IsValid()) {
            gpuAllocator_.Release(record.allocation);
        }
    });
    registries_.textures.ForEachRecord([this](std::uint32_t, D3D12TextureRecord& record) {
        record.resource.Reset();
        record.rtvHeap.Reset();
        record.dsvHeap.Reset();
        record.hasRtv = false;
        record.hasDsv = false;
        if (record.allocation.IsValid()) {
            gpuAllocator_.Release(record.allocation);
        }
    });
    registries_.backingBlocks.ForEachRecord([this](std::uint32_t, D3D12BackingBlockRecord& record) {
        if (record.allocation.IsValid()) {
            gpuAllocator_.Release(record.allocation);
        }
    });
}

[[nodiscard]] auto D3D12Device::Impl::DeviceLostMessage(const char* operation) const
    -> std::string {
    std::string message = operation;
    message += ": D3D12 device is lost";
    const auto& lostInfo = deviceLostTracker_.LostInfo();
    if (!lostInfo.message.empty()) {
        message += " (";
        message += lostInfo.message;
        message += ")";
    }
    return message;
}

[[nodiscard]] auto D3D12Device::Impl::SignalFence(const char* operation) -> Result<std::uint64_t> {
    return frameExecutor_.SignalFence(operation);
}

[[nodiscard]] auto D3D12Device::Impl::WaitForFenceValue(std::uint64_t value, const char* operation)
    -> Result<void> {
    return frameExecutor_.WaitForFenceValue(value, operation);
}

[[nodiscard]] auto D3D12Device::Impl::BeginFrameExecution() -> Result<void> {
    auto beginResult = frameExecutor_.BeginFrame();
    if (beginResult.IsOk()) {
        ReleaseCompletedRetirements();
    }
    return beginResult;
}

[[nodiscard]] auto D3D12Device::Impl::WaitForGpu() -> Result<void> {
    auto waitResult = frameExecutor_.WaitForGpu();
    if (waitResult.IsOk()) {
        ReleaseCompletedRetirements();
    }
    return waitResult;
}

[[nodiscard]] auto D3D12Device::Impl::WaitForFrameCompletion(FrameResourceContext context)
    -> Result<void> {
    auto waitResult = frameExecutor_.WaitForFrameCompletion(context);
    if (waitResult.IsOk()) {
        ReleaseCompletedRetirements();
    }
    return waitResult;
}

[[nodiscard]] auto D3D12Device::Impl::IsFrameInProgress() const noexcept -> bool {
    return frameExecutor_.IsFrameInProgress();
}

[[nodiscard]] auto D3D12Device::Impl::FrameSerial() const noexcept -> std::uint64_t {
    return frameExecutor_.FrameSerial();
}

void D3D12Device::Impl::EndFrameAfterFailure() noexcept {
    currentCommandList_.reset();
    frameExecutor_.EndFrameAfterFailure();
}

void D3D12Device::Impl::AbortCurrentFrame() noexcept {
    currentCommandList_.reset();
    frameExecutor_.AbortFrame();
}

void D3D12Device::Impl::CompleteSubmittedFrame() noexcept {
    currentCommandList_.reset();
    frameExecutor_.CompleteSubmittedFrame();
    ClearActivePresentationBatch();
}

[[nodiscard]] auto D3D12Device::Impl::BeginInternalCopyCommandList(const char* operation)
    -> Result<D3D12InternalCopyCommandList> {
    return frameExecutor_.BeginInternalCopyCommandList(operation);
}

[[nodiscard]] auto
D3D12Device::Impl::SubmitAndWaitInternalCopy(D3D12InternalCopyCommandList& command,
                                             const char* operation) -> Result<void> {
    auto submitResult = frameExecutor_.SubmitAndWaitInternalCopy(command, operation);
    if (submitResult.IsOk()) {
        ReleaseCompletedRetirements();
    }
    return submitResult;
}

[[nodiscard]] auto D3D12Device::Impl::RefreshCompletedGpuProgress() noexcept -> GpuProgressValue {
    return frameExecutor_.RefreshCompletedGpuProgress();
}

void D3D12Device::Impl::ReleaseCompletedRetirements() noexcept {
    ReleaseCompletedResourceRetirements();
    ReleaseCompletedDescriptorRetirements();
}

D3D12Device::D3D12Device() noexcept = default;
D3D12Device::~D3D12Device() = default;
D3D12Device::D3D12Device(D3D12Device&& other) noexcept = default;
auto D3D12Device::operator=(D3D12Device&& other) noexcept -> D3D12Device& = default;

auto D3D12Device::Create(const RHIConfig& config, const AdapterInfo& adapter,
                         const platform::Window& window) -> Result<RHIDeviceCreateResult> {
    // The adapter resolver probes a native device. Process-global diagnostics must therefore be
    // fixed before FindAdapter, even for the adapter-explicit factory path.
    auto diagnostics = ConfigureD3D12PreDeviceDiagnostics(config);
    if (diagnostics.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(diagnostics).TakeError());
    }

    auto validationSessionResult = D3D12ValidationDiagnosticsSession::Create(config);
    if (validationSessionResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(validationSessionResult).TakeError());
    }
    auto validationSession = std::move(validationSessionResult).Unwrap();

    auto adapterResult = FindAdapter(adapter);
    if (adapterResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(adapterResult).TakeError());
    }

    auto factoryResult = CreateD3D12DxgiFactory();
    if (factoryResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(factoryResult).TakeError());
    }
    auto dxgiDiagnostics = validationSession.ActivateDxgiMessageCollection();
    if (dxgiDiagnostics.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(dxgiDiagnostics).TakeError());
    }

    auto impl = std::make_unique<Impl>();
    impl->validationDiagnostics_.emplace(std::move(validationSession));
    impl->factory_ = std::move(factoryResult).Unwrap();
    impl->adapter_ = std::move(adapterResult).Unwrap();
    auto frameSlotCountResult = ResolveD3D12FrameSlotCount(config.maxFramesInFlight);
    if (frameSlotCountResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(frameSlotCountResult).TakeError());
    }
    const std::uint32_t framesInFlight = frameSlotCountResult.Unwrap();
    impl->enableDebugLabels_ = config.enableDebugLabels;
    impl->featureProfile_ = MakeD3D12FeatureProfile();

    HRESULT result = D3D12CreateDevice(impl->adapter_.Get(), D3D_FEATURE_LEVEL_11_0,
                                       IID_PPV_ARGS(impl->device_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<RHIDeviceCreateResult>::Err(MakeD3D12Error("D3D12CreateDevice", result));
    }

    auto infoQueueResult = impl->validationDiagnostics_->AttachDevice(*impl->device_.Get());
    if (infoQueueResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(infoQueueResult).TakeError());
    }
    SetD3D12ObjectName(*impl->device_.Get(), "Duct D3D12 device", config.enableDebugLabels);

    auto descriptorStorageResult = D3D12DescriptorStorage::Create(
        *impl->device_.Get(), ToD3D12DescriptorStorageBudget(config.descriptorHeapBudget));
    if (descriptorStorageResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(descriptorStorageResult).TakeError());
    }
    impl->descriptorStorage_ = std::move(descriptorStorageResult).Unwrap();

    auto allocatorInitResult = impl->gpuAllocator_.Init(D3D12GpuAllocatorInitInfo{
        .adapter = impl->adapter_.Get(),
        .device = impl->device_.Get(),
        .enableDebugLabels = config.enableDebugLabels,
        .enableGpuVirtualAddress = true,
    });
    if (allocatorInitResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(allocatorInitResult).TakeError());
    }
    impl->capabilities_ = QueryD3D12BackendCapabilities(*impl->device_.Get(), impl->gpuAllocator_);
    auto createCapabilities = ValidateD3D12DeviceCreateRequiredCapabilities(impl->capabilities_);
    if (createCapabilities.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(createCapabilities).TakeError());
    }
    impl->featureProfile_ = MakeD3D12FeatureProfile(impl->capabilities_);

    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    result = impl->device_->CreateCommandQueue(&queueDesc,
                                               IID_PPV_ARGS(impl->commandQueue_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<RHIDeviceCreateResult>::Err(MakeD3D12Error(impl->deviceLostTracker_,
                                                                 "ID3D12Device::CreateCommandQueue",
                                                                 result, impl->device_.Get()));
    }
    SetD3D12ObjectName(*impl->commandQueue_.Get(), "Duct D3D12 graphics queue",
                       config.enableDebugLabels);

    auto frameExecutorInit = impl->frameExecutor_.Init(D3D12FrameExecutorInitInfo{
        .device = *impl->device_.Get(),
        .commandQueue = *impl->commandQueue_.Get(),
        .deviceLostTracker = impl->deviceLostTracker_,
        .framesInFlight = framesInFlight,
        .enableDebugLabels = config.enableDebugLabels,
    });
    if (frameExecutorInit.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(frameExecutorInit).TakeError());
    }
    impl->presentationBufferCount_ = ResolveD3D12PresentationBufferCount(framesInFlight);
    auto retirementTracker =
        ::duct::rhi::detail::BackendPresentationResourceRetirementTracker::Create(
            kMaxOutstandingPresentationRetirements);
    if (retirementTracker.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(retirementTracker).TakeError());
    }
    try {
        impl->presentationRetirementRecords_.reserve(kMaxOutstandingPresentationRetirements);
    } catch (const std::bad_alloc&) {
        return Result<RHIDeviceCreateResult>::Err(
            ErrorCode::PoolExhausted, "D3D12 retirement payload storage allocation failed",
            ErrorSubsystem::Rendering);
    }
    impl->presentationRetirementTracker_.emplace(std::move(retirementTracker).Unwrap());

    auto primaryTarget = impl->CreatePresentationTargetRecord(
        window,
        PresentationTargetDesc{
            .preferredPresentMode = config.preferredPresentMode,
            .pacingRole = PresentationPacingRole::PrimaryFramePacer,
            .transferSource = config.requireSwapchainTransferSrc,
            .debugName = "primary",
        },
        true);
    if (primaryTarget.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(primaryTarget).TakeError());
    }

    DUCT_LOG_INFO(log::Category{"D3D12"}, "D3D12Device initialized successfully");
    auto device = std::make_unique<D3D12Device>();
    device->impl_ = std::move(impl);
    return Result<RHIDeviceCreateResult>::Ok(
        RHIDeviceCreateResult(std::move(device), primaryTarget.Unwrap()));
}

Backend D3D12Device::GetBackend() const noexcept {
    return Backend::D3D12;
}

auto D3D12Device::GetFeatureProfile() const noexcept -> const RHIFeatureProfile& {
    if (!impl_) {
        Fatal("D3D12Device", "D3D12Device::GetFeatureProfile called before initialization");
    }
    return impl_->featureProfile_;
}

auto D3D12Device::GetValidationDiagnostics() const noexcept -> RhiValidationDiagnosticsHandle {
    return impl_ != nullptr && impl_->validationDiagnostics_.has_value()
               ? impl_->validationDiagnostics_->GetHandle()
               : RhiValidationDiagnosticsHandle{};
}

bool D3D12Device::IsDeviceLost() const noexcept {
    return impl_ != nullptr && impl_->deviceLostTracker_.IsDeviceLost();
}

auto D3D12Device::RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
    -> Result<DeviceLostObserverId> {
    if (!impl_) {
        return Result<DeviceLostObserverId>::Err(ErrorCode::NotInitialized,
                                                 "D3D12 device is not initialized",
                                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->deviceLostTracker_.Register(std::move(callback));
}

void D3D12Device::UnregisterDeviceLostObserver(DeviceLostObserverId id) noexcept {
    if (impl_) {
        impl_->deviceLostTracker_.Unregister(id);
    }
}

auto D3D12Device::GetPreferredDepthFormat() const noexcept -> Format {
    return Format::D32_SFloat;
}

auto D3D12Device::IsDepthFormatSupported(Format format) const noexcept -> bool {
    return format == Format::D32_SFloat || format == Format::D16_UNorm;
}

auto D3D12Device::CaptureResourceLeakReport() const -> RhiResourceLeakReport {
    RhiResourceLeakReport report;
    if (!impl_) {
        return report;
    }

    impl_->registries_.buffers.ForEachRecord(
        [&](std::uint32_t index, const D3D12BufferRecord& record) {
            if (record.state != D3D12RegistryRecordState::Live || record.backingBlock.IsValid()) {
                return;
            }
            report.committedResources.push_back(RhiLiveResourceRecord{
                .owner = "RHI/D3D12",
                .handleKind = "Buffer",
                .debugName = record.debugName,
                .bytes = record.info.size,
                .handleIndex = index,
                .handleGeneration = record.generation,
                .lateDestroy = false,
            });
        });
    impl_->registries_.textures.ForEachRecord(
        [&](std::uint32_t index, const D3D12TextureRecord& record) {
            if (record.state != D3D12RegistryRecordState::Live || record.backingBlock.IsValid()) {
                return;
            }
            report.committedResources.push_back(RhiLiveResourceRecord{
                .owner = "RHI/D3D12",
                .handleKind = "Texture",
                .debugName = record.debugName,
                .bytes = record.allocation.GetSize(),
                .handleIndex = index,
                .handleGeneration = record.generation,
                .lateDestroy = false,
            });
        });
    impl_->registries_.backingBlocks.ForEachRecord(
        [&](std::uint32_t index, const D3D12BackingBlockRecord& record) {
            if (record.state != D3D12RegistryRecordState::Live) {
                return;
            }
            report.backingResources.push_back(RhiLiveResourceRecord{
                .owner = "RHI/D3D12",
                .handleKind = "BackingBlock",
                .debugName = record.debugName,
                .bytes = record.desc.size,
                .handleIndex = index,
                .handleGeneration = record.generation,
                .lateDestroy = record.livePlacedResourceCount != 0,
            });
        });
    return report;
}

auto D3D12Device::CaptureDescriptorHeapDiagnostics() const -> RhiDescriptorHeapDiagnostics {
    RhiDescriptorHeapDiagnostics diagnostics;
    if (!impl_) {
        diagnostics.diagnostic = "D3D12 descriptor heap diagnostics require an initialized device";
        return diagnostics;
    }
    return impl_->descriptorStorage_.CaptureDescriptorHeapDiagnostics();
}

void D3D12Device::WaitIdle() noexcept {
    if (!impl_) {
        return;
    }
    auto waitResult = impl_->WaitForGpu();
    if (waitResult.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, waitResult.GetError());
    }
}

auto D3D12Device::WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "D3D12 device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("WaitForFrameCompletion"),
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->WaitForFrameCompletion(context);
}

auto D3D12Device::GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->frameExecutor_.GetLastSubmittedGpuProgress() : GpuProgressValue{};
}

auto D3D12Device::GetCompletedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->frameExecutor_.GetCompletedGpuProgress() : GpuProgressValue{};
}

auto D3D12Device::IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool {
    return impl_ ? impl_->frameExecutor_.IsGpuProgressRetired(value) : value.value == 0;
}

auto D3D12Device::IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
    GpuQueueClass queue, const char* debugName) -> Result<GpuRetirementToken> {
    if (!impl_) {
        return Result<GpuRetirementToken>::Err(
            ErrorCode::NotInitialized,
            "D3D12 IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork requires an "
            "initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    auto token =
        impl_->frameExecutor_.IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
            queue, debugName);
    if (token.IsOk()) {
        impl_->ReleaseCompletedRetirements();
    }
    return token;
}

auto D3D12Device::GetFrameResourceContext() const -> Result<FrameResourceContext> {
    if (!impl_) {
        return Result<FrameResourceContext>::Err(ErrorCode::NotInitialized,
                                                 "D3D12 device not initialized",
                                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetFrameResourceContext"),
            duct::ErrorSubsystem::Rendering);
    }
    return impl_->frameExecutor_.GetFrameResourceContext();
}

auto D3D12Device::BeginCommandList() -> Result<RHICommandList*> {
    if (!impl_ || !impl_->device_) {
        return Result<RHICommandList*>::Err(ErrorCode::NotInitialized,
                                            "D3D12 BeginCommandList requires an initialized device",
                                            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<RHICommandList*>::Err(ErrorCode::DeviceLost,
                                            impl_->DeviceLostMessage("BeginCommandList"),
                                            duct::ErrorSubsystem::Rendering);
    }
    if (!impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ == 0) {
        return Result<RHICommandList*>::Err(
            ErrorCode::InvalidState, "D3D12 BeginCommandList requires an active presentation batch",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->currentCommandList_ != nullptr) {
        return Result<RHICommandList*>::Err(
            ErrorCode::InvalidState,
            "D3D12 BeginCommandList called while the current frame command list is active",
            duct::ErrorSubsystem::Rendering);
    }
    auto nativeCommandList = impl_->frameExecutor_.ResetCurrentCommandListForRecording();
    if (nativeCommandList.IsErr()) {
        return Result<RHICommandList*>::Err(std::move(nativeCommandList).TakeError());
    }

    impl_->currentCommandList_ = std::make_unique<D3D12Device::Impl::D3D12CommandList>(
        *impl_, *nativeCommandList.Unwrap(), impl_->FrameSerial());
    return Result<RHICommandList*>::Ok(impl_->currentCommandList_.get());
}

} // namespace duct::rhi::d3d12
