#include "d3d12_device_resource_util_internal.h"
#include "engine/rendering/d3d12/d3d12_device_internal.h"
#include "engine/rendering/d3d12/d3d12_resource_state.h"
#include "engine/rendering/d3d12/execution/d3d12_device_util.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace duct::rhi::d3d12 {

using namespace device_detail;

void Device::Impl::ReleaseBufferResources(BufferRecord& record) noexcept {
    if (record.hostWriteMapping != nullptr) {
        record.resource->Unmap(0, nullptr);
        record.hostWriteMapping = nullptr;
    }
    record.resource.Reset();
    if (record.allocation.IsValid()) {
        gpuAllocator_.Release(record.allocation);
    }
    if (record.backingBlock.IsValid()) {
        const BackingBlockHandle backingHandle = record.backingBlock;
        auto backing = registries_.backingBlocks.Lookup(backingHandle, "ReleaseBuffer backing");
        if (backing.IsOk()) {
            BackingBlockRecord& backingRecord = backing.Unwrap().get();
            auto release = ReleasePlacedBackingReference(backingRecord, "ReleaseBuffer backing");
            if (release.IsErr()) {
                DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, release.GetError());
                DUCT_ASSERT(false, "D3D12 placed resource backing live count invariant violated");
            } else {
                FinalizeBackingBlockRelease(backingHandle, backingRecord);
            }
        } else {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, backing.GetError());
            DUCT_ASSERT(false, "D3D12 placed resource backing lookup invariant violated");
        }
        record.backingBlock.Reset();
    }
}

void Device::Impl::ReleaseTextureResources(TextureRecord& record) noexcept {
    record.rtvHeap.Reset();
    record.dsvHeap.Reset();
    record.hasRtv = false;
    record.hasDsv = false;
    record.resource.Reset();
    if (record.allocation.IsValid()) {
        gpuAllocator_.Release(record.allocation);
    }
    if (record.backingBlock.IsValid()) {
        const BackingBlockHandle backingHandle = record.backingBlock;
        auto backing = registries_.backingBlocks.Lookup(backingHandle, "ReleaseTexture backing");
        if (backing.IsOk()) {
            BackingBlockRecord& backingRecord = backing.Unwrap().get();
            auto release = ReleasePlacedBackingReference(backingRecord, "ReleaseTexture backing");
            if (release.IsErr()) {
                DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, release.GetError());
                DUCT_ASSERT(false, "D3D12 placed resource backing live count invariant violated");
            } else {
                FinalizeBackingBlockRelease(backingHandle, backingRecord);
            }
        } else {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, backing.GetError());
            DUCT_ASSERT(false, "D3D12 placed resource backing lookup invariant violated");
        }
        record.backingBlock.Reset();
    }
}

void Device::Impl::FinalizeBackingBlockRelease(BackingBlockHandle handle,
                                               BackingBlockRecord& record) noexcept {
    if (!record.releaseRequested || record.livePlacedResourceCount != 0) {
        return;
    }
    gpuAllocator_.Release(record.allocation);
    registries_.backingBlocks.Destroy(handle);
}

void Device::Impl::ReleaseRetiredResources() noexcept {
    const auto polled = frameExecutor_.PollCompletedFrontier(queueDeviceGeneration_);
    if (polled.IsErr())
        return;
    const auto completed = polled.Unwrap();
    registries_.buffers.ForEachRecord([this, completed](std::uint32_t, BufferRecord& record) {
        if (record.state == RegistryRecordState::Retired &&
            Completed(completed, record.retireFrontier)) {
            ReleaseBufferResources(record);
        }
    });
    registries_.textures.ForEachRecord([this, completed](std::uint32_t, TextureRecord& record) {
        if (record.state == RegistryRecordState::Retired &&
            Completed(completed, record.retireFrontier)) {
            ReleaseTextureResources(record);
        }
    });
    registries_.pipelineLayouts.ForEachRecord(
        [completed](std::uint32_t, PipelineLayoutRecord& record) {
            if (record.state == RegistryRecordState::Retired &&
                Completed(completed, record.retireFrontier)) {
                record.bindGroupLayouts.clear();
                record.pushConstantRanges.clear();
                record.rootSignature = RootSignature{};
                record.rootSignaturePlan = RootSignaturePlan{};
            }
        });
    registries_.graphicsPipelines.ForEachRecord(
        [completed](std::uint32_t, GraphicsPipelineRecord& record) {
            if (record.state == RegistryRecordState::Retired &&
                Completed(completed, record.retireFrontier)) {
                record.pipeline = GraphicsPipeline{};
                record.vertexShader.Reset();
                record.fragmentShader.Reset();
                record.pipelineLayout.Reset();
            }
        });
    registries_.accelerationStructures.ForEachRecord(
        [this, completed](std::uint32_t, AccelerationStructureRecord& record) {
            if (record.state == RegistryRecordState::Retired &&
                Completed(completed, record.retireFrontier))
                gpuAllocator_.Release(record.storage);
        });
    registries_.accelerationStructures.ReleaseRetired(completed);
    registries_.buffers.ReleaseRetired(completed);
    registries_.textures.ReleaseRetired(completed);
    registries_.pipelineLayouts.ReleaseRetired(completed);
    registries_.graphicsPipelines.ReleaseRetired(completed);
    registries_.computePipelines.ForEachRecord(
        [completed](std::uint32_t, ComputePipelineRecord& record) {
            if (record.state == RegistryRecordState::Retired &&
                Completed(completed, record.retireFrontier)) {
                record.pipeline.Reset();
                record.pipelineLayout.Reset();
            }
        });
    registries_.computePipelines.ReleaseRetired(completed);
}

[[nodiscard]] auto Device::Impl::CreateTextureAttachmentViews(TextureRecord& record)
    -> Result<void> {
    if (HasAnyFlag(record.info.usage, TextureUsage::ColorAttachment)) {
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heapDesc.NumDescriptors = 1;
        HRESULT result =
            device_->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(record.rtvHeap.GetAddressOf()));
        if (FAILED(result)) {
            return Result<void>::Err(MakeError(deviceLostTracker_,
                                               "ID3D12Device::CreateDescriptorHeap(RTV)", result,
                                               device_.Get()));
        }
        record.rtv = record.rtvHeap->GetCPUDescriptorHandleForHeapStart();
        device_->CreateRenderTargetView(record.resource.Get(), nullptr, record.rtv);
        record.hasRtv = true;
    }

    if (HasAnyFlag(record.info.usage, TextureUsage::DepthStencilAttachment)) {
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        heapDesc.NumDescriptors = 2;
        HRESULT result =
            device_->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(record.dsvHeap.GetAddressOf()));
        if (FAILED(result)) {
            return Result<void>::Err(MakeError(deviceLostTracker_,
                                               "ID3D12Device::CreateDescriptorHeap(DSV)", result,
                                               device_.Get()));
        }
        record.dsv = record.dsvHeap->GetCPUDescriptorHandleForHeapStart();
        record.readOnlyDsv = record.dsv;
        record.readOnlyDsv.ptr +=
            device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

        D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = ToDxgiFormat(record.info.format);
        dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        dsv.Flags = D3D12_DSV_FLAG_NONE;
        dsv.Texture2D.MipSlice = 0;
        device_->CreateDepthStencilView(record.resource.Get(), &dsv, record.dsv);

        D3D12_DEPTH_STENCIL_VIEW_DESC readOnlyDsv = dsv;
        readOnlyDsv.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH;
        device_->CreateDepthStencilView(record.resource.Get(), &readOnlyDsv, record.readOnlyDsv);
        record.hasDsv = true;
    }

    return Result<void>::Ok();
}

auto Device::CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized,
                                         "D3D12 CreateBuffer requires an initialized device",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (HasAnyFlag(desc.usage, BufferUsage::AccelerationStructureBuildInput |
                                   BufferUsage::AccelerationStructureScratch) &&
        !GetFeatureProfile().supportsInlineRayQuery) {
        return Result<BufferHandle>::Err(ErrorCode::InvalidData,
                                         "D3D12 inline ray query is unavailable",
                                         ErrorSubsystem::Rendering);
    }
    return impl_->CreateBuffer(desc);
}

