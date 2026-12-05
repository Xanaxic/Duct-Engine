#include "engine/rendering/d3d12/d3d12_device_internal.h"
#include "engine/rendering/d3d12/resources/d3d12_device_resource_util_internal.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/rendering/d3d12/d3d12_adapter.h"
#include "engine/rendering/d3d12/d3d12_debug.h"
#include "engine/rendering/d3d12/d3d12_descriptor_storage.h"
#include "engine/rendering/d3d12/d3d12_device_lost.h"
#include "engine/rendering/d3d12/d3d12_gpu_allocator.h"
#include "engine/rendering/d3d12/d3d12_pipeline.h"
#include "engine/rendering/d3d12/d3d12_present_status.h"
#include "engine/rendering/d3d12/d3d12_presentation_target.h"
#include "engine/rendering/d3d12/d3d12_resource_registry.h"
#include "engine/rendering/d3d12/d3d12_resource_state.h"
#include "engine/rendering/d3d12/d3d12_validation_diagnostics.h"
#include "engine/rendering/d3d12/execution/d3d12_frame_executor.h"
#include "engine/rendering/d3d12/presentation/d3d12_window.h"
#include "engine/rendering/rhi/presentation_target_registry_internal.h"
#include "engine/rendering/rhi/presentation_target_retirement_internal.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <directx/d3d12.h>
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

[[nodiscard]] auto ToD3D12DescriptorStorageBudget(const DescriptorHeapBudget& budget) noexcept
    -> DescriptorStorageBudget {
    return DescriptorStorageBudget{
        .viewDescriptors = budget.viewDescriptors,
        .samplerDescriptors = budget.samplerDescriptors,
    };
}

} // namespace

using Microsoft::WRL::ComPtr;

Device::Impl::~Impl() {
    Destroy();
}

void Device::Impl::Destroy() noexcept {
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
    queueRecordings_ = {};
    frameExecutor_.Shutdown();
    timestampPools_.clear();
    presentationOwner_.reset();
    commandQueue_.Reset();
    ReleaseAllRegisteredResources();
    pipelineLibrary_.Shutdown();
    auto allocatorReset = gpuAllocator_.Reset();
    if (allocatorReset.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, allocatorReset.GetError());
        if (validationDiagnostics_.has_value()) {
            validationDiagnostics_->RecordInfrastructureFailure(
                allocatorReset.GetError().Message());
        }
    }
    descriptorStorage_ = DescriptorStorage{};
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

void Device::Impl::ReleaseAllRegisteredResources() noexcept {
    registries_.computePipelines.ForEachRecord(
        [](std::uint32_t, ComputePipelineRecord& record) { record.pipeline.Reset(); });
    registries_.graphicsPipelines.ForEachRecord([](std::uint32_t, GraphicsPipelineRecord& record) {
        record.pipeline = GraphicsPipeline{};
    });
    registries_.pipelineLayouts.ForEachRecord([](std::uint32_t, PipelineLayoutRecord& record) {
        record.rootSignature = RootSignature{};
        record.rootSignaturePlan = RootSignaturePlan{};
        record.bindGroupLayouts.clear();
        record.pushConstantRanges.clear();
    });
    registries_.shaderModules.ForEachRecord(
        [](std::uint32_t, ShaderModuleRecord& record) { record.module = ShaderModule{}; });
    registries_.accelerationStructures.ForEachRecord(
        [this](std::uint32_t, AccelerationStructureRecord& record) {
            if (record.storage.allocation.IsValid())
                gpuAllocator_.Release(record.storage);
        });
    registries_.buffers.ForEachRecord([this](std::uint32_t, BufferRecord& record) {
        record.resource.Reset();
        if (record.allocation.IsValid()) {
            gpuAllocator_.Release(record.allocation);
        }
    });
    registries_.textures.ForEachRecord([this](std::uint32_t, TextureRecord& record) {
        record.resource.Reset();
        record.rtvHeap.Reset();
        record.dsvHeap.Reset();
        record.hasRtv = false;
        record.hasDsv = false;
        if (record.allocation.IsValid()) {
            gpuAllocator_.Release(record.allocation);
        }
    });
    registries_.backingBlocks.ForEachRecord([this](std::uint32_t, BackingBlockRecord& record) {
        if (record.allocation.IsValid()) {
            gpuAllocator_.Release(record.allocation);
        }
    });
}

