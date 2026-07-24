#include "d3d12_device_internal.h"
#include "d3d12_device_resource_util.h"
#include "d3d12_device_util.h"
#include "d3d12_resource_state.h"

#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <limits>
#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

using namespace device_detail;

void D3D12Device::Impl::ReleaseBufferResources(D3D12BufferRecord& record) noexcept {
    record.resource.Reset();
    if (record.allocation.IsValid()) {
        gpuAllocator_.Release(record.allocation);
    }
    if (record.backingBlock.IsValid()) {
        auto backing =
            registries_.backingBlocks.Lookup(record.backingBlock, "ReleaseBuffer backing");
        if (backing.IsOk()) {
            D3D12BackingBlockRecord& backingRecord = backing.Unwrap().get();
            auto release =
                ReleaseD3D12PlacedResourceBackingReference(backingRecord, "ReleaseBuffer backing");
            if (release.IsErr()) {
                DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, release.GetError());
                DUCT_ASSERT(false, "D3D12 placed resource backing live count invariant violated");
            }
        } else {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, backing.GetError());
            DUCT_ASSERT(false, "D3D12 placed resource backing lookup invariant violated");
        }
        record.backingBlock.Reset();
    }
}

void D3D12Device::Impl::ReleaseTextureResources(D3D12TextureRecord& record) noexcept {
    record.rtvHeap.Reset();
    record.dsvHeap.Reset();
    record.hasRtv = false;
    record.hasDsv = false;
    record.resource.Reset();
    if (record.allocation.IsValid()) {
        gpuAllocator_.Release(record.allocation);
    }
    if (record.backingBlock.IsValid()) {
        auto backing =
            registries_.backingBlocks.Lookup(record.backingBlock, "ReleaseTexture backing");
        if (backing.IsOk()) {
            D3D12BackingBlockRecord& backingRecord = backing.Unwrap().get();
            auto release =
                ReleaseD3D12PlacedResourceBackingReference(backingRecord, "ReleaseTexture backing");
            if (release.IsErr()) {
                DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, release.GetError());
                DUCT_ASSERT(false, "D3D12 placed resource backing live count invariant violated");
            }
        } else {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, backing.GetError());
            DUCT_ASSERT(false, "D3D12 placed resource backing lookup invariant violated");
        }
        record.backingBlock.Reset();
    }
}

void D3D12Device::Impl::ReleaseCompletedResourceRetirements() noexcept {
    const GpuProgressValue completed = RefreshCompletedGpuProgress();
    if (!completed.IsValid()) {
        return;
    }
    registries_.buffers.ForEachRecord([this, completed](std::uint32_t, D3D12BufferRecord& record) {
        if (record.state == D3D12RegistryRecordState::Retired &&
            !(record.retireProgress > completed)) {
            ReleaseBufferResources(record);
        }
    });
    registries_.textures.ForEachRecord(
        [this, completed](std::uint32_t, D3D12TextureRecord& record) {
            if (record.state == D3D12RegistryRecordState::Retired &&
                !(record.retireProgress > completed)) {
                ReleaseTextureResources(record);
            }
        });
    registries_.pipelineLayouts.ForEachRecord(
        [completed](std::uint32_t, D3D12PipelineLayoutRecord& record) {
            if (record.state == D3D12RegistryRecordState::Retired &&
                !(record.retireProgress > completed)) {
                record.bindGroupLayouts.clear();
                record.pushConstantRanges.clear();
                record.rootSignature = D3D12RootSignature{};
                record.rootSignaturePlan = D3D12RootSignaturePlan{};
            }
        });
    registries_.graphicsPipelines.ForEachRecord(
        [completed](std::uint32_t, D3D12GraphicsPipelineRecord& record) {
            if (record.state == D3D12RegistryRecordState::Retired &&
                !(record.retireProgress > completed)) {
                record.pipeline = D3D12GraphicsPipeline{};
                record.vertexShader.Reset();
                record.fragmentShader.Reset();
                record.pipelineLayout.Reset();
            }
        });
    registries_.buffers.ReleaseRetired(completed);
    registries_.textures.ReleaseRetired(completed);
    registries_.pipelineLayouts.ReleaseRetired(completed);
    registries_.graphicsPipelines.ReleaseRetired(completed);
}