auto Device::Impl::CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> {
    if (deviceLostTracker_.IsDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost, DeviceLostMessage("CreateBuffer"),
                                         duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(Validate(desc));

    auto createInfo = MakeBufferAllocationCreateInfo(desc);
    if (createInfo.IsErr()) {
        return Result<BufferHandle>::Err(std::move(createInfo).TakeError());
    }
    auto resourceDesc = MakeBufferResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<BufferHandle>::Err(std::move(resourceDesc).TakeError());
    }

    const D3D12_RESOURCE_STATES nativeInitialState = InitialBufferState(desc);
    auto resource = gpuAllocator_.CreateCommittedResource(
        createInfo.Unwrap(), resourceDesc.Unwrap(), nativeInitialState, nullptr);
    if (resource.IsErr()) {
        return Result<BufferHandle>::Err(std::move(resource).TakeError());
    }
    GpuResourceAllocation allocation = std::move(resource).Unwrap();

    const BufferHandle handle = registries_.buffers.Allocate(desc.debugName);
    auto recordResult = registries_.buffers.Lookup(handle, "CreateBuffer");
    if (recordResult.IsErr()) {
        gpuAllocator_.Release(allocation);
        registries_.buffers.Destroy(handle);
        return Result<BufferHandle>::Err(std::move(recordResult).TakeError());
    }
    BufferRecord& record = recordResult.Unwrap().get();
    if (desc.persistentHostWrite) {
        const D3D12_RANGE noCpuReads{0, 0};
        void* mapping = nullptr;
        const HRESULT result = allocation.resource->Map(0, &noCpuReads, &mapping);
        if (FAILED(result)) {
            gpuAllocator_.Release(allocation);
            registries_.buffers.Destroy(handle);
            return Result<BufferHandle>::Err(MakeError(
                deviceLostTracker_, "ID3D12Resource::Map(CreateBuffer)", result, device_.Get()));
        }
        record.hostWriteMapping = static_cast<std::byte*>(mapping);
    }
    record.resource = std::move(allocation.resource);
    record.allocation = std::move(allocation.allocation);
    record.desc = desc;
    record.info = MakeBufferInfo(desc);
    record.debugName = DebugName(desc.debugName);
    record.currentState =
        desc.memoryUsage == MemoryUsage::GpuToCpu ? ResourceState::CopyDst : ResourceState::Common;
    record.nativeState = nativeInitialState;
    return Result<BufferHandle>::Ok(handle);
}

auto Device::IsBufferReleased(BufferHandle handle) const noexcept -> bool {
    return impl_ && impl_->registries_.buffers.WasReleased(handle);
}

void Device::DestroyBuffer(BufferHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->IsFrameInProgress() || impl_->HasUnsubmittedQueueCommands()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "DestroyBuffer rejected while D3D12 work is being recorded");
        return;
    }
    impl_->DestroyBuffer(handle);
}

void Device::Impl::DestroyBuffer(BufferHandle handle) noexcept {
    auto recordResult = registries_.buffers.Lookup(handle, "DestroyBuffer");
    if (recordResult.IsErr()) {
        return;
    }
    BufferRecord& record = recordResult.Unwrap().get();
    if (!record.lastUseFrontier.IsEmpty()) {
        auto retire = registries_.buffers.Retire(handle, record.lastUseFrontier, "DestroyBuffer");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        ReleaseRetired();
        return;
    }
    ReleaseBufferResources(record);
    registries_.buffers.Destroy(handle);
}

namespace {
[[nodiscard]] bool IsMixedDefaultDomain(GpuMemoryDomain domain) noexcept {
    return domain == GpuMemoryDomain::DeviceLocal || domain == GpuMemoryDomain::TransientFrame;
}

[[nodiscard]] auto ValidatePlacedHeap(const BackingBlockDesc& backing,
                                      const PlacedResourceRequirements& member) -> Result<void> {
    if ((backing.heapClass == PlacedHeapClass::Mixed && IsMixedDefaultDomain(member.domain)) ||
        (backing.heapClass == member.heapClass &&
         backing.memoryTypeBits == member.memoryCompatibilityMask))
        return Result<void>::Ok();
    return Result<void>::Err(ErrorCode::InvalidData,
                             "D3D12 placed resource is incompatible with the backing heap class",
                             ErrorSubsystem::Rendering);
}
} // namespace

auto Device::GetPlacedBufferRequirements(const BufferDesc& desc, GpuMemoryDomain domain) const
    -> Result<PlacedResourceRequirements> {
    if (!impl_ || !impl_->device_) {
        return Result<PlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized,
            "D3D12 GetPlacedBufferRequirements requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<PlacedResourceRequirements>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetPlacedBufferRequirements"),
            duct::ErrorSubsystem::Rendering);
    }
    if (HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable) &&
        !impl_->featureProfile_.supportsBufferDeviceAddress) {
        return Result<PlacedResourceRequirements>::Err(
            ErrorCode::InvalidData,
            "D3D12 GetPlacedBufferRequirements: DeviceAddressable usage requires buffer device "
            "address support",
            duct::ErrorSubsystem::Rendering);
    }

    auto resourceDesc = MakeBufferResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<PlacedResourceRequirements>::Err(std::move(resourceDesc).TakeError());
    }
    const D3D12_RESOURCE_DESC nativeDesc = std::move(resourceDesc).Unwrap();
    const D3D12_RESOURCE_ALLOCATION_INFO allocationInfo =
        impl_->device_->GetResourceAllocationInfo(0, 1, &nativeDesc);
    auto allocationValidation =
        ValidateResourceAllocationInfo(allocationInfo, "GetPlacedBufferRequirements");
    if (allocationValidation.IsErr()) {
        return Result<PlacedResourceRequirements>::Err(std::move(allocationValidation).TakeError());
    }
    return PlacedResourceCompatibilityMask(PlacedResourceKind::Buffer, domain, nativeDesc)
        .AndThen([&](auto mask) {
            auto result = MakePlacedRequirements(
                allocationInfo, PlacedResourceKind::Buffer, domain, mask,
                (std::max)(std::uint64_t{D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT},
                           static_cast<std::uint64_t>(allocationInfo.Alignment)));
            if (result.IsOk())
                result.Unwrap().heapClass = PlacedHeapClassFromKey(mask);
            return result;
        });
}

auto Device::GetPlacedTextureRequirements(const TextureDesc& desc, GpuMemoryDomain domain) const
    -> Result<PlacedResourceRequirements> {
    if (!impl_ || !impl_->device_) {
        return Result<PlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized,
            "D3D12 GetPlacedTextureRequirements requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<PlacedResourceRequirements>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetPlacedTextureRequirements"),
            duct::ErrorSubsystem::Rendering);
    }

    if (desc.dimension == TextureDimension::Texture3D) {
        DUCT_TRY(
            ValidateTexture3DSupport(*impl_->device_.Get(), desc, impl_->featureProfile_.limits));
    } else if (HasAnyFlag(desc.usage, TextureUsage::Storage)) {
        DUCT_TRY_ASSIGN(auto support,
                        QueryNativeTextureFormatSupport(*impl_->device_.Get(), desc.format));
        DUCT_TRY(ValidateTextureFormatSupport(desc, support));
    }
    auto resourceDesc = MakeTextureResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<PlacedResourceRequirements>::Err(std::move(resourceDesc).TakeError());
    }
    const D3D12_RESOURCE_DESC nativeDesc = std::move(resourceDesc).Unwrap();
    const D3D12_RESOURCE_ALLOCATION_INFO allocationInfo =
        impl_->device_->GetResourceAllocationInfo(0, 1, &nativeDesc);
    auto allocationValidation =
        ValidateResourceAllocationInfo(allocationInfo, "GetPlacedTextureRequirements");
    if (allocationValidation.IsErr()) {
        return Result<PlacedResourceRequirements>::Err(std::move(allocationValidation).TakeError());
    }
    return PlacedResourceCompatibilityMask(PlacedResourceKind::Texture, domain, nativeDesc)
        .AndThen([&](auto mask) {
            auto result = MakePlacedRequirements(
                allocationInfo, PlacedResourceKind::Texture, domain, mask,
                (std::max)(std::uint64_t{D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT},
                           static_cast<std::uint64_t>(allocationInfo.Alignment)));
            if (result.IsOk())
                result.Unwrap().heapClass = PlacedHeapClassFromKey(mask);
            return result;
        });
}

auto Device::MergePlacedRequirements(std::span<const PlacedResourceRequirements> requirements) const
    -> Result<MergedBackingRequirement> {
    if (!impl_ || !impl_->device_) {
        return Result<MergedBackingRequirement>::Err(
            ErrorCode::NotInitialized,
            "D3D12 MergePlacedRequirements requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<MergedBackingRequirement>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("MergePlacedRequirements"),
            duct::ErrorSubsystem::Rendering);
    }
    return MergeD3D12PlacedRequirements(requirements, impl_->capabilities_.resourceHeapTier);
}