[[nodiscard]] auto Device::Impl::DeviceLostMessage(const char* operation) const -> std::string {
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

[[nodiscard]] auto Device::Impl::SignalFence(const char* operation) -> Result<std::uint64_t> {
    return frameExecutor_.SignalFence(operation);
}

[[nodiscard]] auto Device::Impl::WaitForFenceValue(std::uint64_t value, const char* operation)
    -> Result<void> {
    return frameExecutor_.WaitForFenceValue(value, operation);
}

[[nodiscard]] auto Device::Impl::BeginFrameExecution() -> Result<void> {
    auto beginResult = frameExecutor_.BeginFrame();
    if (beginResult.IsOk()) {
        ReleaseRetired();
    }
    return beginResult;
}

[[nodiscard]] auto Device::Impl::WaitForGpu() -> Result<void> {
    auto waitResult = frameExecutor_.WaitForGpu();
    if (waitResult.IsOk()) {
        ReleaseRetired();
    }
    return waitResult;
}

[[nodiscard]] auto Device::Impl::WaitForFrameCompletion(FrameResourceContext context)
    -> Result<void> {
    auto waitResult = frameExecutor_.WaitForFrameCompletion(context);
    if (waitResult.IsOk()) {
        ReleaseRetired();
    }
    return waitResult;
}

[[nodiscard]] auto Device::Impl::IsFrameInProgress() const noexcept -> bool {
    return frameExecutor_.IsFrameInProgress();
}

[[nodiscard]] auto Device::Impl::FrameSerial() const noexcept -> std::uint64_t {
    return frameExecutor_.FrameSerial();
}

void Device::Impl::EndFrameAfterFailure() noexcept {
    currentCommandList_.reset();
    frameExecutor_.EndFrameAfterFailure();
}

void Device::Impl::AbortCurrentFrame() noexcept {
    currentCommandList_.reset();
    frameExecutor_.AbortFrame();
}

void Device::Impl::CompleteSubmittedFrame() noexcept {
    currentCommandList_.reset();
    frameExecutor_.CompleteFrame();
    if (presentationOwner_ != nullptr) {
        presentationOwner_->ClearActiveBatch();
    }
}

[[nodiscard]] auto Device::Impl::BeginInternalCopyCommandList(const char* operation)
    -> Result<InternalCopyCommandList> {
    return frameExecutor_.BeginInternalCopyCommandList(operation);
}

[[nodiscard]] auto Device::Impl::SubmitAndWaitInternalCopy(InternalCopyCommandList& command,
                                                           const char* operation,
                                                           std::uint64_t* waitNanoseconds)
    -> Result<void> {
    auto submitResult =
        frameExecutor_.SubmitAndWaitInternalCopy(command, operation, waitNanoseconds);
    if (submitResult.IsOk()) {
        ReleaseRetired();
    }
    return submitResult;
}

[[nodiscard]] auto Device::Impl::RefreshCompletedGpuProgress() noexcept -> GpuProgressValue {
    return frameExecutor_.RefreshCompletedGpuProgress();
}

auto Device::Impl::TrackCommandListUses(const CommandList& list, GpuFrontier submitted)
    -> Result<void> {
    const auto mark = [&](auto& registry, auto uses) -> Result<void> {
        for (const auto handle : uses) {
            DUCT_TRY_ASSIGN(const auto record,
                            registry.Lookup(handle, "Tracking D3D12 submission"));
            auto& lastUse = record.get().lastUseFrontier;
            lastUse = Join(lastUse, submitted);
        }
        return Result<void>::Ok();
    };
    DUCT_TRY(mark(registries_.accelerationStructures, list.UsedAccelerationStructures()));
    DUCT_TRY(mark(registries_.buffers, list.UsedBuffers()));
    DUCT_TRY(mark(registries_.textures, list.UsedTextures()));
    DUCT_TRY(mark(registries_.pipelineLayouts, list.UsedPipelineLayouts()));
    DUCT_TRY(mark(registries_.graphicsPipelines, list.UsedGraphicsPipelines()));
    DUCT_TRY(mark(registries_.computePipelines, list.UsedComputePipelines()));
    return mark(registries_.bindGroups, list.UsedBindGroups());
}

void Device::Impl::ReleaseRetired() noexcept {
    ReleaseRetiredResources();
    ReleaseRetiredDescriptors();
}

Device::Device() noexcept = default;
Device::~Device() = default;
Device::Device(Device&& other) noexcept = default;
auto Device::operator=(Device&& other) noexcept -> Device& = default;

auto Device::Create(const Config& config, const AdapterInfo& adapter,
                    const platform::Window& window) -> Result<DeviceCreateResult> {
    // The adapter resolver probes a native device. Process-global diagnostics must therefore be
    // fixed before FindAdapter, even for the adapter-explicit factory path.
    auto diagnostics = ConfigurePreDeviceDiagnostics(config);
    if (diagnostics.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(diagnostics).TakeError());
    }

    DUCT_TRY_ASSIGN(auto validationSession, ValidationDiagnosticsSession::Create(config));

    auto adapterResult = FindAdapter(adapter);
    if (adapterResult.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(adapterResult).TakeError());
    }

    auto factoryResult = CreateDxgiFactory();
    if (factoryResult.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(factoryResult).TakeError());
    }
    DUCT_TRY(validationSession.ActivateDxgiMessageCollection());

    auto impl = std::make_unique<Impl>();
    impl->validationDiagnostics_.emplace(std::move(validationSession));
    impl->factory_ = std::move(factoryResult).Unwrap();
    impl->adapter_ = std::move(adapterResult).Unwrap();
    auto frameSlotCountResult = ResolveFrameSlotCount(config.maxFramesInFlight);
    if (frameSlotCountResult.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(frameSlotCountResult).TakeError());
    }
    const std::uint32_t framesInFlight = frameSlotCountResult.Unwrap();
    impl->enableDebugLabels_ = config.enableDebugLabels;
    impl->featureProfile_ = MakeFeatureProfile();

    HRESULT result = D3D12CreateDevice(impl->adapter_.Get(), D3D_FEATURE_LEVEL_11_0,
                                       IID_PPV_ARGS(impl->device_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<DeviceCreateResult>::Err(MakeError("D3D12CreateDevice", result));
    }

    DUCT_TRY(impl->validationDiagnostics_->AttachDevice(*impl->device_.Get()));
    SetObjectName(*impl->device_.Get(), "Duct D3D12 device", config.enableDebugLabels);

    auto allocatorInitResult = impl->gpuAllocator_.Init(GpuAllocatorInitInfo{
        .adapter = impl->adapter_.Get(),
        .device = impl->device_.Get(),
        .enableDebugLabels = config.enableDebugLabels,
        .enableGpuVirtualAddress = true,
    });
    if (allocatorInitResult.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(allocatorInitResult).TakeError());
    }
    impl->capabilities_ = QueryBackendCapabilities(*impl->device_.Get(), impl->gpuAllocator_);
    DUCT_TRY(ValidateRequiredDeviceCapabilities(impl->capabilities_));
    impl->featureProfile_ = MakeFeatureProfile(impl->capabilities_);
    auto descriptorBudget = ToD3D12DescriptorStorageBudget(config.descriptorHeapBudget);
    auto& profile = impl->featureProfile_;
    if (config.indexedTable) {
        const auto& reservation = *config.indexedTable;
        const auto samplerCount = descriptorBudget.samplerDescriptors +
                                  std::uint64_t{reservation.samplers} * framesInFlight;
        const auto viewCount = descriptorBudget.viewDescriptors +
                               (std::uint64_t{1} + reservation.sampledTextures) * framesInFlight;
        const std::array requirements{
            IndexedTableLimit{"resourceBindingTier", 3, impl->capabilities_.resourceBindingTier},
            IndexedTableLimit{"rootSignatureMinorVersion", 1,
                              impl->capabilities_.rootSignatureVersionMinor},
            IndexedTableLimit{"shaderModel", static_cast<std::uint64_t>(D3D_SHADER_MODEL_6_0),
                              static_cast<std::uint64_t>(impl->capabilities_.shaderModel)},
            IndexedTableLimit{"maxBoundDescriptorSets", 4, profile.maxBindGroups},
            IndexedTableLimit{"maxStorageBufferRange", reservation.storageBufferBytes,
                              profile.limits.maxStorageBufferRange},
            IndexedTableLimit{"shaderVisibleViewDescriptors", viewCount,
                              D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_2},
            IndexedTableLimit{"shaderVisibleSamplerDescriptors", samplerCount,
                              D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE}};
        const auto missing = std::ranges::find_if(
            requirements, [](const auto& limit) { return limit.required > limit.available; });
        if (missing != requirements.end()) {
            profile.indexedTableFailure = *missing;
        } else {
            descriptorBudget.indexedTable = reservation;
            descriptorBudget.indexedVersions = framesInFlight;
            profile.supportsIndexedMaterialTable = true;
            profile.supportsSeparateTextureSampler = true;
            profile.limits.indexedTableVersions = framesInFlight;
            profile.limits.maxIndexedFragmentSampledTextures = reservation.sampledTextures;
            profile.limits.maxIndexedFragmentSamplers = reservation.samplers;
            profile.limits.maxIndexedFragmentReadOnlyBuffers = 1;
        }
    } else {
        profile.indexedTableFailure = {"indexedTableReservation", 1, 0};
    }
    DUCT_TRY_ASSIGN(impl->descriptorStorage_,
                    DescriptorStorage::Create(*impl->device_.Get(), descriptorBudget));

    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    result = impl->device_->CreateCommandQueue(&queueDesc,
                                               IID_PPV_ARGS(impl->commandQueue_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<DeviceCreateResult>::Err(MakeError(impl->deviceLostTracker_,
                                                         "ID3D12Device::CreateCommandQueue", result,
                                                         impl->device_.Get()));
    }
    SetObjectName(*impl->commandQueue_.Get(), "Duct D3D12 graphics queue",
                  config.enableDebugLabels);
    UINT64 timestampFrequency = 0;
    result = impl->commandQueue_->GetTimestampFrequency(&timestampFrequency);
    if (FAILED(result)) {
        return Result<DeviceCreateResult>::Err(MakeError(
            impl->deviceLostTracker_, "GetTimestampFrequency", result, impl->device_.Get()));
    }
    impl->featureProfile_.limits.timestampQueries = timestampFrequency != 0;
    impl->featureProfile_.limits.timestampValidBits = timestampFrequency != 0 ? 64U : 0U;
    impl->featureProfile_.limits.timestampPeriodNs =
        timestampFrequency != 0 ? 1.0e9 / static_cast<double>(timestampFrequency) : 0.0;

    auto frameExecutorInit = impl->frameExecutor_.Init(FrameExecutorInitInfo{
        .device = *impl->device_.Get(),
        .commandQueue = *impl->commandQueue_.Get(),
        .deviceLostTracker = impl->deviceLostTracker_,
        .framesInFlight = framesInFlight,
        .enableDebugLabels = config.enableDebugLabels,
        .forceSingleQueue = config.forceSingleQueue || adapter.type == AdapterType::Software,
    });
    if (frameExecutorInit.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(frameExecutorInit).TakeError());
    }
    impl->featureProfile_.supportsDedicatedCopyQueue =
        impl->frameExecutor_.GetQueueTopology().Resolve(GpuQueueClass::Copy) == GpuQueueClass::Copy;
    D3D12_FEATURE_DATA_D3D12_OPTIONS3 options3{};
    const bool copyTiming = !config.disableCopyQueueTimestamps &&
                            SUCCEEDED(impl->device_->CheckFeatureSupport(
                                D3D12_FEATURE_D3D12_OPTIONS3, &options3, sizeof(options3))) &&
                            options3.CopyQueueTimestampQueriesSupported;
    for (std::size_t index = 0; index < kGpuQueueCount; ++index) {
        const auto queue = static_cast<GpuQueueClass>(index);
        auto* native = impl->frameExecutor_.GetActualQueue(queue);
        if (!native || (queue == GpuQueueClass::Copy && !copyTiming))
            continue;
        UINT64 frequency = timestampFrequency;
        if (queue != GpuQueueClass::Graphics && FAILED(native->GetTimestampFrequency(&frequency)))
            continue;
        if (frequency != 0)
            impl->timestampCaps_[index] = {
                .supported = true,
                .validBits = 64,
                .periodNs = 1.0e9 / static_cast<double>(frequency),
                .calibrationAvailable = true,
            };
    }
    // Device10 and the FrameExecutor's CommandList7 include the Device5/List4 contracts.
    if (impl->capabilities_.inlineRayQuery) {
        impl->featureProfile_.supportsInlineRayQuery = true;
        impl->featureProfile_.supportsBufferDeviceAddress = true;
        auto& limits = impl->featureProfile_.limits;
        limits.minAccelerationStructureScratchOffsetAlignment =
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT;
        limits.maxAccelerationStructurePrimitiveCount =
            D3D12_RAYTRACING_MAX_PRIMITIVES_PER_BOTTOM_LEVEL_ACCELERATION_STRUCTURE;
        limits.maxAccelerationStructureGeometryCount =
            D3D12_RAYTRACING_MAX_GEOMETRIES_PER_BOTTOM_LEVEL_ACCELERATION_STRUCTURE;
        limits.maxAccelerationStructureInstanceCount =
            D3D12_RAYTRACING_MAX_INSTANCES_PER_TOP_LEVEL_ACCELERATION_STRUCTURE;
    }
    auto presentationOwner = PresentationOwner::Create(PresentationOwnerCreateInfo{
        .factory = *impl->factory_.Get(),
        .device = *impl->device_.Get(),
        .commandQueue = *impl->commandQueue_.Get(),
        .deviceLostTracker = impl->deviceLostTracker_,
        .bufferCount = ResolvePresentationBufferCount(framesInFlight),
        .enableDebugLabels = config.enableDebugLabels,
    });
    if (presentationOwner.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(presentationOwner).TakeError());
    }
    impl->presentationOwner_ = std::move(presentationOwner).Unwrap();

    auto primaryTarget = impl->presentationOwner_->CreatePrimaryTarget(
        window, PresentationTargetDesc{
                    .preferredPresentMode = config.preferredPresentMode,
                    .pacingRole = PresentationPacingRole::PrimaryFramePacer,
                    .transferSource = config.requireSwapchainTransferSrc,
                    .debugName = "primary",
                });
    if (primaryTarget.IsErr()) {
        return Result<DeviceCreateResult>::Err(std::move(primaryTarget).TakeError());
    }

    DUCT_LOG_INFO(log::Category{"D3D12"}, "Device initialized successfully");
    auto device = std::make_unique<Device>();
    impl->queueDeviceGeneration_ = device->QueueDeviceGeneration();
    device->impl_ = std::move(impl);
    return Result<DeviceCreateResult>::Ok(
        DeviceCreateResult(std::move(device), primaryTarget.Unwrap()));
}