[[nodiscard]] auto D3D12Device::Impl::CreateTextureAttachmentViews(D3D12TextureRecord& record)
    -> Result<void> {
    if (HasAnyFlag(record.info.usage, TextureUsage::ColorAttachment)) {
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heapDesc.NumDescriptors = 1;
        HRESULT result =
            device_->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(record.rtvHeap.GetAddressOf()));
        if (FAILED(result)) {
            return Result<void>::Err(MakeD3D12Error(deviceLostTracker_,
                                                    "ID3D12Device::CreateDescriptorHeap(RTV)",
                                                    result, device_.Get()));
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
            return Result<void>::Err(MakeD3D12Error(deviceLostTracker_,
                                                    "ID3D12Device::CreateDescriptorHeap(DSV)",
                                                    result, device_.Get()));
        }
        record.dsv = record.dsvHeap->GetCPUDescriptorHandleForHeapStart();
        record.readOnlyDsv = record.dsv;
        record.readOnlyDsv.ptr +=
            device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

        D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = ToD3D12CopyFormat(record.info.format);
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

auto D3D12Device::CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized,
                                         "D3D12 CreateBuffer requires an initialized device",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("CreateBuffer"),
                                         duct::ErrorSubsystem::Rendering);
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<BufferHandle>::Err(std::move(validation).TakeError());
    }

    auto createInfo = MakeD3D12BufferAllocationCreateInfo(desc);
    if (createInfo.IsErr()) {
        return Result<BufferHandle>::Err(std::move(createInfo).TakeError());
    }
    auto resourceDesc = MakeD3D12BufferResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<BufferHandle>::Err(std::move(resourceDesc).TakeError());
    }

    const D3D12_RESOURCE_STATES nativeInitialState = InitialBufferState(desc);
    auto resource = impl_->gpuAllocator_.CreateCommittedResource(
        createInfo.Unwrap(), resourceDesc.Unwrap(), nativeInitialState, nullptr);
    if (resource.IsErr()) {
        return Result<BufferHandle>::Err(std::move(resource).TakeError());
    }
    D3D12GpuResourceAllocation allocation = std::move(resource).Unwrap();

    const BufferHandle handle = impl_->registries_.buffers.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.buffers.Lookup(handle, "CreateBuffer");
    if (recordResult.IsErr()) {
        impl_->gpuAllocator_.Release(allocation);
        impl_->registries_.buffers.Destroy(handle);
        return Result<BufferHandle>::Err(std::move(recordResult).TakeError());
    }
    D3D12BufferRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(allocation.resource);
    record.allocation = std::move(allocation.allocation);
    record.desc = desc;
    record.info = MakeBufferInfo(desc);
    record.debugName = D3D12DebugName(desc.debugName);
    record.currentState = ResourceState::Common;
    record.nativeState = nativeInitialState;
    return Result<BufferHandle>::Ok(handle);
}

void D3D12Device::DestroyBuffer(BufferHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->IsFrameInProgress()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "DestroyBuffer rejected while a D3D12 frame is active");
        return;
    }
    auto recordResult = impl_->registries_.buffers.Lookup(handle, "DestroyBuffer");
    if (recordResult.IsErr()) {
        return;
    }
    D3D12BufferRecord& record = recordResult.Unwrap().get();
    if (record.lastUseProgress.IsValid()) {
        auto retire =
            impl_->registries_.buffers.Retire(handle, record.lastUseProgress, "DestroyBuffer");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        impl_->ReleaseCompletedRetirements();
        return;
    }
    impl_->ReleaseBufferResources(record);
    impl_->registries_.buffers.Destroy(handle);
}

auto D3D12Device::GetPlacedBufferRequirements(const BufferDesc& desc, GpuMemoryDomain domain) const
    -> Result<RhiPlacedResourceRequirements> {
    if (!impl_ || !impl_->device_) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized,
            "D3D12 GetPlacedBufferRequirements requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetPlacedBufferRequirements"),
            duct::ErrorSubsystem::Rendering);
    }
    if (HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable) &&
        !impl_->featureProfile_.supportsBufferDeviceAddress) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::InvalidData,
            "D3D12 GetPlacedBufferRequirements: DeviceAddressable usage requires buffer device "
            "address support",
            duct::ErrorSubsystem::Rendering);
    }

    auto resourceDesc = MakeD3D12BufferResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(resourceDesc).TakeError());
    }
    const D3D12_RESOURCE_DESC nativeDesc = std::move(resourceDesc).Unwrap();
    const D3D12_RESOURCE_ALLOCATION_INFO allocationInfo =
        impl_->device_->GetResourceAllocationInfo(0, 1, &nativeDesc);
    auto allocationValidation =
        ValidateD3D12ResourceAllocationInfo(allocationInfo, "GetPlacedBufferRequirements");
    if (allocationValidation.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(
            std::move(allocationValidation).TakeError());
    }
    auto compatibilityMask =
        D3D12PlacedResourceCompatibilityMask(RhiPlacedResourceKind::Buffer, domain, nativeDesc);
    if (compatibilityMask.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(compatibilityMask).TakeError());
    }
    return MakeD3D12PlacedRequirements(allocationInfo, RhiPlacedResourceKind::Buffer, domain,
                                       compatibilityMask.Unwrap(),
                                       impl_->featureProfile_.limits.backingBlockAlignment);
}