auto MergeD3D12PlacedRequirements(std::span<const PlacedResourceRequirements> requirements,
                                  D3D12_RESOURCE_HEAP_TIER tier)
    -> Result<MergedBackingRequirement> {
    if (requirements.empty()) {
        return Result<MergedBackingRequirement>::Err(
            ErrorCode::InvalidData, "MergePlacedRequirements: requirements must not be empty",
            duct::ErrorSubsystem::Rendering);
    }

    const auto& first = requirements.front();
    for (const auto& member : requirements) {
        DUCT_TRY(Validate(member));
        if (member.heapClass == PlacedHeapClass::Unspecified ||
            member.heapClass == PlacedHeapClass::Mixed ||
            member.heapClass != PlacedHeapClassFromKey(member.memoryCompatibilityMask))
            return Result<MergedBackingRequirement>::Err(ErrorCode::InvalidData,
                                                         "Invalid D3D12 placed heap family",
                                                         ErrorSubsystem::Rendering);
    }
    MergedBackingRequirement merged{
        .compatible = true,
        .allowedKinds = first.resourceKind,
        .requiredAllocationSize = first.requiredAllocationSize,
        .requiredAllocationAlignment = first.requiredAllocationAlignment,
        .memoryCompatibilityMask = first.memoryCompatibilityMask,
        .backingBlockAlignment = first.backingBlockAlignment,
        .domain = first.domain,
        .mappingCoherency = first.mappingCoherency,
        .budgetClass = first.budgetClass,
        .memberCount = requirements.size(),
        .heapClass = first.heapClass,
    };
    const auto rejected = [](const char* reason) {
        return Result<MergedBackingRequirement>::Ok({.rejectionReason = reason});
    };
    for (const auto& member : requirements.subspan(1)) {
        if (member.domain != first.domain || member.mappingCoherency != first.mappingCoherency ||
            member.budgetClass != first.budgetClass)
            return rejected("D3D12 heap domain, mapping or budget class mismatch");
        if (member.memoryCompatibilityMask != first.memoryCompatibilityMask) {
            if (tier < D3D12_RESOURCE_HEAP_TIER_2 || !IsMixedDefaultDomain(first.domain))
                return rejected("D3D12 placed resource heap families cannot mix");
            merged.heapClass = PlacedHeapClass::Mixed;
            merged.memoryCompatibilityMask = kMixedDefaultHeapKey;
        }
        merged.allowedKinds = merged.allowedKinds | member.resourceKind;
        merged.requiredAllocationSize =
            (std::max)(merged.requiredAllocationSize, member.requiredAllocationSize);
        merged.requiredAllocationAlignment =
            (std::max)(merged.requiredAllocationAlignment, member.requiredAllocationAlignment);
        merged.backingBlockAlignment =
            (std::max)(merged.backingBlockAlignment, member.backingBlockAlignment);
    }
    DUCT_TRY(Validate(merged));
    return Result<MergedBackingRequirement>::Ok(merged);
}

auto Device::AllocateBackingBlock(const BackingBlockDesc& desc) -> Result<BackingBlockHandle> {
    DUCT_TRY(Validate(desc));
    if (!impl_ || !impl_->gpuAllocator_.IsInitialized()) {
        return Result<BackingBlockHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 AllocateBackingBlock requires initialized backend-private D3D12MA allocator",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BackingBlockHandle>::Err(ErrorCode::DeviceLost,
                                               impl_->DeviceLostMessage("AllocateBackingBlock"),
                                               duct::ErrorSubsystem::Rendering);
    }
    auto nativeBlock = desc;
    const auto keyClass = PlacedHeapClassFromKey(desc.memoryTypeBits);
    if (nativeBlock.heapClass == PlacedHeapClass::Unspecified)
        nativeBlock.heapClass = keyClass;
    if (nativeBlock.heapClass == PlacedHeapClass::Unspecified ||
        nativeBlock.heapClass != keyClass ||
        (keyClass == PlacedHeapClass::Mixed &&
         (impl_->capabilities_.resourceHeapTier < D3D12_RESOURCE_HEAP_TIER_2 ||
          !IsMixedDefaultDomain(desc.domain))))
        return Result<BackingBlockHandle>::Err(ErrorCode::InvalidData,
                                               "Invalid D3D12 backing heap class or tier",
                                               ErrorSubsystem::Rendering);
    auto allocation = impl_->gpuAllocator_.AllocateBackingBlock(nativeBlock);
    if (allocation.IsErr()) {
        return Result<BackingBlockHandle>::Err(std::move(allocation).TakeError());
    }
    GpuAllocation backingAllocation = std::move(allocation).Unwrap();

    const BackingBlockHandle handle = impl_->registries_.backingBlocks.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.backingBlocks.Lookup(handle, "AllocateBackingBlock");
    if (recordResult.IsErr()) {
        impl_->gpuAllocator_.Release(backingAllocation);
        impl_->registries_.backingBlocks.Destroy(handle);
        return Result<BackingBlockHandle>::Err(std::move(recordResult).TakeError());
    }
    BackingBlockRecord& record = recordResult.Unwrap().get();
    record.allocation = std::move(backingAllocation);
    record.desc = nativeBlock;
    record.debugName = DebugName(desc.debugName);
    record.releaseRequested = false;
    return Result<BackingBlockHandle>::Ok(handle);
}

void Device::ReleaseBackingBlock(BackingBlockHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    auto recordResult = impl_->registries_.backingBlocks.Lookup(handle, "ReleaseBackingBlock");
    if (recordResult.IsErr()) {
        return;
    }
    BackingBlockRecord& record = recordResult.Unwrap().get();
    if (record.livePlacedResourceCount != 0) {
        record.releaseRequested = true;
        return;
    }
    record.releaseRequested = true;
    impl_->FinalizeBackingBlockRelease(handle, record);
}

auto Device::IsBackingBlockReleased(BackingBlockHandle handle) const noexcept -> bool {
    return impl_ && impl_->registries_.backingBlocks.WasReleased(handle);
}