Backend Device::GetBackend() const noexcept {
    return Backend::D3D12;
}

auto Device::GetFeatureProfile() const noexcept -> const FeatureProfile& {
    if (!impl_) {
        Fatal("d3d12::Device", "Device::GetFeatureProfile called before initialization");
    }
    return impl_->featureProfile_;
}

auto Device::GetValidationDiagnostics() const noexcept -> ValidationDiagnosticsHandle {
    return impl_ != nullptr && impl_->validationDiagnostics_.has_value()
               ? impl_->validationDiagnostics_->GetHandle()
               : ValidationDiagnosticsHandle{};
}

bool Device::IsDeviceLost() const noexcept {
    return impl_ != nullptr && impl_->deviceLostTracker_.IsDeviceLost();
}

auto Device::RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
    -> Result<DeviceLostObserverId> {
    if (!impl_) {
        return Result<DeviceLostObserverId>::Err(ErrorCode::NotInitialized,
                                                 "D3D12 device is not initialized",
                                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->deviceLostTracker_.Register(std::move(callback));
}

void Device::UnregisterDeviceLostObserver(DeviceLostObserverId id) noexcept {
    if (impl_) {
        impl_->deviceLostTracker_.Unregister(id);
    }
}

auto Device::GetPreferredDepthFormat() const noexcept -> Format {
    return Format::D32_SFloat;
}

auto device_detail::QueryNativeTextureFormatSupport(ID3D12Device& device, Format format,
                                                    TextureDimension dimension)
    -> Result<TextureFormatSupport> {
    D3D12_FEATURE_DATA_FORMAT_SUPPORT support{};
    support.Format = ToD3D12ShaderResourceFormat(format);
    if (support.Format == DXGI_FORMAT_UNKNOWN)
        return Result<TextureFormatSupport>::Ok({});
    const auto result =
        device.CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support));
    if (FAILED(result)) {
        return Result<TextureFormatSupport>::Err(
            MakeError("CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT)", result)
                .WithContext(FormatName(format)));
    }
    const auto flags = support.Support1;
    const bool volume = dimension == TextureDimension::Texture3D;
    const bool texture =
        (flags & (volume ? D3D12_FORMAT_SUPPORT1_TEXTURE3D : D3D12_FORMAT_SUPPORT1_TEXTURE2D)) != 0;
    if (volume && !texture)
        return Result<TextureFormatSupport>::Err(
            ErrorCode::InvalidData,
            std::string("D3D12 format does not support Texture3D: ") + FormatName(format),
            ErrorSubsystem::Rendering);
    const bool integer = format == Format::R8_UInt || format == Format::R32_UInt;
    const bool sampled = texture && (flags & (integer ? D3D12_FORMAT_SUPPORT1_SHADER_LOAD
                                                      : D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE)) != 0;
    const bool storageWrite = texture &&
                              (flags & D3D12_FORMAT_SUPPORT1_TYPED_UNORDERED_ACCESS_VIEW) != 0 &&
                              (support.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE) != 0;
    return Result<TextureFormatSupport>::Ok({
        .sampled = sampled,
        .linearFilter = sampled && !integer,
        .cube = sampled && (flags & D3D12_FORMAT_SUPPORT1_TEXTURECUBE) != 0,
        .storageWrite = storageWrite,
        .storageReadWrite =
            storageWrite && (support.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD) != 0,
    });
}