auto D3D12Device::GetPlacedTextureRequirements(const TextureDesc& desc,
                                               GpuMemoryDomain domain) const
    -> Result<RhiPlacedResourceRequirements> {
    if (!impl_ || !impl_->device_) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized,
            "D3D12 GetPlacedTextureRequirements requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetPlacedTextureRequirements"),
            duct::ErrorSubsystem::Rendering);
    }

    auto resourceDesc = MakeD3D12TextureResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(resourceDesc).TakeError());
    }
    const D3D12_RESOURCE_DESC nativeDesc = std::move(resourceDesc).Unwrap();
    const D3D12_RESOURCE_ALLOCATION_INFO allocationInfo =
        impl_->device_->GetResourceAllocationInfo(0, 1, &nativeDesc);
    auto allocationValidation =
        ValidateD3D12ResourceAllocationInfo(allocationInfo, "GetPlacedTextureRequirements");
    if (allocationValidation.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(
            std::move(allocationValidation).TakeError());
    }
    auto compatibilityMask =
        D3D12PlacedResourceCompatibilityMask(RhiPlacedResourceKind::Texture, domain, nativeDesc);
    if (compatibilityMask.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(compatibilityMask).TakeError());
    }
    return MakeD3D12PlacedRequirements(allocationInfo, RhiPlacedResourceKind::Texture, domain,
                                       compatibilityMask.Unwrap(),
                                       impl_->featureProfile_.limits.backingBlockAlignment);
}

auto D3D12Device::MergePlacedRequirements(
    std::span<const RhiPlacedResourceRequirements> requirements) const
    -> Result<RhiMergedBackingRequirement> {
    if (!impl_ || !impl_->device_) {
        return Result<RhiMergedBackingRequirement>::Err(
            ErrorCode::NotInitialized,
            "D3D12 MergePlacedRequirements requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<RhiMergedBackingRequirement>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("MergePlacedRequirements"),
            duct::ErrorSubsystem::Rendering);
    }
    if (requirements.empty()) {
        return Result<RhiMergedBackingRequirement>::Err(
            ErrorCode::InvalidData, "MergePlacedRequirements: requirements must not be empty",
            duct::ErrorSubsystem::Rendering);
    }

    // Common-field compatibility: every member must share resource kind, domain, coherency and
    // budget class.
    const auto& first = requirements.front();
    auto firstValidation = Validate(first);
    if (firstValidation.IsErr()) {
        return duct::PropagateError(std::move(firstValidation).TakeError(),
                                    "MergePlacedRequirements: member[0] is invalid");
    }
    const RhiPlacedResourceKind kind = first.resourceKind;
    const GpuMemoryDomain domain = first.domain;
    const GpuMappingCoherency coherency = first.mappingCoherency;
    const GpuMemoryBudgetClass budgetClass = first.budgetClass;

    // D3D12 mask is a synthetic single-bit domain/family key
    // (1u << (domain * kD3D12PlacedResourceFamilyCount + family)). All members must report the
    // exact same key — a pairwise `& != 0` check is meaningless for single-bit keys and must not
    // be used. Mismatched keys means different domain or family (Tier-1 forbids cross-family
    // heap sharing), so the group is rejected and the planner must split it.
    const std::uint32_t mergedMask = first.memoryCompatibilityMask;
    std::uint64_t mergedSize = first.requiredAllocationSize;
    std::uint64_t mergedAlignment = first.requiredAllocationAlignment;
    std::uint64_t mergedBackingAlignment = first.backingBlockAlignment;

    for (std::size_t i = 1; i < requirements.size(); ++i) {
        const auto& member = requirements[i];
        auto memberValidation = Validate(member);
        if (memberValidation.IsErr()) {
            return duct::PropagateError(std::move(memberValidation).TakeError(),
                                        "MergePlacedRequirements: member[" + std::to_string(i) +
                                            "] is invalid");
        }
        if (member.resourceKind != kind) {
            return Result<RhiMergedBackingRequirement>::Ok(RhiMergedBackingRequirement{
                .compatible = false,
                .rejectionReason = "MergePlacedRequirements: mixed resource kinds cannot share a "
                                   "backing block",
            });
        }
        if (member.domain != domain || member.mappingCoherency != coherency ||
            member.budgetClass != budgetClass) {
            return Result<RhiMergedBackingRequirement>::Ok(RhiMergedBackingRequirement{
                .compatible = false,
                .rejectionReason = "MergePlacedRequirements: domain/coherency/budget class "
                                   "mismatch",
            });
        }
        if (member.memoryCompatibilityMask != mergedMask) {
            return Result<RhiMergedBackingRequirement>::Ok(RhiMergedBackingRequirement{
                .compatible = false,
                .rejectionReason = "MergePlacedRequirements: D3D12 domain/family key mismatch",
            });
        }
        mergedSize = (std::max)(mergedSize, member.requiredAllocationSize);
        mergedAlignment = (std::max)(mergedAlignment, member.requiredAllocationAlignment);
        mergedBackingAlignment = (std::max)(mergedBackingAlignment, member.backingBlockAlignment);
    }

    RhiMergedBackingRequirement merged{
        .compatible = true,
        .resourceKind = kind,
        .requiredAllocationSize = mergedSize,
        .requiredAllocationAlignment = mergedAlignment,
        .memoryCompatibilityMask = mergedMask,
        .backingBlockAlignment = mergedBackingAlignment,
        .domain = domain,
        .mappingCoherency = coherency,
        .budgetClass = budgetClass,
        .memberCount = requirements.size(),
    };
    auto mergedValidation = Validate(merged);
    if (mergedValidation.IsErr()) {
        return Result<RhiMergedBackingRequirement>::Err(std::move(mergedValidation).TakeError());
    }
    return Result<RhiMergedBackingRequirement>::Ok(merged);
}