auto Device::CreatePlacedBuffer(const PlacedBufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized,
                                         "D3D12 CreatePlacedBuffer requires an initialized device",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("CreatePlacedBuffer"),
                                         duct::ErrorSubsystem::Rendering);
    }
    auto backingResult =
        impl_->registries_.backingBlocks.Lookup(desc.backingBlock, "CreatePlacedBuffer");
    if (backingResult.IsErr()) {
        return Result<BufferHandle>::Err(std::move(backingResult).TakeError());
    }
    BackingBlockRecord& backing = backingResult.Unwrap().get();
    if (backing.releaseRequested) {
        return Result<BufferHandle>::Err(
            ErrorCode::InvalidState,
            "D3D12 CreatePlacedBuffer rejected a backing block pending release",
            duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(Validate(desc, backing.desc));
    auto requirements = GetPlacedBufferRequirements(desc.buffer, backing.desc.domain);
    if (requirements.IsErr()) {
        return Result<BufferHandle>::Err(std::move(requirements).TakeError());
    }
    auto requirementValidation = ValidatePlacedAllocationRequirements(
        desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
        requirements.Unwrap(), PlacedResourceKind::Buffer, "D3D12 CreatePlacedBuffer");
    if (requirementValidation.IsErr()) {
        return Result<BufferHandle>::Err(std::move(requirementValidation).TakeError());
    }
    DUCT_TRY(ValidatePlacedHeap(backing.desc, requirements.Unwrap()));
    auto resourceDesc = MakeBufferResourceDesc(desc.buffer);
    if (resourceDesc.IsErr()) {
        return Result<BufferHandle>::Err(std::move(resourceDesc).TakeError());
    }
    auto nativeInitialState = ToD3D12BufferState(desc.initialState);
    if (nativeInitialState.IsErr()) {
        return Result<BufferHandle>::Err(std::move(nativeInitialState).TakeError());
    }
    const D3D12_RESOURCE_STATES nativeState = nativeInitialState.Unwrap();

    auto placed = impl_->gpuAllocator_.CreatePlacedResource(
        backing.allocation, desc.offset, resourceDesc.Unwrap(), nativeState, nullptr);
    if (placed.IsErr()) {
        return Result<BufferHandle>::Err(std::move(placed).TakeError());
    }

    const BufferHandle handle = impl_->registries_.buffers.Allocate(desc.buffer.debugName);
    auto recordResult = impl_->registries_.buffers.Lookup(handle, "CreatePlacedBuffer");
    if (recordResult.IsErr()) {
        impl_->registries_.buffers.Destroy(handle);
        return Result<BufferHandle>::Err(std::move(recordResult).TakeError());
    }
    BufferRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(placed).Unwrap();
    record.desc = desc.buffer;
    record.info = MakeBufferInfo(desc.buffer);
    record.debugName = DebugName(desc.buffer.debugName);
    record.backingBlock = desc.backingBlock;
    record.currentState = desc.initialState;
    record.nativeState = nativeState;
    ++backing.livePlacedResourceCount;
    return Result<BufferHandle>::Ok(handle);
}

auto Device::CreatePlacedTexture(const PlacedTextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<TextureHandle>::Err(
            ErrorCode::NotInitialized, "D3D12 CreatePlacedTexture requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<TextureHandle>::Err(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("CreatePlacedTexture"),
                                          duct::ErrorSubsystem::Rendering);
    }
    if (FormatBlockLayout(desc.texture.format).compressed) {
        DUCT_TRY(ValidateTextureFormatSupport(desc.texture,
                                              QueryTextureFormatSupport(desc.texture.format)));
    }
    auto backingResult =
        impl_->registries_.backingBlocks.Lookup(desc.backingBlock, "CreatePlacedTexture");
    if (backingResult.IsErr()) {
        return Result<TextureHandle>::Err(std::move(backingResult).TakeError());
    }
    BackingBlockRecord& backing = backingResult.Unwrap().get();
    if (backing.releaseRequested) {
        return Result<TextureHandle>::Err(
            ErrorCode::InvalidState,
            "D3D12 CreatePlacedTexture rejected a backing block pending release",
            duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(Validate(desc, backing.desc));
    auto requirements = GetPlacedTextureRequirements(desc.texture, backing.desc.domain);
    if (requirements.IsErr()) {
        return Result<TextureHandle>::Err(std::move(requirements).TakeError());
    }
    auto requirementValidation = ValidatePlacedAllocationRequirements(
        desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
        requirements.Unwrap(), PlacedResourceKind::Texture, "D3D12 CreatePlacedTexture");
    if (requirementValidation.IsErr()) {
        return Result<TextureHandle>::Err(std::move(requirementValidation).TakeError());
    }
    DUCT_TRY(ValidatePlacedHeap(backing.desc, requirements.Unwrap()));
    auto resourceDesc = MakeTextureResourceDesc(desc.texture);
    if (resourceDesc.IsErr()) {
        return Result<TextureHandle>::Err(std::move(resourceDesc).TakeError());
    }
    auto optimizedClearValue = MakeOptimizedClearValue(desc.texture);
    if (optimizedClearValue.IsErr()) {
        return Result<TextureHandle>::Err(std::move(optimizedClearValue).TakeError());
    }
    auto nativeInitialState = ToD3D12TextureState(desc.initialState);
    if (nativeInitialState.IsErr()) {
        return Result<TextureHandle>::Err(std::move(nativeInitialState).TakeError());
    }
    const D3D12_RESOURCE_STATES nativeState = nativeInitialState.Unwrap();

    const auto& clearValue = optimizedClearValue.Unwrap();
    auto placed = impl_->gpuAllocator_.CreatePlacedResource(
        backing.allocation, desc.offset, resourceDesc.Unwrap(), nativeState,
        clearValue.has_value() ? &*clearValue : nullptr);
    if (placed.IsErr()) {
        return Result<TextureHandle>::Err(std::move(placed).TakeError());
    }

    const TextureHandle handle = impl_->registries_.textures.Allocate(desc.texture.debugName);
    auto recordResult = impl_->registries_.textures.Lookup(handle, "CreatePlacedTexture");
    if (recordResult.IsErr()) {
        impl_->registries_.textures.Destroy(handle);
        return Result<TextureHandle>::Err(std::move(recordResult).TakeError());
    }
    TextureRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(placed).Unwrap();
    record.desc = desc.texture;
    record.info = MakeTextureInfo(desc.texture);
    record.debugName = DebugName(desc.texture.debugName);
    record.backingBlock = desc.backingBlock;
    record.currentState = desc.initialState;
    record.nativeState = nativeState;
    auto views = impl_->CreateTextureAttachmentViews(record);
    if (views.IsErr()) {
        record.resource.Reset();
        impl_->registries_.textures.Destroy(handle);
        return Result<TextureHandle>::Err(std::move(views).TakeError());
    }
    ++backing.livePlacedResourceCount;
    return Result<TextureHandle>::Ok(handle);
}

auto Device::GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> {
    if (!impl_) {
        return Result<BufferInfo>::Err(ErrorCode::NotInitialized,
                                       "D3D12 GetBufferInfo requires an initialized device",
                                       duct::ErrorSubsystem::Rendering);
    }
    return impl_->registries_.buffers.Lookup(handle, "GetBufferInfo").Map([&](auto slot) {
        return slot.get().info;
    });
}

auto Device::WriteBuffer(BufferHandle handle, std::uint64_t offset, std::span<const std::byte> data)
    -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 WriteBuffer requires an initialized device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("WriteBuffer"),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (data.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: empty data span",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto recordResult = impl_->registries_.buffers.Lookup(handle, "WriteBuffer");
    if (recordResult.IsErr()) {
        return Result<void>::Err(std::move(recordResult).TakeError());
    }
    BufferRecord& record = recordResult.Unwrap().get();
    if (record.desc.memoryUsage != MemoryUsage::CpuToGpu &&
        record.desc.memoryUsage != MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WriteBuffer: buffer must use CPU-visible memory",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto range = CheckedRange(offset, data.size(), record.desc.size, "WriteBuffer", "write");
    if (range.IsErr()) {
        return range;
    }

    if (record.hostWriteMapping != nullptr) {
        std::memcpy(record.hostWriteMapping + offset, data.data(), data.size());
        return Result<void>::Ok();
    }

    D3D12_RANGE readRange{0, 0};
    void* mapped = nullptr;
    HRESULT result = record.resource->Map(0, &readRange, &mapped);
    if (FAILED(result)) {
        return Result<void>::Err(MakeError(impl_->deviceLostTracker_,
                                           "ID3D12Resource::Map(WriteBuffer)", result,
                                           impl_->device_.Get()));
    }

    auto* mappedBytes = static_cast<std::byte*>(mapped) + offset;
    std::memcpy(mappedBytes, data.data(), data.size());
    D3D12_RANGE writtenRange{0, 0};
    if (record.desc.memoryUsage == MemoryUsage::CpuToGpu) {
        writtenRange = D3D12_RANGE{
            static_cast<SIZE_T>(offset),
            static_cast<SIZE_T>(offset + static_cast<std::uint64_t>(data.size())),
        };
    }
    record.resource->Unmap(0, &writtenRange);
    return Result<void>::Ok();
}

auto Device::CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                        std::uint64_t dstOffset, std::uint64_t size) -> Result<void> {
    const BlockingCopyCommand command = BlockingBufferCopy{
        .src = src, .dst = dst, .srcOffset = srcOffset, .dstOffset = dstOffset, .size = size};
    DUCT_TRY(ExecuteBlockingCopyBatch(std::span{&command, 1}).Map([](auto) {}), "CopyBuffer");
    return Result<void>::Ok();
}

auto Device::CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                                 const BufferTextureCopyRegion& region) -> Result<void> {
    const BlockingCopyCommand command =
        BlockingBufferToTextureCopy{.src = src, .dst = dst, .region = region};
    DUCT_TRY(ExecuteBlockingCopyBatch(std::span{&command, 1}).Map([](auto) {}),
             "CopyBufferToTexture");
    return Result<void>::Ok();
}

auto Device::ExecuteBlockingCopyBatch(std::span<const BlockingCopyCommand> commands)
    -> Result<BlockingCopyBatchCompletion> {
    if (!impl_ || !impl_->device_) {
        return Result<BlockingCopyBatchCompletion>::Err(
            ErrorCode::NotInitialized,
            "D3D12 ExecuteBlockingCopyBatch requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BlockingCopyBatchCompletion>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("ExecuteBlockingCopyBatch"),
            duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(RequireNoActiveFrame(impl_->IsFrameInProgress(), "ExecuteBlockingCopyBatch"));
    if (commands.empty()) {
        return Result<BlockingCopyBatchCompletion>::Ok({});
    }

    struct PreparedBufferCopy {
        BufferRecord* src = nullptr;
        BufferRecord* dst = nullptr;
        std::uint64_t srcOffset = 0;
        std::uint64_t dstOffset = 0;
        std::uint64_t size = 0;
    };
    struct PreparedTextureCopy {
        BufferRecord* src = nullptr;
        TextureRecord* dst = nullptr;
        CopyFootprint footprint{};
        BufferTextureCopyRegion region{};
    };
    struct BufferUse {
        BufferHandle handle{};
        BufferRecord* record = nullptr;
    };
    struct TextureUse {
        TextureHandle handle{};
        TextureRecord* record = nullptr;
    };
    using PreparedCopy = std::variant<PreparedBufferCopy, PreparedTextureCopy>;

    std::vector<PreparedCopy> prepared;
    prepared.reserve(commands.size());
    std::vector<BufferUse> sourceBuffers;
    std::vector<BufferUse> destinationBuffers;
    std::vector<TextureUse> destinationTextures;

    auto addUniqueBuffer = [](std::vector<BufferUse>& uses, BufferHandle handle,
                              BufferRecord& record) {
        const auto found = std::find_if(uses.begin(), uses.end(), [&](const BufferUse& use) {
            return use.handle.index == handle.index && use.handle.generation == handle.generation;
        });
        if (found == uses.end()) {
            uses.push_back(BufferUse{.handle = handle, .record = &record});
        }
    };
    auto addUniqueTexture = [](std::vector<TextureUse>& uses, TextureHandle handle,
                               TextureRecord& record) {
        const auto found = std::find_if(uses.begin(), uses.end(), [&](const TextureUse& use) {
            return use.handle.index == handle.index && use.handle.generation == handle.generation;
        });
        if (found == uses.end()) {
            uses.push_back(TextureUse{.handle = handle, .record = &record});
        }
    };

    auto prepareBuffer = [&](const BlockingBufferCopy& copy) -> Result<void> {
        auto srcRecordResult =
            impl_->registries_.buffers.Lookup(copy.src, "ExecuteBlockingCopyBatch buffer src");
        if (srcRecordResult.IsErr()) {
            return duct::PropagateError(std::move(srcRecordResult).TakeError(),
                                        "ExecuteBlockingCopyBatch");
        }
        auto dstRecordResult =
            impl_->registries_.buffers.Lookup(copy.dst, "ExecuteBlockingCopyBatch buffer dst");
        if (dstRecordResult.IsErr()) {
            return duct::PropagateError(std::move(dstRecordResult).TakeError(),
                                        "ExecuteBlockingCopyBatch");
        }
        auto& srcRecord = srcRecordResult.Unwrap().get();
        auto& dstRecord = dstRecordResult.Unwrap().get();
        if (!HasAnyFlag(srcRecord.desc.usage, BufferUsage::TransferSrc) ||
            !HasAnyFlag(dstRecord.desc.usage, BufferUsage::TransferDst)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ExecuteBlockingCopyBatch: buffer usage must include TransferSrc/TransferDst",
                duct::ErrorSubsystem::Rendering);
        }
        if (srcRecord.desc.memoryUsage == MemoryUsage::GpuToCpu ||
            dstRecord.desc.memoryUsage == MemoryUsage::CpuToGpu) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ExecuteBlockingCopyBatch: invalid D3D12 buffer memory role",
                                     duct::ErrorSubsystem::Rendering);
        }
        auto srcRange = CheckedRange(copy.srcOffset, copy.size, srcRecord.desc.size,
                                     "ExecuteBlockingCopyBatch", "buffer src");
        if (srcRange.IsErr()) {
            return srcRange;
        }
        auto dstRange = CheckedRange(copy.dstOffset, copy.size, dstRecord.desc.size,
                                     "ExecuteBlockingCopyBatch", "buffer dst");
        if (dstRange.IsErr()) {
            return dstRange;
        }
        if (copy.src.index == copy.dst.index && copy.src.generation == copy.dst.generation) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ExecuteBlockingCopyBatch: same-buffer copies are unsupported",
                                     duct::ErrorSubsystem::Rendering);
        }
        addUniqueBuffer(sourceBuffers, copy.src, srcRecord);
        addUniqueBuffer(destinationBuffers, copy.dst, dstRecord);
        prepared.emplace_back(PreparedBufferCopy{
            .src = &srcRecord,
            .dst = &dstRecord,
            .srcOffset = copy.srcOffset,
            .dstOffset = copy.dstOffset,
            .size = copy.size,
        });
        return Result<void>::Ok();
    };

    auto prepareTexture = [&](const BlockingBufferToTextureCopy& copy) -> Result<void> {
        auto srcRecordResult =
            impl_->registries_.buffers.Lookup(copy.src, "ExecuteBlockingCopyBatch texture src");
        if (srcRecordResult.IsErr()) {
            return duct::PropagateError(std::move(srcRecordResult).TakeError(),
                                        "ExecuteBlockingCopyBatch");
        }
        auto dstRecordResult =
            impl_->registries_.textures.Lookup(copy.dst, "ExecuteBlockingCopyBatch texture dst");
        if (dstRecordResult.IsErr()) {
            return duct::PropagateError(std::move(dstRecordResult).TakeError(),
                                        "ExecuteBlockingCopyBatch");
        }
        auto& srcRecord = srcRecordResult.Unwrap().get();
        auto& dstRecord = dstRecordResult.Unwrap().get();
        if (!HasAnyFlag(srcRecord.desc.usage, BufferUsage::TransferSrc) ||
            srcRecord.desc.memoryUsage == MemoryUsage::GpuToCpu) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ExecuteBlockingCopyBatch: texture source must be a "
                                     "non-readback TransferSrc buffer",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (!HasAnyFlag(dstRecord.desc.usage, TextureUsage::TransferDst)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ExecuteBlockingCopyBatch: texture destination must include TransferDst",
                duct::ErrorSubsystem::Rendering);
        }
        if (dstRecord.info.dimension == TextureDimension::Texture3D) {
            DUCT_TRY(rhi::Validate(copy.region));
            DUCT_TRY(ValidateVolumeUpload(srcRecord.info, dstRecord.info, copy.region,
                                          D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT,
                                          D3D12_TEXTURE_DATA_PITCH_ALIGNMENT)
                         .Map([](auto) {}));
            const auto& region = copy.region;
            const auto rowPitch = static_cast<std::uint32_t>(
                FormatBlockLayout(dstRecord.info.format)
                    .RowBytes(region.bufferRowLength ? region.bufferRowLength : region.width));
            DUCT_TRY_ASSIGN(const auto footprint,
                            BuildVolumeCopyFootprint(dstRecord.info.format, region.width,
                                                     region.height, region.depth, rowPitch,
                                                     static_cast<std::uint64_t>(rowPitch) *
                                                         region.bufferImageHeight,
                                                     region.bufferOffset, srcRecord.info.size));
            addUniqueBuffer(sourceBuffers, copy.src, srcRecord);
            addUniqueTexture(destinationTextures, copy.dst, dstRecord);
            prepared.emplace_back(PreparedTextureCopy{
                .src = &srcRecord,
                .dst = &dstRecord,
                .footprint = {.footprint = footprint},
                .region = region,
            });
            return Result<void>::Ok();
        }
        auto bppResult =
            ValidateTextureCopyRegion(dstRecord.desc, copy.region, "ExecuteBlockingCopyBatch");
        if (bppResult.IsErr()) {
            return Result<void>::Err(std::move(bppResult).TakeError());
        }
        auto footprintResult =
            BuildCopyFootprint(dstRecord.desc.format, copy.region.width, copy.region.height,
                               copy.region.bufferRowLength, copy.region.bufferOffset,
                               bppResult.Unwrap(), "ExecuteBlockingCopyBatch");
        if (footprintResult.IsErr()) {
            return Result<void>::Err(std::move(footprintResult).TakeError());
        }
        const auto footprint = footprintResult.Unwrap();
        auto srcRange =
            CheckedRange(copy.region.bufferOffset, footprint.requiredBytes, srcRecord.desc.size,
                         "ExecuteBlockingCopyBatch", "texture source");
        if (srcRange.IsErr()) {
            return srcRange;
        }
        addUniqueBuffer(sourceBuffers, copy.src, srcRecord);
        addUniqueTexture(destinationTextures, copy.dst, dstRecord);
        prepared.emplace_back(PreparedTextureCopy{
            .src = &srcRecord,
            .dst = &dstRecord,
            .footprint = footprint,
            .region = copy.region,
        });
        return Result<void>::Ok();
    };

    for (const auto& command : commands) {
        auto result = std::visit(
            [&](const auto& typed) -> Result<void> {
                using T = std::decay_t<decltype(typed)>;
                if constexpr (std::is_same_v<T, BlockingBufferCopy>) {
                    return prepareBuffer(typed);
                } else {
                    return prepareTexture(typed);
                }
            },
            command);
        if (result.IsErr()) {
            return Result<BlockingCopyBatchCompletion>::Err(std::move(result).TakeError());
        }
    }

    for (const auto& source : sourceBuffers) {
        const auto conflict =
            std::find_if(destinationBuffers.begin(), destinationBuffers.end(),
                         [&](const BufferUse& destination) {
                             return source.handle.index == destination.handle.index &&
                                    source.handle.generation == destination.handle.generation;
                         });
        if (conflict != destinationBuffers.end()) {
            return Result<BlockingCopyBatchCompletion>::Err(
                ErrorCode::InvalidData,
                "ExecuteBlockingCopyBatch: a buffer cannot be both source and destination",
                duct::ErrorSubsystem::Rendering);
        }
    }

    DUCT_TRY_ASSIGN(auto command, impl_->BeginInternalCopyCommandList("ExecuteBlockingCopyBatch"));

    std::vector<D3D12_RESOURCE_BARRIER> beforeBarriers;
    std::vector<D3D12_RESOURCE_BARRIER> afterBarriers;
    for (const auto& source : sourceBuffers) {
        if (source.record->desc.memoryUsage == MemoryUsage::GpuOnly) {
            AddTransitionBarrier(beforeBarriers, source.record->resource.Get(),
                                 source.record->nativeState, D3D12_RESOURCE_STATE_COPY_SOURCE);
            AddTransitionBarrier(afterBarriers, source.record->resource.Get(),
                                 D3D12_RESOURCE_STATE_COPY_SOURCE, source.record->nativeState);
        }
    }
    for (const auto& destination : destinationBuffers) {
        if (destination.record->desc.memoryUsage == MemoryUsage::GpuOnly) {
            AddTransitionBarrier(beforeBarriers, destination.record->resource.Get(),
                                 destination.record->nativeState, D3D12_RESOURCE_STATE_COPY_DEST);
            AddTransitionBarrier(afterBarriers, destination.record->resource.Get(),
                                 D3D12_RESOURCE_STATE_COPY_DEST, destination.record->nativeState);
        }
    }
    for (const auto& destination : destinationTextures) {
        const auto finalState = HasAnyFlag(destination.record->info.usage, TextureUsage::Sampled)
                                    ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
                                          D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                                    : destination.record->nativeState;
        AddTransitionBarrier(beforeBarriers, destination.record->resource.Get(),
                             destination.record->nativeState, D3D12_RESOURCE_STATE_COPY_DEST);
        AddTransitionBarrier(afterBarriers, destination.record->resource.Get(),
                             D3D12_RESOURCE_STATE_COPY_DEST, finalState);
    }
    if (!beforeBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(beforeBarriers.size()),
                                             beforeBarriers.data());
    }

    for (const auto& copy : prepared) {
        std::visit(
            [&](const auto& typed) {
                using T = std::decay_t<decltype(typed)>;
                if constexpr (std::is_same_v<T, PreparedBufferCopy>) {
                    command.commandList->CopyBufferRegion(
                        typed.dst->resource.Get(), typed.dstOffset, typed.src->resource.Get(),
                        typed.srcOffset, typed.size);
                } else {
                    D3D12_TEXTURE_COPY_LOCATION srcLocation{};
                    srcLocation.pResource = typed.src->resource.Get();
                    srcLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                    srcLocation.PlacedFootprint = typed.footprint.footprint;
                    D3D12_TEXTURE_COPY_LOCATION dstLocation{};
                    dstLocation.pResource = typed.dst->resource.Get();
                    dstLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    dstLocation.SubresourceIndex =
                        SubresourceIndex(typed.dst->desc, typed.region.subresource);
                    const D3D12_BOX box{
                        0, 0, 0, typed.region.width, typed.region.height, typed.region.depth};
                    command.commandList->CopyTextureRegion(
                        &dstLocation, typed.region.offsetX, typed.region.offsetY,
                        typed.region.offsetZ, &srcLocation,
                        typed.dst->info.dimension == TextureDimension::Texture3D ? &box : nullptr);
                }
            },
            copy);
    }
    if (!afterBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(afterBarriers.size()),
                                             afterBarriers.data());
    }
    std::uint64_t waitNanoseconds = 0;
    DUCT_TRY(
        impl_->SubmitAndWaitInternalCopy(command, "ExecuteBlockingCopyBatch", &waitNanoseconds));
    for (const auto& destination : destinationTextures) {
        if (HasAnyFlag(destination.record->info.usage, TextureUsage::Sampled)) {
            destination.record->currentState = ResourceState::ShaderRead;
            destination.record->nativeState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
                                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        }
    }
    return Result<BlockingCopyBatchCompletion>::Ok(
        {.copyOperationCount = static_cast<std::uint64_t>(commands.size()),
         .blockingWaitNanoseconds = waitNanoseconds});
}