auto device_detail::ValidateTexture3DSupport(ID3D12Device& device, const TextureDesc& desc,
                                             const DeviceLimits& limits) -> Result<void> {
    DUCT_TRY(ValidateTexture3DExtent(desc, limits.maxTexture3DDimension));
    DUCT_TRY_ASSIGN(auto support,
                    QueryNativeTextureFormatSupport(device, desc.format, desc.dimension));
    return ValidateTextureFormatSupport(desc, support);
}

auto Device::QueryTextureFormatSupport(Format format) const noexcept -> TextureFormatSupport {
    if (!impl_)
        return {};
    auto result = device_detail::QueryNativeTextureFormatSupport(*impl_->device_.Get(), format);
    return result.IsOk() ? result.Unwrap() : TextureFormatSupport{};
}

auto Device::IsDepthFormatSupported(Format format) const noexcept -> bool {
    return format == Format::D32_SFloat || format == Format::D16_UNorm;
}

auto Device::CaptureResourceLeakReport() const -> ResourceLeakReport {
    ResourceLeakReport report;
    if (!impl_) {
        return report;
    }

    impl_->registries_.buffers.ForEachRecord([&](std::uint32_t index, const BufferRecord& record) {
        if (record.state != RegistryRecordState::Live || record.backingBlock.IsValid()) {
            return;
        }
        report.committedResources.push_back(LiveResourceRecord{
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
        [&](std::uint32_t index, const TextureRecord& record) {
            if (record.state != RegistryRecordState::Live || record.backingBlock.IsValid()) {
                return;
            }
            report.committedResources.push_back(LiveResourceRecord{
                .owner = "RHI/D3D12",
                .handleKind = "Texture",
                .debugName = record.debugName,
                .bytes = record.allocation.GetSize(),
                .handleIndex = index,
                .handleGeneration = record.generation,
                .lateDestroy = false,
            });
        });
    impl_->registries_.accelerationStructures.ForEachRecord(
        [&](std::uint32_t index, const AccelerationStructureRecord& record) {
            if (record.state != RegistryRecordState::Live &&
                record.state != RegistryRecordState::Retired)
                return;
            report.committedResources.push_back({
                .owner = "RHI/D3D12",
                .handleKind = "AccelerationStructure",
                .debugName = record.debugName,
                .bytes = record.info.sizeBytes,
                .handleIndex = index,
                .handleGeneration = record.generation,
                .lateDestroy = record.state == RegistryRecordState::Retired,
            });
        });
    impl_->registries_.backingBlocks.ForEachRecord(
        [&](std::uint32_t index, const BackingBlockRecord& record) {
            if (record.state != RegistryRecordState::Live) {
                return;
            }
            report.backingResources.push_back(LiveResourceRecord{
                .owner = "RHI/D3D12",
                .handleKind = "BackingBlock",
                .debugName = record.debugName,
                .bytes = record.desc.size,
                .handleIndex = index,
                .handleGeneration = record.generation,
                .lateDestroy = record.releaseRequested,
                .nativeBackingIdentity = record.allocation.NativeHeapIdentity(),
                .nativeBackingCapacityBytes = record.allocation.NativeBackingCapacity(),
            });
        });
    return report;
}

auto Device::CaptureDescriptorHeapDiagnostics() const -> DescriptorHeapDiagnostics {
    DescriptorHeapDiagnostics diagnostics;
    if (!impl_) {
        diagnostics.diagnostic = "D3D12 descriptor heap diagnostics require an initialized device";
        return diagnostics;
    }
    return impl_->descriptorStorage_.CaptureDescriptorHeapDiagnostics();
}

auto Device::CaptureMemoryBudget() const -> GpuMemoryBudgetSnapshot {
    if (!impl_) {
        return MakeUnsupportedMemoryBudgetSnapshot(
            "D3D12", "D3D12 memory budget sampling requires an initialized device");
    }
    return BuildMemoryBudgetSnapshot(impl_->gpuAllocator_.SampleBudget());
}

void Device::WaitIdle() noexcept {
    if (!impl_) {
        return;
    }
    auto waitResult = impl_->WaitForGpu();
    if (waitResult.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, waitResult.GetError());
    }
}

auto Device::WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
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

auto Device::GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->frameExecutor_.GetLastSubmittedGpuProgress() : GpuProgressValue{};
}

void Device::RetainFrameBatch(std::uint32_t slot, QueuePoint point) noexcept {
    impl_->frameExecutor_.RetainFrameBatch(slot, point);
}

auto Device::GetQueueTopology() const noexcept -> QueueTopology {
    return impl_ ? impl_->frameExecutor_.GetQueueTopology() : QueueTopology{};
}

auto Device::GetLastSubmittedFrontier() const noexcept -> GpuFrontier {
    return impl_ ? impl_->frameExecutor_.GetLastSubmittedFrontier(QueueDeviceGeneration())
                 : GpuFrontier{};
}

auto Device::GetCompletedFrontier() const noexcept -> GpuFrontier {
    return impl_ ? impl_->frameExecutor_.GetCompletedFrontier(QueueDeviceGeneration())
                 : GpuFrontier{};
}

auto Device::PollCompletedFrontier() -> Result<GpuFrontier> {
    if (!impl_)
        return Result<GpuFrontier>::Err(ErrorCode::NotInitialized, "D3D12 device not initialized",
                                        ErrorSubsystem::Rendering);
    return impl_->frameExecutor_.PollCompletedFrontier(QueueDeviceGeneration());
}

auto Device::Impl::HasUnsubmittedQueueCommands() const noexcept -> bool {
    for (const auto& channel : queueRecordings_) {
        if (std::ranges::any_of(channel, [](const auto& recording) {
                return recording.list && recording.submission.value == 0;
            }))
            return true;
    }
    return false;
}

auto Device::Impl::HasRecordedBindGroupReference(BindGroupHandle group) const noexcept -> bool {
    const auto uses = [group](const CommandList& list) {
        const auto used = list.UsedBindGroups();
        return std::ranges::find(used, group) != used.end();
    };
    if (currentCommandList_ && uses(*currentCommandList_))
        return true;
    for (const auto& channel : queueRecordings_) {
        if (std::ranges::any_of(channel, [&](const auto& entry) {
                return entry.list && entry.submission.value == 0 && uses(*entry.list);
            }))
            return true;
    }
    return false;
}

auto Device::AcquireQueueCommandList(GpuQueueClass channel) -> Result<rhi::CommandList*> {
    using R = Result<rhi::CommandList*>;
    const auto ch = QueueIndex(channel);
    if (!impl_ || ch >= kGpuQueueCount || GetQueueTopology().Resolve(channel) != channel)
        return R::Err(ErrorCode::InvalidState, "Acquire requires an actual D3D12 work queue",
                      ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(const auto done, PollCompletedFrontier());
    auto& pool = impl_->queueRecordings_[ch];
    auto found = std::ranges::find_if(pool, [&](const auto& recording) {
        return !recording.list || (recording.submission.value != 0 &&
                                   Completed(done, FrontierAt(recording.submission)));
    });
    if (found == pool.end()) {
        DUCT_TRY_ASSIGN(auto native, impl_->frameExecutor_.CreateQueueRecording(channel));
        pool.push_back({.native = std::move(native)});
        found = std::prev(pool.end());
    } else {
        found->list.reset();
        if (!found->native.allocator) {
            DUCT_TRY_ASSIGN(found->native, impl_->frameExecutor_.CreateQueueRecording(channel));
            found->submission = {};
            found->list = std::make_unique<Impl::CommandList>(
                *impl_, *found->native.commandList.Get(), found->uses, 0, false);
            return R::Ok(found->list.get());
        }
        HRESULT hr = found->native.allocator->Reset();
        if (SUCCEEDED(hr))
            hr = found->native.commandList->Reset(found->native.allocator.Get(), nullptr);
        if (FAILED(hr))
            return R::Err(MakeError(impl_->deviceLostTracker_, "Resetting a D3D12 work queue list",
                                    hr, impl_->device_.Get()));
    }
    found->submission = {};
    found->list = std::make_unique<Impl::CommandList>(*impl_, *found->native.commandList.Get(),
                                                      found->uses, 0, false);
    return R::Ok(found->list.get());
}

auto Device::DiscardQueueCommandList(rhi::CommandList& list) -> Result<void> {
    if (impl_) {
        for (auto& pool : impl_->queueRecordings_) {
            for (auto& recording : pool) {
                if (recording.list.get() != &list || recording.submission.value != 0)
                    continue;
                if (recording.list->NativeCloseFailed()) {
                    recording = {};
                    return Result<void>::Ok();
                }
                if (!recording.list->IsExecutable()) {
                    const auto hr = recording.native.commandList->Close();
                    if (FAILED(hr)) {
                        auto error =
                            MakeError(impl_->deviceLostTracker_, "Close discarded D3D12 list", hr,
                                      impl_->device_.Get());
                        recording = {};
                        return Result<void>::Err(std::move(error));
                    }
                }
                recording.list.reset();
                impl_->ReleaseRetired();
                return Result<void>::Ok();
            }
        }
    }
    return Result<void>::Err(ErrorCode::InvalidState, "List is not an unsubmitted D3D12 recording",
                             ErrorSubsystem::Rendering);
}

auto Device::SubmitQueueBatch(GpuQueueClass channel, std::span<rhi::CommandList* const> lists,
                              std::span<const QueuePoint> waits)
    -> Result<SubmitQueueBatchOutcome> {
    using R = Result<SubmitQueueBatchOutcome>;
    const auto ch = QueueIndex(channel);
    if (!impl_ || ch >= kGpuQueueCount || GetQueueTopology().Resolve(channel) != channel ||
        lists.empty())
        return R::Err(ErrorCode::InvalidState,
                      "Submit requires a non-empty actual D3D12 queue batch",
                      ErrorSubsystem::Rendering);
    auto& pool = impl_->queueRecordings_[ch];
    std::vector<Impl::QueueRecording*> recordings;
    std::vector<ID3D12CommandList*> native;
    for (const auto* list : lists) {
        const auto it = std::ranges::find_if(
            pool, [list](const auto& record) { return record.list && record.list.get() == list; });
        if (it == pool.end() || it->submission.value != 0 || !it->list->IsExecutable() ||
            std::ranges::find(recordings, &*it) != recordings.end())
            return R::Err(ErrorCode::InvalidState, "Batch contains an invalid D3D12 command list",
                          ErrorSubsystem::Rendering);
        DUCT_TRY(it->list->ValidateTimestampSubmission());
        for (const auto* prior : recordings)
            if (TimestampRangesOverlap(prior->list->TimestampRanges(), it->list->TimestampRanges()))
                return R::Err(ErrorCode::InvalidState, "Batch reuses a timestamp query range",
                              ErrorSubsystem::Rendering);
        recordings.push_back(&*it);
        native.push_back(it->native.commandList.Get());
    }
    Impl::CommandList::BatchResourceStates priorStates;
    for (std::size_t i = 0; i < recordings.size(); ++i) {
        const auto& list = *recordings[i]->list;
        DUCT_TRY(list.ValidateBatchEntryStates(priorStates));
        if (i + 1 < recordings.size())
            list.AccumulateBatchExitStates(priorStates);
    }
    DUCT_TRY_ASSIGN(auto outcome, impl_->frameExecutor_.SubmitQueueBatch(channel, native, waits,
                                                                         QueueDeviceGeneration()));
    if (const auto* point = std::get_if<QueuePoint>(&outcome)) {
        for (auto* record : recordings) {
            record->submission = *point;
            record->list->MarkSubmitted();
            record->list->CommitTimestampSubmission(*point);
        }
        for (const auto* record : recordings) {
            auto tracked = impl_->TrackCommandListUses(*record->list, FrontierAt(*point));
            if (tracked.IsErr())
                return R::Ok(UntrackableSubmission(MakeUntrackableSubmissionError(
                    impl_->deviceLostTracker_, "D3D12 work queue resource tracking failed",
                    std::move(tracked).TakeError(),
                    [this]() { return impl_->frameExecutor_.WaitForGpu(); })));
        }
    }
    return R::Ok(std::move(outcome));
}

auto Device::GetCompletedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->frameExecutor_.GetCompletedGpuProgress() : GpuProgressValue{};
}

auto Device::IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool {
    return impl_ ? impl_->frameExecutor_.IsGpuProgressRetired(value) : value.value == 0;
}

auto Device::IssueCompletedRetirementToken(GpuQueueClass, const char* debugName)
    -> Result<GpuRetirementToken> {
    if (!impl_) {
        return Result<GpuRetirementToken>::Err(ErrorCode::NotInitialized,
                                               "D3D12 IssueCompletedRetirementToken requires an "
                                               "initialized device",
                                               duct::ErrorSubsystem::Rendering);
    }
    if (impl_->HasUnsubmittedQueueCommands())
        return Result<GpuRetirementToken>::Err(
            ErrorCode::InvalidState, "Cannot issue a completed token with open queue lists",
            ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(const auto done, PollCompletedFrontier());
    if (!Completed(done, GetLastSubmittedFrontier()))
        return Result<GpuRetirementToken>::Err(
            ErrorCode::InvalidState, "Cannot issue a completed token with submitted work in flight",
            ErrorSubsystem::Rendering);
    auto token =
        impl_->frameExecutor_.IssueCompletedRetirementToken(QueueDeviceGeneration(), debugName);
    if (token.IsOk()) {
        impl_->ReleaseRetired();
    }
    return token;
}

auto Device::GetFrameResourceContext() const -> Result<FrameResourceContext> {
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

auto Device::BeginCommandList() -> Result<CommandList*> {
    if (!impl_ || !impl_->device_) {
        return Result<CommandList*>::Err(ErrorCode::NotInitialized,
                                         "D3D12 BeginCommandList requires an initialized device",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<CommandList*>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("BeginCommandList"),
                                         duct::ErrorSubsystem::Rendering);
    }
    if (!impl_->IsFrameInProgress() || impl_->presentationOwner_ == nullptr ||
        !impl_->presentationOwner_->HasActiveBatch()) {
        return Result<CommandList*>::Err(
            ErrorCode::InvalidState, "D3D12 BeginCommandList requires an active presentation batch",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->currentCommandList_ != nullptr) {
        return Result<CommandList*>::Err(
            ErrorCode::InvalidState,
            "D3D12 BeginCommandList called while the current frame command list is active",
            duct::ErrorSubsystem::Rendering);
    }
    auto nativeCommandList = impl_->frameExecutor_.ResetCurrentCommandList();
    if (nativeCommandList.IsErr()) {
        return Result<CommandList*>::Err(std::move(nativeCommandList).TakeError());
    }

    impl_->currentCommandList_ = std::make_unique<Device::Impl::CommandList>(
        *impl_, *nativeCommandList.Unwrap(), impl_->presentationUses_, impl_->FrameSerial());
    return Result<CommandList*>::Ok(impl_->currentCommandList_.get());
}

} // namespace duct::rhi::d3d12