auto D3D12Device::AllocateBackingBlock(const RhiBackingBlockDesc& desc)
    -> Result<RhiBackingBlockHandle> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<RhiBackingBlockHandle>::Err(std::move(validation).TakeError());
    }
    if (!impl_ || !impl_->gpuAllocator_.IsInitialized()) {
        return Result<RhiBackingBlockHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 AllocateBackingBlock requires initialized backend-private D3D12MA allocator",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<RhiBackingBlockHandle>::Err(ErrorCode::DeviceLost,
                                                  impl_->DeviceLostMessage("AllocateBackingBlock"),
                                                  duct::ErrorSubsystem::Rendering);
    }
    auto allocation = impl_->gpuAllocator_.AllocateBackingBlock(desc);
    if (allocation.IsErr()) {
        return Result<RhiBackingBlockHandle>::Err(std::move(allocation).TakeError());
    }
    D3D12GpuAllocation backingAllocation = std::move(allocation).Unwrap();

    const RhiBackingBlockHandle handle = impl_->registries_.backingBlocks.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.backingBlocks.Lookup(handle, "AllocateBackingBlock");
    if (recordResult.IsErr()) {
        impl_->gpuAllocator_.Release(backingAllocation);
        impl_->registries_.backingBlocks.Destroy(handle);
        return Result<RhiBackingBlockHandle>::Err(std::move(recordResult).TakeError());
    }
    D3D12BackingBlockRecord& record = recordResult.Unwrap().get();
    record.allocation = std::move(backingAllocation);
    record.desc = desc;
    record.debugName = D3D12DebugName(desc.debugName);
    return Result<RhiBackingBlockHandle>::Ok(handle);
}

void D3D12Device::ReleaseBackingBlock(RhiBackingBlockHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    auto recordResult = impl_->registries_.backingBlocks.Lookup(handle, "ReleaseBackingBlock");
    if (recordResult.IsErr()) {
        return;
    }
    D3D12BackingBlockRecord& record = recordResult.Unwrap().get();
    if (record.livePlacedResourceCount != 0) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "ReleaseBackingBlock rejected backing block with %u live placed resources: "
                       "name=%s",
                       record.livePlacedResourceCount,
                       record.debugName.empty() ? "(unnamed)" : record.debugName.c_str());
        return;
    }
    impl_->gpuAllocator_.Release(record.allocation);
    impl_->registries_.backingBlocks.Destroy(handle);
}