auto Device::ReadBuffer(BufferHandle handle, std::uint64_t offset, std::span<std::byte> dst)
    -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 ReadBuffer requires an initialized device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("ReadBuffer"),
                                 duct::ErrorSubsystem::Rendering);
    }
    auto frameGuard = RequireNoActiveFrame(impl_->IsFrameInProgress(), "ReadBuffer");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }
    if (dst.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: empty destination span",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto recordResult = impl_->registries_.buffers.Lookup(handle, "ReadBuffer");
    if (recordResult.IsErr()) {
        return Result<void>::Err(std::move(recordResult).TakeError());
    }
    BufferRecord& record = recordResult.Unwrap().get();
    if (record.desc.memoryUsage != MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ReadBuffer: buffer must be MemoryUsage::GpuToCpu",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto range = CheckedRange(offset, dst.size(), record.desc.size, "ReadBuffer", "read");
    if (range.IsErr()) {
        return range;
    }

    auto waitResult = impl_->frameExecutor_.WaitForLastSubmittedGpuProgress(
        "ID3D12Fence::SetEventOnCompletion(ReadBuffer)");
    if (waitResult.IsErr()) {
        return waitResult;
    }
    if (impl_->frameExecutor_.GetLastSubmittedGpuProgress().IsValid()) {
        impl_->ReleaseRetired();
    }

    const D3D12_RANGE readRange{
        static_cast<SIZE_T>(offset),
        static_cast<SIZE_T>(offset + static_cast<std::uint64_t>(dst.size())),
    };
    void* mapped = nullptr;
    HRESULT result = record.resource->Map(0, &readRange, &mapped);
    if (FAILED(result)) {
        return Result<void>::Err(MakeError(impl_->deviceLostTracker_,
                                           "ID3D12Resource::Map(ReadBuffer)", result,
                                           impl_->device_.Get()));
    }
    const auto* mappedBytes = static_cast<const std::byte*>(mapped) + offset;
    std::memcpy(dst.data(), mappedBytes, dst.size());
    const D3D12_RANGE writtenRange{0, 0};
    record.resource->Unmap(0, &writtenRange);
    return Result<void>::Ok();
}

auto Device::ReadCompletedBuffer(BufferHandle handle, std::uint64_t offset,
                                 std::span<std::byte> dst, const GpuRetirementToken& token)
    -> Result<void> {
    if (!impl_ || !impl_->device_)
        return Result<void>::Err(ErrorCode::NotInitialized, "D3D12 device not initialized",
                                 ErrorSubsystem::Rendering);
    if (impl_->deviceLostTracker_.IsDeviceLost())
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("ReadCompletedBuffer"),
                                 ErrorSubsystem::Rendering);
    if (!token.IsValid() || !IsFrontierRetired(token.frontier))
        return Result<void>::Err(ErrorCode::InvalidState, "Readback writer has not retired",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto entry, impl_->registries_.buffers.Lookup(handle, "ReadCompletedBuffer"));
    auto& record = entry.get();
    if (record.desc.memoryUsage != MemoryUsage::GpuToCpu || dst.empty())
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Readback requires GpuToCpu buffer and bytes",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY(CheckedRange(offset, dst.size(), record.desc.size, "ReadCompletedBuffer", "read"));
    const D3D12_RANGE range{static_cast<SIZE_T>(offset), static_cast<SIZE_T>(offset + dst.size())};
    void* mapped = nullptr;
    const auto hr = record.resource->Map(0, &range, &mapped);
    if (FAILED(hr))
        return Result<void>::Err(MakeError(impl_->deviceLostTracker_,
                                           "ID3D12Resource::Map(ReadCompletedBuffer)", hr,
                                           impl_->device_.Get()));
    std::memcpy(dst.data(), static_cast<const std::byte*>(mapped) + offset, dst.size());
    const D3D12_RANGE written{0, 0};
    record.resource->Unmap(0, &written);
    return Result<void>::Ok();
}