auto D3D12Device::CreatePlacedBuffer(const RhiPlacedBufferDesc& desc) -> Result<BufferHandle> {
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
    D3D12BackingBlockRecord& backing = backingResult.Unwrap().get();
    auto validation = Validate(desc, backing.desc);
    if (validation.IsErr()) {
        return Result<BufferHandle>::Err(std::move(validation).TakeError());
    }
    auto requirements = GetPlacedBufferRequirements(desc.buffer, backing.desc.domain);
    if (requirements.IsErr()) {
        return Result<BufferHandle>::Err(std::move(requirements).TakeError());
    }
    auto requirementValidation = ValidatePlacedAllocationRequirements(
        desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
        requirements.Unwrap(), RhiPlacedResourceKind::Buffer, "D3D12 CreatePlacedBuffer");
    if (requirementValidation.IsErr()) {
        return Result<BufferHandle>::Err(std::move(requirementValidation).TakeError());
    }
    auto resourceDesc = MakeD3D12BufferResourceDesc(desc.buffer);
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
    D3D12BufferRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(placed).Unwrap();
    record.desc = desc.buffer;
    record.info = MakeBufferInfo(desc.buffer);
    record.debugName = D3D12DebugName(desc.buffer.debugName);
    record.backingBlock = desc.backingBlock;
    record.currentState = desc.initialState;
    record.nativeState = nativeState;
    ++backing.livePlacedResourceCount;
    return Result<BufferHandle>::Ok(handle);
}

auto D3D12Device::CreatePlacedTexture(const RhiPlacedTextureDesc& desc) -> Result<TextureHandle> {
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
    auto backingResult =
        impl_->registries_.backingBlocks.Lookup(desc.backingBlock, "CreatePlacedTexture");
    if (backingResult.IsErr()) {
        return Result<TextureHandle>::Err(std::move(backingResult).TakeError());
    }
    D3D12BackingBlockRecord& backing = backingResult.Unwrap().get();
    auto validation = Validate(desc, backing.desc);
    if (validation.IsErr()) {
        return Result<TextureHandle>::Err(std::move(validation).TakeError());
    }
    auto requirements = GetPlacedTextureRequirements(desc.texture, backing.desc.domain);
    if (requirements.IsErr()) {
        return Result<TextureHandle>::Err(std::move(requirements).TakeError());
    }
    auto requirementValidation = ValidatePlacedAllocationRequirements(
        desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
        requirements.Unwrap(), RhiPlacedResourceKind::Texture, "D3D12 CreatePlacedTexture");
    if (requirementValidation.IsErr()) {
        return Result<TextureHandle>::Err(std::move(requirementValidation).TakeError());
    }
    auto resourceDesc = MakeD3D12TextureResourceDesc(desc.texture);
    if (resourceDesc.IsErr()) {
        return Result<TextureHandle>::Err(std::move(resourceDesc).TakeError());
    }
    auto optimizedClearValue = MakeD3D12OptimizedClearValue(desc.texture);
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
    D3D12TextureRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(placed).Unwrap();
    record.desc = desc.texture;
    record.info = MakeTextureInfo(desc.texture);
    record.debugName = D3D12DebugName(desc.texture.debugName);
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

auto D3D12Device::GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> {
    if (!impl_) {
        return Result<BufferInfo>::Err(ErrorCode::NotInitialized,
                                       "D3D12 GetBufferInfo requires an initialized device",
                                       duct::ErrorSubsystem::Rendering);
    }
    auto record = impl_->registries_.buffers.Lookup(handle, "GetBufferInfo");
    if (record.IsErr()) {
        return Result<BufferInfo>::Err(std::move(record).TakeError());
    }
    return Result<BufferInfo>::Ok(record.Unwrap().get().info);
}

auto D3D12Device::WriteBuffer(BufferHandle handle, std::uint64_t offset,
                              std::span<const std::byte> data) -> Result<void> {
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
    D3D12BufferRecord& record = recordResult.Unwrap().get();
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

    D3D12_RANGE readRange{0, 0};
    void* mapped = nullptr;
    HRESULT result = record.resource->Map(0, &readRange, &mapped);
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error(impl_->deviceLostTracker_,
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

auto D3D12Device::CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                             std::uint64_t dstOffset, std::uint64_t size) -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 CopyBuffer requires an initialized device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("CopyBuffer"),
                                 duct::ErrorSubsystem::Rendering);
    }
    auto frameGuard = RequireNoActiveFrame(impl_->IsFrameInProgress(), "CopyBuffer");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }

    auto srcRecordResult = impl_->registries_.buffers.Lookup(src, "CopyBuffer src");
    if (srcRecordResult.IsErr()) {
        return duct::PropagateError(std::move(srcRecordResult).TakeError(), "CopyBuffer");
    }
    auto dstRecordResult = impl_->registries_.buffers.Lookup(dst, "CopyBuffer dst");
    if (dstRecordResult.IsErr()) {
        return duct::PropagateError(std::move(dstRecordResult).TakeError(), "CopyBuffer");
    }
    D3D12BufferRecord& srcRecord = srcRecordResult.Unwrap().get();
    D3D12BufferRecord& dstRecord = dstRecordResult.Unwrap().get();
    if (!HasAnyFlag(srcRecord.desc.usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: src buffer must have TransferSrc usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!HasAnyFlag(dstRecord.desc.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: dst buffer must have TransferDst usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (srcRecord.desc.memoryUsage == MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: readback buffers cannot be D3D12 copy sources",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (dstRecord.desc.memoryUsage == MemoryUsage::CpuToGpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: upload buffers cannot be D3D12 copy destinations",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto srcRange = CheckedRange(srcOffset, size, srcRecord.desc.size, "CopyBuffer", "src");
    if (srcRange.IsErr()) {
        return srcRange;
    }
    auto dstRange = CheckedRange(dstOffset, size, dstRecord.desc.size, "CopyBuffer", "dst");
    if (dstRange.IsErr()) {
        return dstRange;
    }
    if (src.index == dst.index && src.generation == dst.generation) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: same-buffer copies are unsupported by the blocking "
                                 "D3D12 helper",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto commandResult = impl_->BeginInternalCopyCommandList("CopyBuffer");
    if (commandResult.IsErr()) {
        return Result<void>::Err(std::move(commandResult).TakeError());
    }
    auto command = std::move(commandResult).Unwrap();
    std::vector<D3D12_RESOURCE_BARRIER> beforeBarriers;
    std::vector<D3D12_RESOURCE_BARRIER> afterBarriers;
    if (srcRecord.desc.memoryUsage == MemoryUsage::GpuOnly) {
        AddTransitionBarrier(beforeBarriers, srcRecord.resource.Get(), srcRecord.nativeState,
                             D3D12_RESOURCE_STATE_COPY_SOURCE);
        AddTransitionBarrier(afterBarriers, srcRecord.resource.Get(),
                             D3D12_RESOURCE_STATE_COPY_SOURCE, srcRecord.nativeState);
    }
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
    command.commandList->CopyBufferRegion(dstRecord.resource.Get(), dstOffset,
                                          srcRecord.resource.Get(), srcOffset, size);
    if (!afterBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(afterBarriers.size()),
                                             afterBarriers.data());
    }
    return impl_->SubmitAndWaitInternalCopy(command, "CopyBuffer");
}

auto D3D12Device::CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                                      const BufferTextureCopyRegion& region) -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 CopyBufferToTexture requires an initialized device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("CopyBufferToTexture"),
                                 duct::ErrorSubsystem::Rendering);
    }
    auto frameGuard = RequireNoActiveFrame(impl_->IsFrameInProgress(), "CopyBufferToTexture");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }

    auto srcRecordResult = impl_->registries_.buffers.Lookup(src, "CopyBufferToTexture src");
    if (srcRecordResult.IsErr()) {
        return duct::PropagateError(std::move(srcRecordResult).TakeError(), "CopyBufferToTexture");
    }
    auto dstRecordResult = impl_->registries_.textures.Lookup(dst, "CopyBufferToTexture dst");
    if (dstRecordResult.IsErr()) {
        return duct::PropagateError(std::move(dstRecordResult).TakeError(), "CopyBufferToTexture");
    }
    D3D12BufferRecord& srcRecord = srcRecordResult.Unwrap().get();
    D3D12TextureRecord& dstRecord = dstRecordResult.Unwrap().get();
    if (!HasAnyFlag(srcRecord.desc.usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: src buffer must have TransferSrc usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (srcRecord.desc.memoryUsage == MemoryUsage::GpuToCpu) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyBufferToTexture: readback buffers cannot be D3D12 copy sources",
            duct::ErrorSubsystem::Rendering);
    }
    if (!HasAnyFlag(dstRecord.desc.usage, TextureUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: dst texture must have TransferDst usage",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto bppResult = ValidateTextureCopyRegion(dstRecord.desc, region, "CopyBufferToTexture");
    if (bppResult.IsErr()) {
        return Result<void>::Err(std::move(bppResult).TakeError());
    }
    auto footprintResult = BuildD3D12CopyFootprint(
        dstRecord.desc.format, region.width, region.height, region.bufferRowLength,
        region.bufferOffset, bppResult.Unwrap(), "CopyBufferToTexture");
    if (footprintResult.IsErr()) {
        return Result<void>::Err(std::move(footprintResult).TakeError());
    }
    const D3D12CopyFootprint footprint = footprintResult.Unwrap();
    auto srcRange = CheckedRange(region.bufferOffset, footprint.requiredBytes, srcRecord.desc.size,
                                 "CopyBufferToTexture", "source");
    if (srcRange.IsErr()) {
        return srcRange;
    }

    auto commandResult = impl_->BeginInternalCopyCommandList("CopyBufferToTexture");
    if (commandResult.IsErr()) {
        return Result<void>::Err(std::move(commandResult).TakeError());
    }
    auto command = std::move(commandResult).Unwrap();
    std::vector<D3D12_RESOURCE_BARRIER> beforeBarriers;
    std::vector<D3D12_RESOURCE_BARRIER> afterBarriers;
    if (srcRecord.desc.memoryUsage == MemoryUsage::GpuOnly) {
        AddTransitionBarrier(beforeBarriers, srcRecord.resource.Get(), srcRecord.nativeState,
                             D3D12_RESOURCE_STATE_COPY_SOURCE);
        AddTransitionBarrier(afterBarriers, srcRecord.resource.Get(),
                             D3D12_RESOURCE_STATE_COPY_SOURCE, srcRecord.nativeState);
    }
    AddTransitionBarrier(beforeBarriers, dstRecord.resource.Get(), dstRecord.nativeState,
                         D3D12_RESOURCE_STATE_COPY_DEST);
    AddTransitionBarrier(afterBarriers, dstRecord.resource.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                         dstRecord.nativeState);
    if (!beforeBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(beforeBarriers.size()),
                                             beforeBarriers.data());
    }

    D3D12_TEXTURE_COPY_LOCATION srcLocation{};
    srcLocation.pResource = srcRecord.resource.Get();
    srcLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    srcLocation.PlacedFootprint = footprint.footprint;

    D3D12_TEXTURE_COPY_LOCATION dstLocation{};
    dstLocation.pResource = dstRecord.resource.Get();
    dstLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dstLocation.SubresourceIndex = SubresourceIndex(dstRecord.desc, region.subresource);

    command.commandList->CopyTextureRegion(&dstLocation, region.offsetX, region.offsetY,
                                           region.offsetZ, &srcLocation, nullptr);
    if (!afterBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(afterBarriers.size()),
                                             afterBarriers.data());
    }
    return impl_->SubmitAndWaitInternalCopy(command, "CopyBufferToTexture");
}