auto Device::CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                 const BufferTextureCopyRegion& region) -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 CopyTextureToBuffer requires an initialized device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("CopyTextureToBuffer"),
                                 duct::ErrorSubsystem::Rendering);
    }
    auto frameGuard = RequireNoActiveFrame(impl_->IsFrameInProgress(), "CopyTextureToBuffer");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }

    auto srcRecordResult = impl_->registries_.textures.Lookup(src, "CopyTextureToBuffer src");
    if (srcRecordResult.IsErr()) {
        return duct::PropagateError(std::move(srcRecordResult).TakeError(), "CopyTextureToBuffer");
    }
    auto dstRecordResult = impl_->registries_.buffers.Lookup(dst, "CopyTextureToBuffer dst");
    if (dstRecordResult.IsErr()) {
        return duct::PropagateError(std::move(dstRecordResult).TakeError(), "CopyTextureToBuffer");
    }
    TextureRecord& srcRecord = srcRecordResult.Unwrap().get();
    BufferRecord& dstRecord = dstRecordResult.Unwrap().get();
    if (!HasAnyFlag(srcRecord.desc.usage, TextureUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: src texture must have TransferSrc usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!HasAnyFlag(dstRecord.desc.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: dst buffer must have TransferDst usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (dstRecord.desc.memoryUsage == MemoryUsage::CpuToGpu) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: upload buffers cannot be D3D12 copy destinations",
            duct::ErrorSubsystem::Rendering);
    }

    const bool depth = IsDepthFormat(srcRecord.desc.format);
    if (depth && (srcRecord.currentState == ResourceState::Undefined ||
                  dstRecord.desc.memoryUsage != MemoryUsage::GpuToCpu))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Depth readback needs initialized depth and a readback buffer",
                                 ErrorSubsystem::Rendering);
    auto bppResult = ValidateTextureCopyRegion(srcRecord.desc, region, "CopyTextureToBuffer", true);
    if (bppResult.IsErr()) {
        return Result<void>::Err(std::move(bppResult).TakeError());
    }
    auto footprintResult = BuildCopyFootprint(srcRecord.desc.format, region.width, region.height,
                                              region.bufferRowLength, region.bufferOffset,
                                              bppResult.Unwrap(), "CopyTextureToBuffer");
    if (footprintResult.IsErr()) {
        return Result<void>::Err(std::move(footprintResult).TakeError());
    }
    const CopyFootprint footprint = footprintResult.Unwrap();
    auto dstRange =
        CheckedRange(region.bufferOffset,
                     depth ? footprint.requiredBytes - footprint.footprint.Footprint.RowPitch +
                                 FormatBlockLayout(srcRecord.desc.format).RowBytes(region.width)
                           : footprint.requiredBytes,
                     dstRecord.desc.size, "CopyTextureToBuffer", "destination");
    if (dstRange.IsErr()) {
        return dstRange;
    }

    DUCT_TRY_ASSIGN(auto command, impl_->BeginInternalCopyCommandList("CopyTextureToBuffer"));
    std::vector<D3D12_RESOURCE_BARRIER> beforeBarriers;
    std::vector<D3D12_RESOURCE_BARRIER> afterBarriers;
    AddTransitionBarrier(beforeBarriers, srcRecord.resource.Get(), srcRecord.nativeState,
                         D3D12_RESOURCE_STATE_COPY_SOURCE);
    AddTransitionBarrier(afterBarriers, srcRecord.resource.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE,
                         srcRecord.nativeState);
    if (dstRecord.desc.memoryUsage == MemoryUsage::GpuOnly) {
        AddTransitionBarrier(beforeBarriers, dstRecord.resource.Get(), dstRecord.nativeState,
                             D3D12_RESOURCE_STATE_COPY_DEST);
        AddTransitionBarrier(afterBarriers, dstRecord.resource.Get(),
                             D3D12_RESOURCE_STATE_COPY_DEST, dstRecord.nativeState);
    }
    if (!beforeBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(beforeBarriers.size()),
                                             beforeBarriers.data());
    }

    D3D12_TEXTURE_COPY_LOCATION srcLocation{};
    srcLocation.pResource = srcRecord.resource.Get();
    srcLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    srcLocation.SubresourceIndex = SubresourceIndex(srcRecord.desc, region.subresource);

    D3D12_TEXTURE_COPY_LOCATION dstLocation{};
    dstLocation.pResource = dstRecord.resource.Get();
    dstLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLocation.PlacedFootprint =
        depth ? device_detail::DepthReadbackFootprint(
                    *impl_->device_.Get(), *srcLocation.pResource, srcLocation.SubresourceIndex,
                    region.bufferOffset, footprint.footprint.Footprint.RowPitch)
              : footprint.footprint;

    const auto block = FormatBlockLayout(srcRecord.desc.format);
    const auto copyWidth =
        static_cast<UINT>(block.RowBytes(region.width) / block.bytesPerBlock) * block.blockWidth;
    const auto copyHeight = static_cast<UINT>(block.Rows(region.height)) * block.blockHeight;
    const D3D12_BOX srcBox{
        region.offsetX,
        region.offsetY,
        region.offsetZ,
        region.offsetX + copyWidth,
        region.offsetY + copyHeight,
        region.offsetZ + region.depth,
    };
    command.commandList->CopyTextureRegion(&dstLocation, 0, 0, 0, &srcLocation,
                                           depth ? nullptr : &srcBox);
    if (!afterBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(afterBarriers.size()),
                                             afterBarriers.data());
    }
    return impl_->SubmitAndWaitInternalCopy(command, "CopyTextureToBuffer");
}