auto D3D12Device::ReadBuffer(BufferHandle handle, std::uint64_t offset, std::span<std::byte> dst)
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
    D3D12BufferRecord& record = recordResult.Unwrap().get();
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
        impl_->ReleaseCompletedRetirements();
    }

    const D3D12_RANGE readRange{
        static_cast<SIZE_T>(offset),
        static_cast<SIZE_T>(offset + static_cast<std::uint64_t>(dst.size())),
    };
    void* mapped = nullptr;
    HRESULT result = record.resource->Map(0, &readRange, &mapped);
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error(impl_->deviceLostTracker_,
                                                "ID3D12Resource::Map(ReadBuffer)", result,
                                                impl_->device_.Get()));
    }
    const auto* mappedBytes = static_cast<const std::byte*>(mapped) + offset;
    std::memcpy(dst.data(), mappedBytes, dst.size());
    const D3D12_RANGE writtenRange{0, 0};
    record.resource->Unmap(0, &writtenRange);
    return Result<void>::Ok();
}

auto D3D12Device::CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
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
    D3D12TextureRecord& srcRecord = srcRecordResult.Unwrap().get();
    D3D12BufferRecord& dstRecord = dstRecordResult.Unwrap().get();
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

    auto bppResult = ValidateTextureCopyRegion(srcRecord.desc, region, "CopyTextureToBuffer");
    if (bppResult.IsErr()) {
        return Result<void>::Err(std::move(bppResult).TakeError());
    }
    auto footprintResult = BuildD3D12CopyFootprint(
        srcRecord.desc.format, region.width, region.height, region.bufferRowLength,
        region.bufferOffset, bppResult.Unwrap(), "CopyTextureToBuffer");
    if (footprintResult.IsErr()) {
        return Result<void>::Err(std::move(footprintResult).TakeError());
    }
    const D3D12CopyFootprint footprint = footprintResult.Unwrap();
    auto dstRange = CheckedRange(region.bufferOffset, footprint.requiredBytes, dstRecord.desc.size,
                                 "CopyTextureToBuffer", "destination");
    if (dstRange.IsErr()) {
        return dstRange;
    }

    auto commandResult = impl_->BeginInternalCopyCommandList("CopyTextureToBuffer");
    if (commandResult.IsErr()) {
        return Result<void>::Err(std::move(commandResult).TakeError());
    }
    auto command = std::move(commandResult).Unwrap();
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
    dstLocation.PlacedFootprint = footprint.footprint;

    const D3D12_BOX srcBox{
        region.offsetX,
        region.offsetY,
        region.offsetZ,
        region.offsetX + region.width,
        region.offsetY + region.height,
        region.offsetZ + region.depth,
    };
    command.commandList->CopyTextureRegion(&dstLocation, 0, 0, 0, &srcLocation, &srcBox);
    if (!afterBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(afterBarriers.size()),
                                             afterBarriers.data());
    }
    return impl_->SubmitAndWaitInternalCopy(command, "CopyTextureToBuffer");
}