auto Device::CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<TextureHandle>::Err(ErrorCode::NotInitialized,
                                          "D3D12 CreateTexture requires an initialized device",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<TextureHandle>::Err(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("CreateTexture"),
                                          duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(Validate(desc));
    if (desc.dimension == TextureDimension::Texture3D) {
        DUCT_TRY(
            ValidateTexture3DSupport(*impl_->device_.Get(), desc, impl_->featureProfile_.limits));
    } else if (HasAnyFlag(desc.usage, TextureUsage::Storage)) {
        DUCT_TRY_ASSIGN(auto support,
                        QueryNativeTextureFormatSupport(*impl_->device_.Get(), desc.format));
        DUCT_TRY(ValidateTextureFormatSupport(desc, support));
    } else if (FormatBlockLayout(desc.format).compressed) {
        DUCT_TRY(ValidateTextureFormatSupport(desc, QueryTextureFormatSupport(desc.format)));
    }

    auto createInfo = MakeTextureAllocationCreateInfo(desc);
    if (createInfo.IsErr()) {
        return Result<TextureHandle>::Err(std::move(createInfo).TakeError());
    }
    auto resourceDesc = MakeTextureResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<TextureHandle>::Err(std::move(resourceDesc).TakeError());
    }
    auto optimizedClearValue = MakeOptimizedClearValue(desc);
    if (optimizedClearValue.IsErr()) {
        return Result<TextureHandle>::Err(std::move(optimizedClearValue).TakeError());
    }

    constexpr D3D12_RESOURCE_STATES kNativeInitialState = D3D12_RESOURCE_STATE_COMMON;
    const auto& clearValue = optimizedClearValue.Unwrap();
    auto resource = impl_->gpuAllocator_.CreateCommittedResource(
        createInfo.Unwrap(), resourceDesc.Unwrap(), kNativeInitialState,
        clearValue.has_value() ? &*clearValue : nullptr);
    if (resource.IsErr()) {
        return Result<TextureHandle>::Err(std::move(resource).TakeError());
    }
    GpuResourceAllocation allocation = std::move(resource).Unwrap();

    const TextureHandle handle = impl_->registries_.textures.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.textures.Lookup(handle, "CreateTexture");
    if (recordResult.IsErr()) {
        impl_->gpuAllocator_.Release(allocation);
        impl_->registries_.textures.Destroy(handle);
        return Result<TextureHandle>::Err(std::move(recordResult).TakeError());
    }
    TextureRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(allocation.resource);
    record.allocation = std::move(allocation.allocation);
    record.desc = desc;
    record.info = MakeTextureInfo(desc);
    record.debugName = DebugName(desc.debugName);
    record.currentState = ResourceState::Common;
    record.nativeState = kNativeInitialState;
    auto views = impl_->CreateTextureAttachmentViews(record);
    if (views.IsErr()) {
        impl_->gpuAllocator_.Release(record.allocation);
        record.resource.Reset();
        impl_->registries_.textures.Destroy(handle);
        return Result<TextureHandle>::Err(std::move(views).TakeError());
    }
    return Result<TextureHandle>::Ok(handle);
}

void Device::DestroyTexture(TextureHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->IsFrameInProgress() || impl_->HasUnsubmittedQueueCommands()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "DestroyTexture rejected while D3D12 work is being recorded");
        return;
    }
    auto recordResult = impl_->registries_.textures.Lookup(handle, "DestroyTexture");
    if (recordResult.IsErr()) {
        return;
    }
    TextureRecord& record = recordResult.Unwrap().get();
    if (!record.lastUseFrontier.IsEmpty()) {
        auto retire =
            impl_->registries_.textures.Retire(handle, record.lastUseFrontier, "DestroyTexture");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        impl_->ReleaseRetired();
        return;
    }
    impl_->ReleaseTextureResources(record);
    impl_->registries_.textures.Destroy(handle);
}

auto Device::IsTextureReleased(TextureHandle handle) const noexcept -> bool {
    return impl_ && impl_->registries_.textures.WasReleased(handle);
}

auto Device::GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> {
    if (!impl_) {
        return Result<TextureInfo>::Err(ErrorCode::NotInitialized,
                                        "D3D12 GetTextureInfo requires an initialized device",
                                        duct::ErrorSubsystem::Rendering);
    }
    return impl_->registries_.textures.Lookup(handle, "GetTextureInfo").Map([&](auto slot) {
        return slot.get().info;
    });
}