auto D3D12Device::CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> {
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
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<TextureHandle>::Err(std::move(validation).TakeError());
    }
    auto createInfo = MakeD3D12TextureAllocationCreateInfo(desc);
    if (createInfo.IsErr()) {
        return Result<TextureHandle>::Err(std::move(createInfo).TakeError());
    }
    auto resourceDesc = MakeD3D12TextureResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<TextureHandle>::Err(std::move(resourceDesc).TakeError());
    }
    auto optimizedClearValue = MakeD3D12OptimizedClearValue(desc);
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
    D3D12GpuResourceAllocation allocation = std::move(resource).Unwrap();

    const TextureHandle handle = impl_->registries_.textures.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.textures.Lookup(handle, "CreateTexture");
    if (recordResult.IsErr()) {
        impl_->gpuAllocator_.Release(allocation);
        impl_->registries_.textures.Destroy(handle);
        return Result<TextureHandle>::Err(std::move(recordResult).TakeError());
    }
    D3D12TextureRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(allocation.resource);
    record.allocation = std::move(allocation.allocation);
    record.desc = desc;
    record.info = MakeTextureInfo(desc);
    record.debugName = D3D12DebugName(desc.debugName);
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

void D3D12Device::DestroyTexture(TextureHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->IsFrameInProgress()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "DestroyTexture rejected while a D3D12 frame is active");
        return;
    }
    auto recordResult = impl_->registries_.textures.Lookup(handle, "DestroyTexture");
    if (recordResult.IsErr()) {
        return;
    }
    D3D12TextureRecord& record = recordResult.Unwrap().get();
    if (record.lastUseProgress.IsValid()) {
        auto retire =
            impl_->registries_.textures.Retire(handle, record.lastUseProgress, "DestroyTexture");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        impl_->ReleaseCompletedRetirements();
        return;
    }
    impl_->ReleaseTextureResources(record);
    impl_->registries_.textures.Destroy(handle);
}

auto D3D12Device::GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> {
    if (!impl_) {
        return Result<TextureInfo>::Err(ErrorCode::NotInitialized,
                                        "D3D12 GetTextureInfo requires an initialized device",
                                        duct::ErrorSubsystem::Rendering);
    }
    auto record = impl_->registries_.textures.Lookup(handle, "GetTextureInfo");
    if (record.IsErr()) {
        return Result<TextureInfo>::Err(std::move(record).TakeError());
    }
    return Result<TextureInfo>::Ok(record.Unwrap().get().info);
}

auto D3D12Device::CreateAccelerationStructure(const AccelerationStructureDesc& desc)
    -> Result<AccelerationStructureHandle> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<AccelerationStructureHandle>::Err(std::move(validation).TakeError());
    }
    return Result<AccelerationStructureHandle>::Err(
        ErrorCode::InvalidData,
        "D3D12 CreateAccelerationStructure requires native acceleration-structure allocation and "
        "DXR build ownership before storage can be created",
        duct::ErrorSubsystem::Rendering);
}

void D3D12Device::DestroyAccelerationStructure(AccelerationStructureHandle handle) noexcept {
    if (impl_) {
        impl_->registries_.accelerationStructures.Destroy(handle);
    }
}

auto D3D12Device::GetAccelerationStructureInfo(AccelerationStructureHandle handle) const
    -> Result<AccelerationStructureInfo> {
    if (!impl_) {
        return Result<AccelerationStructureInfo>::Err(
            ErrorCode::NotInitialized,
            "D3D12 GetAccelerationStructureInfo requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    auto record =
        impl_->registries_.accelerationStructures.Lookup(handle, "GetAccelerationStructureInfo");
    if (record.IsErr()) {
        return Result<AccelerationStructureInfo>::Err(std::move(record).TakeError());
    }
    return Result<AccelerationStructureInfo>::Ok(record.Unwrap().get().info);
}

} // namespace duct::rhi::d3d12