auto Device::Impl::MakeDxrBuildInputs(const AccelerationStructureBuildInputs& inputs,
                                      bool sizesOnly) const -> Result<DxrBuildInputs> {
    if (!featureProfile_.supportsInlineRayQuery) {
        return Result<DxrBuildInputs>::Err(ErrorCode::InvalidData,
                                           "D3D12 inline ray query is unavailable",
                                           ErrorSubsystem::Rendering);
    }
    DUCT_TRY(ValidateAccelerationStructureBuildInputs(
        inputs, featureProfile_.limits,
        [&](BufferHandle handle) {
            return registries_.buffers.Lookup(handle, "DXR build input").Map([](auto entry) {
                return entry.get().info;
            });
        },
        sizesOnly));
    DxrBuildInputs result;
    auto& native = result.input;
    native.Flags = inputs.flags == AccelerationStructureBuildFlags::PreferFastTrace
                       ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE
                       : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
    native.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    if (inputs.kind == AccelerationStructureKind::TopLevel) {
        native.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
        native.NumDescs = inputs.instances.count;
        if (inputs.instances.buffer.IsValid()) {
            DUCT_TRY_ASSIGN(const auto buffer,
                            registries_.buffers.Lookup(inputs.instances.buffer, "DXR instances"));
            native.InstanceDescs =
                buffer.get().resource->GetGPUVirtualAddress() + inputs.instances.offset;
        }
    } else {
        native.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        native.NumDescs = static_cast<UINT>(inputs.triangles.size());
        result.geometry.reserve(inputs.triangles.size());
        for (const auto& triangles : inputs.triangles) {
            DUCT_TRY_ASSIGN(const auto vertices,
                            registries_.buffers.Lookup(triangles.vertices, "DXR vertices"));
            DUCT_TRY_ASSIGN(const auto indices,
                            registries_.buffers.Lookup(triangles.indices, "DXR indices"));
            D3D12_RAYTRACING_GEOMETRY_DESC geometry{};
            geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
            geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
            geometry.Triangles.VertexBuffer = {vertices.get().resource->GetGPUVirtualAddress() +
                                                   triangles.positionOffset,
                                               triangles.vertexStride};
            geometry.Triangles.VertexCount = triangles.vertexCount;
            geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
            geometry.Triangles.IndexBuffer =
                indices.get().resource->GetGPUVirtualAddress() + triangles.indexOffset;
            geometry.Triangles.IndexCount = triangles.indexCount;
            geometry.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
            result.geometry.push_back(geometry);
        }
    }
    return Result<DxrBuildInputs>::Ok(std::move(result));
}

auto Device::Impl::DxrBuildSizes(const DxrBuildInputs& inputs) const
    -> Result<AccelerationStructureBuildSizes> {
    const auto native = inputs.Native();
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
    device_->GetRaytracingAccelerationStructurePrebuildInfo(&native, &info);
    constexpr auto alignment = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT;
    if (info.ResultDataMaxSizeInBytes == 0 ||
        std::max(info.ResultDataMaxSizeInBytes, info.ScratchDataSizeInBytes) >
            std::numeric_limits<std::uint64_t>::max() - (alignment - 1)) {
        return Result<AccelerationStructureBuildSizes>::Err(
            ErrorCode::InvalidData, "D3D12 rejected acceleration structure build inputs",
            ErrorSubsystem::Rendering);
    }
    const auto align = [](std::uint64_t bytes) {
        return (bytes + alignment - 1) & ~(alignment - 1ULL);
    };
    return Result<AccelerationStructureBuildSizes>::Ok(
        {align(info.ResultDataMaxSizeInBytes), align(info.ScratchDataSizeInBytes)});
}

auto Device::QueryAccelerationStructureBuildSizes(const AccelerationStructureBuildInputs& inputs)
    const -> Result<AccelerationStructureBuildSizes> {
    if (!impl_) {
        return Result<AccelerationStructureBuildSizes>::Err(
            ErrorCode::NotInitialized, "D3D12 device not initialized", ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(const auto native, impl_->MakeDxrBuildInputs(inputs, true));
    return impl_->DxrBuildSizes(native);
}

auto Device::WriteAccelerationStructureInstances(
    BufferHandle upload, std::uint64_t offset,
    std::span<const AccelerationStructureInstance> instances) -> Result<void> {
    if (!impl_ || !GetFeatureProfile().supportsInlineRayQuery) {
        return Result<void>::Err(ErrorCode::InvalidData, "D3D12 inline ray query is unavailable",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(const auto buffer, GetBufferInfo(upload));
    if (offset % kAccelerationStructureInstanceAlignment != 0 || offset > buffer.size ||
        instances.size() > (buffer.size - offset) / kAccelerationStructureInstanceBytes ||
        instances.size() > GetFeatureProfile().limits.maxAccelerationStructureInstanceCount ||
        buffer.memoryUsage != MemoryUsage::CpuToGpu ||
        !HasAnyFlag(buffer.usage, BufferUsage::AccelerationStructureBuildInput)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Invalid D3D12 AS instance upload range",
                                 ErrorSubsystem::Rendering);
    }
    if (instances.empty())
        return Result<void>::Ok();
    static_assert(sizeof(D3D12_RAYTRACING_INSTANCE_DESC) == kAccelerationStructureInstanceBytes);
    std::vector<D3D12_RAYTRACING_INSTANCE_DESC> native;
    native.reserve(instances.size());
    for (const auto& instance : instances) {
        DUCT_TRY(Validate(instance));
        DUCT_TRY_ASSIGN(const auto blas, impl_->registries_.accelerationStructures.Lookup(
                                             instance.blas, "DXR instance BLAS"));
        if (blas.get().info.kind != AccelerationStructureKind::BottomLevel) {
            return Result<void>::Err(ErrorCode::InvalidData, "DXR instance must reference a BLAS",
                                     ErrorSubsystem::Rendering);
        }
        D3D12_RAYTRACING_INSTANCE_DESC entry{};
        for (std::size_t row = 0; row < 3; ++row)
            for (std::size_t col = 0; col < 4; ++col)
                entry.Transform[row][col] = instance.objectToBake[4 * row + col];
        entry.InstanceID = instance.instanceCustomIndex;
        entry.InstanceMask = instance.mask;
        entry.Flags = static_cast<UINT>(instance.flags);
        entry.AccelerationStructure = blas.get().storage.resource->GetGPUVirtualAddress();
        native.push_back(entry);
    }
    return WriteBuffer(upload, offset, std::as_bytes(std::span{native}));
}

auto Device::CreateAccelerationStructure(const AccelerationStructureDesc& desc)
    -> Result<AccelerationStructureHandle> {
    DUCT_TRY(Validate(desc));
    if (!impl_ || !GetFeatureProfile().supportsInlineRayQuery ||
        desc.sizeBytes % D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT != 0) {
        return Result<AccelerationStructureHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 requires inline ray query and a 256-byte aligned AS size",
            ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto native, MakeBufferResourceDesc(
                                     {.size = desc.sizeBytes, .usage = BufferUsage::Storage}));
    DUCT_TRY_ASSIGN(auto storage,
                    impl_->gpuAllocator_.CreateCommittedResource(
                        {.size = desc.sizeBytes, .debugName = desc.debugName}, native,
                        D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, nullptr));
    const auto handle = impl_->registries_.accelerationStructures.Allocate(
        desc.debugName, NextAccelerationStructureGeneration());
    auto& record =
        impl_->registries_.accelerationStructures.Lookup(handle, "Create AS").Unwrap().get();
    record.info = {desc.kind, desc.sizeBytes, desc.buildFlags, desc.memoryDomain};
    record.storage = std::move(storage);
    return Result<AccelerationStructureHandle>::Ok(handle);
}

void Device::DestroyAccelerationStructure(AccelerationStructureHandle handle) noexcept {
    if (!impl_)
        return;
    auto lookup = impl_->registries_.accelerationStructures.Lookup(handle, "Destroy AS");
    if (lookup.IsErr())
        return;
    auto& record = lookup.Unwrap().get();
    if (!record.lastUseFrontier.IsEmpty() && !IsFrontierRetired(record.lastUseFrontier)) {
        const auto retired = impl_->registries_.accelerationStructures.Retire(
            handle, record.lastUseFrontier, "Destroy AS");
        if (retired.IsErr())
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retired.GetError());
        return;
    }
    impl_->gpuAllocator_.Release(record.storage);
    impl_->registries_.accelerationStructures.Destroy(handle);
}

auto Device::GetAccelerationStructureInfo(AccelerationStructureHandle handle) const
    -> Result<AccelerationStructureInfo> {
    if (!impl_) {
        return Result<AccelerationStructureInfo>::Err(
            ErrorCode::NotInitialized,
            "D3D12 GetAccelerationStructureInfo requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    return impl_->registries_.accelerationStructures.Lookup(handle, "GetAccelerationStructureInfo")
        .Map([&](auto slot) { return slot.get().info; });
}

} // namespace duct::rhi::d3d12
