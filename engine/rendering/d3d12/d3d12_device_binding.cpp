#include "d3d12_device_internal.h"
#include "d3d12_device_resource_util.h"
#include "d3d12_device_util.h"
#include "d3d12_pipeline.h"

#include "engine/core/log/log.h"

#include <algorithm>
#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

using namespace device_detail;

void D3D12Device::Impl::ReleaseCompletedDescriptorRetirements() noexcept {
    const GpuProgressValue completed = RefreshCompletedGpuProgress();
    if (!completed.IsValid()) {
        return;
    }
    descriptorStorage_.ReleaseCompleted(completed.value);
    registries_.bindGroups.ReleaseRetired(completed);
}

[[nodiscard]] auto D3D12Device::Impl::ReleaseDescriptor(D3D12DescriptorAllocation allocation,
                                                        GpuProgressValue lastUseProgress,
                                                        const char* operation) -> Result<void> {
    auto release = lastUseProgress.IsValid()
                       ? descriptorStorage_.Retire(allocation, lastUseProgress.value)
                       : descriptorStorage_.ReleaseUnreferenced(allocation);
    if (release.IsErr()) {
        return duct::PropagateError(
            std::move(release).TakeError(),
            std::string(operation != nullptr ? operation : "D3D12 descriptor release"));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto D3D12Device::Impl::ReleaseBindGroupDescriptors(D3D12BindGroupRecord& record,
                                                                  const char* operation)
    -> Result<void> {
    for (auto& descriptor : record.descriptors) {
        if (descriptor.hasView) {
            auto release = ReleaseDescriptor(descriptor.view, record.lastUseProgress, operation);
            if (release.IsErr()) {
                return release;
            }
            descriptor.hasView = false;
        }
        if (descriptor.hasSampler) {
            auto release = ReleaseDescriptor(descriptor.sampler, record.lastUseProgress, operation);
            if (release.IsErr()) {
                return release;
            }
            descriptor.hasSampler = false;
        }
        descriptor.bufferHandle.Reset();
        descriptor.textureHandle.Reset();
        descriptor.samplerHandle.Reset();
    }
    record.descriptors.clear();
    return Result<void>::Ok();
}

auto D3D12Device::CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<ShaderHandle>::Err(ErrorCode::NotInitialized,
                                         "D3D12 CreateShaderModule requires an initialized device",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<ShaderHandle>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("CreateShaderModule"),
                                         duct::ErrorSubsystem::Rendering);
    }

    auto moduleResult = D3D12ShaderModule::Create(desc);
    if (moduleResult.IsErr()) {
        return duct::PropagateError(std::move(moduleResult).TakeError(),
                                    "D3D12Device::CreateShaderModule");
    }

    const ShaderHandle handle = impl_->registries_.shaderModules.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.shaderModules.Lookup(handle, "CreateShaderModule");
    if (recordResult.IsErr()) {
        impl_->registries_.shaderModules.Destroy(handle);
        return Result<ShaderHandle>::Err(std::move(recordResult).TakeError());
    }

    D3D12ShaderModuleRecord& record = recordResult.Unwrap().get();
    record.debugName = D3D12DebugName(desc.debugName);
    record.stage = desc.stage;
    record.format = desc.format;
    record.module = std::move(moduleResult).Unwrap();

    return Result<ShaderHandle>::Ok(handle);
}

void D3D12Device::DestroyShaderModule(ShaderHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    auto recordResult = impl_->registries_.shaderModules.Lookup(handle, "DestroyShaderModule");
    if (recordResult.IsOk()) {
        D3D12ShaderModuleRecord& record = recordResult.Unwrap().get();
        record.module = D3D12ShaderModule{};
    }
    impl_->registries_.shaderModules.Destroy(handle);
}

auto D3D12Device::CreatePipelineLayout(const PipelineLayoutDesc& desc) -> Result<PipelineHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<PipelineHandle>::Err(
            ErrorCode::NotInitialized, "D3D12 CreatePipelineLayout requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<PipelineHandle>::Err(ErrorCode::DeviceLost,
                                           impl_->DeviceLostMessage("CreatePipelineLayout"),
                                           duct::ErrorSubsystem::Rendering);
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<PipelineHandle>::Err(std::move(validation).TakeError());
    }

    std::vector<BindGroupLayoutHandle> bindGroupLayoutHandles;
    bindGroupLayoutHandles.reserve(desc.bindGroupLayouts.size());
    std::vector<std::vector<BindGroupLayoutEntry>> layoutBindingCopies;
    layoutBindingCopies.reserve(desc.bindGroupLayouts.size());
    std::vector<BindGroupLayoutDesc> bindGroupLayoutDescs;
    bindGroupLayoutDescs.reserve(desc.bindGroupLayouts.size());

    for (BindGroupLayoutHandle layout : desc.bindGroupLayouts) {
        auto layoutRecord =
            impl_->registries_.bindGroupLayouts.Lookup(layout, "CreatePipelineLayout");
        if (layoutRecord.IsErr()) {
            return Result<PipelineHandle>::Err(std::move(layoutRecord).TakeError());
        }
        const D3D12BindGroupLayoutRecord& layoutData = layoutRecord.Unwrap().get();
        bindGroupLayoutHandles.push_back(layout);
        std::vector<BindGroupLayoutEntry>& bindingCopy =
            layoutBindingCopies.emplace_back(layoutData.bindings);
        bindGroupLayoutDescs.push_back(BindGroupLayoutDesc{
            .bindings = std::span<const BindGroupLayoutEntry>(bindingCopy),
            .debugName = layoutData.debugName.c_str(),
        });
    }

    std::vector<PushConstantRange> pushConstantRanges(desc.pushConstantRanges.begin(),
                                                      desc.pushConstantRanges.end());

    D3D12RootSignatureDesc rootSignatureDesc;
    rootSignatureDesc.bindGroupLayouts = std::span<const BindGroupLayoutDesc>(bindGroupLayoutDescs);
    rootSignatureDesc.pushConstantRanges = std::span<const PushConstantRange>(pushConstantRanges);
    rootSignatureDesc.debugName = desc.debugName;
    rootSignatureDesc.enableDebugLabels = impl_->enableDebugLabels_;

    auto rootSignatureResult = D3D12RootSignature::Create(*impl_->device_.Get(), rootSignatureDesc);
    if (rootSignatureResult.IsErr()) {
        return duct::PropagateError(std::move(rootSignatureResult).TakeError(),
                                    "D3D12Device::CreatePipelineLayout");
    }
    D3D12RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();
    D3D12RootSignaturePlan rootSignaturePlan = rootSignature.Plan();

    const PipelineHandle handle = impl_->registries_.pipelineLayouts.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.pipelineLayouts.Lookup(handle, "CreatePipelineLayout");
    if (recordResult.IsErr()) {
        impl_->registries_.pipelineLayouts.Destroy(handle);
        return Result<PipelineHandle>::Err(std::move(recordResult).TakeError());
    }

    D3D12PipelineLayoutRecord& record = recordResult.Unwrap().get();
    record.debugName = D3D12DebugName(desc.debugName);
    record.bindGroupLayouts = std::move(bindGroupLayoutHandles);
    record.pushConstantRanges = std::move(pushConstantRanges);
    record.rootSignature = std::move(rootSignature);
    record.rootSignaturePlan = std::move(rootSignaturePlan);

    return Result<PipelineHandle>::Ok(handle);
}

void D3D12Device::DestroyPipelineLayout(PipelineHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->IsFrameInProgress()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "DestroyPipelineLayout rejected while a D3D12 frame is active");
        return;
    }
    auto recordResult = impl_->registries_.pipelineLayouts.Lookup(handle, "DestroyPipelineLayout");
    if (recordResult.IsErr()) {
        return;
    }
    D3D12PipelineLayoutRecord& record = recordResult.Unwrap().get();
    if (record.lastUseProgress.IsValid()) {
        auto retire = impl_->registries_.pipelineLayouts.Retire(handle, record.lastUseProgress,
                                                                "DestroyPipelineLayout");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        impl_->ReleaseCompletedRetirements();
        return;
    }
    record.bindGroupLayouts.clear();
    record.pushConstantRanges.clear();
    record.rootSignature = D3D12RootSignature{};
    record.rootSignaturePlan = D3D12RootSignaturePlan{};
    impl_->registries_.pipelineLayouts.Destroy(handle);
}

auto D3D12Device::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
    -> Result<PipelineHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<PipelineHandle>::Err(
            ErrorCode::NotInitialized,
            "D3D12 CreateGraphicsPipeline requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<PipelineHandle>::Err(ErrorCode::DeviceLost,
                                           impl_->DeviceLostMessage("CreateGraphicsPipeline"),
                                           duct::ErrorSubsystem::Rendering);
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<PipelineHandle>::Err(std::move(validation).TakeError());
    }
    if (desc.vertexBuffers.size() > 1) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 CreateGraphicsPipeline currently supports one vertex buffer binding",
            duct::ErrorSubsystem::Rendering);
    }
    if (!desc.vertexBuffers.empty() && desc.vertexBuffers[0].binding != 0) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData, "D3D12 CreateGraphicsPipeline vertex buffer binding must be 0",
            duct::ErrorSubsystem::Rendering);
    }

    auto layoutRecord =
        impl_->registries_.pipelineLayouts.Lookup(desc.pipelineLayout, "CreateGraphicsPipeline");
    if (layoutRecord.IsErr()) {
        return Result<PipelineHandle>::Err(std::move(layoutRecord).TakeError());
    }
    auto vertexShaderRecord =
        impl_->registries_.shaderModules.Lookup(desc.vertexShader, "CreateGraphicsPipeline");
    if (vertexShaderRecord.IsErr()) {
        return Result<PipelineHandle>::Err(std::move(vertexShaderRecord).TakeError());
    }
    auto fragmentShaderRecord =
        impl_->registries_.shaderModules.Lookup(desc.fragmentShader, "CreateGraphicsPipeline");
    if (fragmentShaderRecord.IsErr()) {
        return Result<PipelineHandle>::Err(std::move(fragmentShaderRecord).TakeError());
    }

    const D3D12PipelineLayoutRecord& layoutData = layoutRecord.Unwrap().get();
    const D3D12ShaderModuleRecord& vertexShaderData = vertexShaderRecord.Unwrap().get();
    const D3D12ShaderModuleRecord& fragmentShaderData = fragmentShaderRecord.Unwrap().get();
    if (vertexShaderData.format != ShaderBytecodeFormat::Dxil ||
        !vertexShaderData.module.IsValid()) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 CreateGraphicsPipeline requires a live DXIL vertex shader module",
            duct::ErrorSubsystem::Rendering);
    }
    if (fragmentShaderData.format != ShaderBytecodeFormat::Dxil ||
        !fragmentShaderData.module.IsValid()) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 CreateGraphicsPipeline requires a live DXIL fragment shader module",
            duct::ErrorSubsystem::Rendering);
    }

    D3D12GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = &vertexShaderData.module;
    pipelineDesc.fragmentShader = &fragmentShaderData.module;
    pipelineDesc.rootSignature = &layoutData.rootSignature;
    pipelineDesc.colorAttachmentFormat = desc.colorAttachmentFormat;
    pipelineDesc.topology = desc.topology;
    pipelineDesc.vertexBuffers = desc.vertexBuffers;
    pipelineDesc.depthStencil = desc.depthStencil;
    pipelineDesc.colorBlend = desc.colorBlend;
    pipelineDesc.debugName = desc.debugName;
    pipelineDesc.enableDebugLabels = impl_->enableDebugLabels_;

    auto pipelineResult = D3D12GraphicsPipeline::Create(*impl_->device_.Get(), pipelineDesc);
    if (pipelineResult.IsErr()) {
        return duct::PropagateError(std::move(pipelineResult).TakeError(),
                                    "D3D12Device::CreateGraphicsPipeline");
    }

    const PipelineHandle handle = impl_->registries_.graphicsPipelines.Allocate(desc.debugName);
    auto recordResult =
        impl_->registries_.graphicsPipelines.Lookup(handle, "CreateGraphicsPipeline");
    if (recordResult.IsErr()) {
        impl_->registries_.graphicsPipelines.Destroy(handle);
        return Result<PipelineHandle>::Err(std::move(recordResult).TakeError());
    }

    D3D12GraphicsPipelineRecord& record = recordResult.Unwrap().get();
    record.debugName = D3D12DebugName(desc.debugName);
    record.vertexShader = desc.vertexShader;
    record.fragmentShader = desc.fragmentShader;
    record.pipelineLayout = desc.pipelineLayout;
    record.colorAttachmentFormat = desc.colorAttachmentFormat;
    record.depthAttachmentFormat = desc.depthStencil.depthAttachmentFormat;
    record.topology = desc.topology;
    record.vertexStride = desc.vertexBuffers.empty() ? 0u : desc.vertexBuffers[0].stride;
    record.pipeline = std::move(pipelineResult).Unwrap();

    return Result<PipelineHandle>::Ok(handle);
}

void D3D12Device::DestroyGraphicsPipeline(PipelineHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->IsFrameInProgress()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "DestroyGraphicsPipeline rejected while a D3D12 frame is active");
        return;
    }
    auto recordResult =
        impl_->registries_.graphicsPipelines.Lookup(handle, "DestroyGraphicsPipeline");
    if (recordResult.IsErr()) {
        return;
    }
    D3D12GraphicsPipelineRecord& record = recordResult.Unwrap().get();
    if (record.lastUseProgress.IsValid()) {
        auto retire = impl_->registries_.graphicsPipelines.Retire(handle, record.lastUseProgress,
                                                                  "DestroyGraphicsPipeline");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        impl_->ReleaseCompletedRetirements();
        return;
    }
    record.pipeline = D3D12GraphicsPipeline{};
    impl_->registries_.graphicsPipelines.Destroy(handle);
}

auto D3D12Device::CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> {
    if (!impl_) {
        return Result<SamplerHandle>::Err(ErrorCode::NotInitialized,
                                          "D3D12 CreateSampler requires an initialized device",
                                          duct::ErrorSubsystem::Rendering);
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<SamplerHandle>::Err(std::move(validation).TakeError());
    }
    auto nativeDesc = BuildD3D12SamplerDesc(desc);
    if (nativeDesc.IsErr()) {
        return Result<SamplerHandle>::Err(std::move(nativeDesc).TakeError());
    }

    const SamplerHandle handle = impl_->registries_.samplers.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.samplers.Lookup(handle, "CreateSampler");
    if (recordResult.IsErr()) {
        return Result<SamplerHandle>::Err(std::move(recordResult).TakeError());
    }
    D3D12SamplerRecord& record = recordResult.Unwrap().get();
    record.desc = desc;
    record.debugName = D3D12DebugName(desc.debugName);
    return Result<SamplerHandle>::Ok(handle);
}

void D3D12Device::DestroySampler(SamplerHandle handle) noexcept {
    if (impl_) {
        impl_->registries_.samplers.Destroy(handle);
    }
}

auto D3D12Device::CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
    -> Result<BindGroupLayoutHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<BindGroupLayoutHandle>::Err(
            ErrorCode::NotInitialized, "D3D12 CreateBindGroupLayout requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<BindGroupLayoutHandle>::Err(std::move(validation).TakeError());
    }

    const BindGroupLayoutHandle handle =
        impl_->registries_.bindGroupLayouts.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.bindGroupLayouts.Lookup(handle, "CreateBindGroupLayout");
    if (recordResult.IsErr()) {
        impl_->registries_.bindGroupLayouts.Destroy(handle);
        return Result<BindGroupLayoutHandle>::Err(std::move(recordResult).TakeError());
    }

    D3D12BindGroupLayoutRecord& record = recordResult.Unwrap().get();
    record.bindings.assign(desc.bindings.begin(), desc.bindings.end());
    return Result<BindGroupLayoutHandle>::Ok(handle);
}

void D3D12Device::DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept {
    if (impl_) {
        impl_->registries_.bindGroupLayouts.Destroy(handle);
    }
}

auto D3D12Device::AllocateBindGroup(BindGroupLayoutHandle layout) -> Result<BindGroupHandle> {
    if (!impl_) {
        return Result<BindGroupHandle>::Err(
            ErrorCode::NotInitialized, "D3D12 AllocateBindGroup requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BindGroupHandle>::Err(ErrorCode::DeviceLost,
                                            impl_->DeviceLostMessage("AllocateBindGroup"),
                                            duct::ErrorSubsystem::Rendering);
    }
    auto layoutRecord = impl_->registries_.bindGroupLayouts.Lookup(layout, "AllocateBindGroup");
    if (layoutRecord.IsErr()) {
        return Result<BindGroupHandle>::Err(std::move(layoutRecord).TakeError());
    }
    const D3D12BindGroupLayoutRecord& layoutData = layoutRecord.Unwrap().get();
    const BindGroupHandle handle =
        impl_->registries_.bindGroups.Allocate(layoutData.debugName.c_str());
    auto bindGroupRecord = impl_->registries_.bindGroups.Lookup(handle, "AllocateBindGroup");
    if (bindGroupRecord.IsErr()) {
        impl_->registries_.bindGroups.Destroy(handle);
        return Result<BindGroupHandle>::Err(std::move(bindGroupRecord).TakeError());
    }

    D3D12BindGroupRecord& record = bindGroupRecord.Unwrap().get();
    record.layout = layout;
    record.descriptors.reserve(layoutData.bindings.size());

    auto failAllocation = [&](Error error) -> Result<BindGroupHandle> {
        auto release = impl_->ReleaseBindGroupDescriptors(record, "AllocateBindGroup rollback");
        impl_->registries_.bindGroups.Destroy(handle);
        if (release.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(release).TakeError().WithContext("AllocateBindGroup rollback failed"));
        }
        return Result<BindGroupHandle>::Err(std::move(error));
    };

    for (const BindGroupLayoutEntry& binding : layoutData.bindings) {
        D3D12BindGroupRecord::DescriptorSlot slot;
        slot.binding = binding.binding;
        slot.type = binding.type;

        auto allocateView = [&]() -> Result<void> {
            auto allocation = impl_->descriptorStorage_.Allocate(D3D12DescriptorHeapKind::View);
            if (allocation.IsErr()) {
                return Result<void>::Err(std::move(allocation)
                                             .TakeError()
                                             .WithContext("D3D12 AllocateBindGroup binding=" +
                                                          std::to_string(binding.binding) +
                                                          " view descriptor allocation failed"));
            }
            slot.view = allocation.Unwrap();
            slot.hasView = true;
            return Result<void>::Ok();
        };

        auto allocateSampler = [&]() -> Result<void> {
            auto allocation = impl_->descriptorStorage_.Allocate(D3D12DescriptorHeapKind::Sampler);
            if (allocation.IsErr()) {
                return Result<void>::Err(std::move(allocation)
                                             .TakeError()
                                             .WithContext("D3D12 AllocateBindGroup binding=" +
                                                          std::to_string(binding.binding) +
                                                          " sampler descriptor allocation failed"));
            }
            slot.sampler = allocation.Unwrap();
            slot.hasSampler = true;
            return Result<void>::Ok();
        };

        switch (binding.type) {
        case BindingType::UniformBuffer: {
            auto allocation = allocateView();
            if (allocation.IsErr()) {
                return failAllocation(std::move(allocation).TakeError());
            }
            break;
        }
        case BindingType::CombinedImageSampler: {
            auto viewAllocation = allocateView();
            if (viewAllocation.IsErr()) {
                return failAllocation(std::move(viewAllocation).TakeError());
            }
            auto samplerAllocation = allocateSampler();
            if (samplerAllocation.IsErr()) {
                if (slot.hasView) {
                    auto release = impl_->ReleaseDescriptor(
                        slot.view, {}, "AllocateBindGroup partial combined image sampler rollback");
                    if (release.IsErr()) {
                        auto error = std::move(samplerAllocation).TakeError();
                        error =
                            std::move(error).WithRelated(std::move(release).TakeError().WithContext(
                                "Partial combined image sampler rollback failed"));
                        return failAllocation(std::move(error));
                    }
                    slot.hasView = false;
                }
                return failAllocation(std::move(samplerAllocation).TakeError());
            }
            break;
        }
        }

        record.descriptors.push_back(slot);
    }

    return Result<BindGroupHandle>::Ok(handle);
}

void D3D12Device::FreeBindGroup(BindGroupHandle set) noexcept {
    if (!impl_) {
        return;
    }
    auto recordResult = impl_->registries_.bindGroups.Lookup(set, "FreeBindGroup");
    if (recordResult.IsErr()) {
        return;
    }

    D3D12BindGroupRecord& record = recordResult.Unwrap().get();
    if (impl_->IsFrameInProgress()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "FreeBindGroup rejected while a D3D12 frame is active; retire bind groups "
                       "after submitted GPU progress is known");
        return;
    }

    auto release = impl_->ReleaseBindGroupDescriptors(record, "FreeBindGroup");
    if (release.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, release.GetError());
        return;
    }

    if (record.lastUseProgress.IsValid()) {
        auto retire =
            impl_->registries_.bindGroups.Retire(set, record.lastUseProgress, "FreeBindGroup");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
            return;
        }
        impl_->ReleaseCompletedRetirements();
        return;
    }
    impl_->registries_.bindGroups.Destroy(set);
}

auto D3D12Device::UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 UpdateBindGroup requires an initialized device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("UpdateBindGroup"),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (writes.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 UpdateBindGroup requires at least one write",
                                 duct::ErrorSubsystem::Rendering);
    }

    for (const BindGroupWrite& write : writes) {
        auto bindGroupRecord =
            impl_->registries_.bindGroups.Lookup(write.bindGroup, "UpdateBindGroup");
        if (bindGroupRecord.IsErr()) {
            return Result<void>::Err(std::move(bindGroupRecord).TakeError());
        }
        D3D12BindGroupRecord& bindGroup = bindGroupRecord.Unwrap().get();
        if (impl_->currentCommandList_ != nullptr) {
            const auto usedBindGroups = impl_->currentCommandList_->UsedBindGroups();
            if (std::find(usedBindGroups.begin(), usedBindGroups.end(), write.bindGroup) !=
                usedBindGroups.end()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: bind group is already referenced by the active "
                    "command list",
                    duct::ErrorSubsystem::Rendering);
            }
        }
        if (bindGroup.lastUseProgress.IsValid()) {
            const GpuProgressValue completed = impl_->RefreshCompletedGpuProgress();
            if (!completed.IsValid() || bindGroup.lastUseProgress > completed) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: bind group descriptor allocation is still referenced "
                    "by submitted GPU work",
                    duct::ErrorSubsystem::Rendering);
            }
            bindGroup.lastUseProgress = {};
        }

        auto layoutRecord =
            impl_->registries_.bindGroupLayouts.Lookup(bindGroup.layout, "UpdateBindGroup layout");
        if (layoutRecord.IsErr()) {
            return Result<void>::Err(std::move(layoutRecord).TakeError());
        }
        const D3D12BindGroupLayoutRecord& layout = layoutRecord.Unwrap().get();
        const BindGroupLayoutEntry* binding = FindBindingEntry(layout.bindings, write.binding);
        if (binding == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "D3D12 UpdateBindGroup: binding is not declared by layout",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (binding->type != write.type) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 UpdateBindGroup: write type does not match layout binding",
                duct::ErrorSubsystem::Rendering);
        }
        if (binding->count != 1) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "D3D12 UpdateBindGroup: descriptor array writes require an "
                                     "explicit array contract",
                                     duct::ErrorSubsystem::Rendering);
        }

        D3D12BindGroupRecord::DescriptorSlot* descriptor =
            FindDescriptorSlot(bindGroup.descriptors, write.binding);
        if (descriptor == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 UpdateBindGroup: bind group descriptor slot is missing for layout binding",
                duct::ErrorSubsystem::Rendering);
        }

        switch (binding->type) {
        case BindingType::UniformBuffer: {
            if (!descriptor->hasView) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: uniform buffer binding has no CBV descriptor",
                    duct::ErrorSubsystem::Rendering);
            }
            auto bufferRecord =
                impl_->registries_.buffers.Lookup(write.buffer.buffer, "UpdateBindGroup buffer");
            if (bufferRecord.IsErr()) {
                return Result<void>::Err(std::move(bufferRecord).TakeError());
            }
            const D3D12BufferRecord& buffer = bufferRecord.Unwrap().get();
            if (!HasAnyFlag(buffer.info.usage, BufferUsage::Uniform)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: uniform buffer write requires Uniform usage",
                    duct::ErrorSubsystem::Rendering);
            }
            if (buffer.info.memoryUsage == MemoryUsage::GpuToCpu) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: readback buffers cannot be bound as uniform buffers",
                    duct::ErrorSubsystem::Rendering);
            }
            auto range = CheckedRange(write.buffer.offset, write.buffer.range, buffer.info.size,
                                      "D3D12 UpdateBindGroup", "uniform buffer");
            if (range.IsErr()) {
                return range;
            }
            if (write.buffer.offset % D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT != 0 ||
                write.buffer.range % D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT != 0) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: uniform buffer offset and range must be 256-byte "
                    "aligned",
                    duct::ErrorSubsystem::Rendering);
            }
            if (write.buffer.range > (std::numeric_limits<UINT>::max)()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: uniform buffer range exceeds D3D12 CBV size limit",
                    duct::ErrorSubsystem::Rendering);
            }

            D3D12_CONSTANT_BUFFER_VIEW_DESC cbv{};
            cbv.BufferLocation = buffer.resource->GetGPUVirtualAddress() + write.buffer.offset;
            cbv.SizeInBytes = static_cast<UINT>(write.buffer.range);
            impl_->device_->CreateConstantBufferView(&cbv, descriptor->view.cpu);
            descriptor->bufferHandle = write.buffer.buffer;
            descriptor->textureHandle.Reset();
            descriptor->samplerHandle.Reset();
            break;
        }
        case BindingType::CombinedImageSampler: {
            if (!descriptor->hasView || !descriptor->hasSampler) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: combined image sampler binding is missing SRV or "
                    "SAMPLER descriptor",
                    duct::ErrorSubsystem::Rendering);
            }
            auto textureRecord =
                impl_->registries_.textures.Lookup(write.image.texture, "UpdateBindGroup texture");
            if (textureRecord.IsErr()) {
                return Result<void>::Err(std::move(textureRecord).TakeError());
            }
            const D3D12TextureRecord& texture = textureRecord.Unwrap().get();
            if (!HasAnyFlag(texture.info.usage, TextureUsage::Sampled)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled image write requires Sampled texture usage",
                    duct::ErrorSubsystem::Rendering);
            }
            if (IsDepthFormat(texture.info.format)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled depth textures require a typeless depth SRV "
                    "contract",
                    duct::ErrorSubsystem::Rendering);
            }
            if (texture.info.dimension != TextureDimension::Texture2D &&
                texture.info.dimension != TextureDimension::TextureCube) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled image writes require Texture2D or "
                    "TextureCube resources",
                    duct::ErrorSubsystem::Rendering);
            }
            const DXGI_FORMAT srvFormat = ToD3D12ShaderResourceFormat(texture.info.format);
            if (srvFormat == DXGI_FORMAT_UNKNOWN) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled image format is unsupported",
                    duct::ErrorSubsystem::Rendering);
            }

            auto samplerRecord =
                impl_->registries_.samplers.Lookup(write.image.sampler, "UpdateBindGroup sampler");
            if (samplerRecord.IsErr()) {
                return Result<void>::Err(std::move(samplerRecord).TakeError());
            }
            auto samplerDesc = BuildD3D12SamplerDesc(samplerRecord.Unwrap().get().desc);
            if (samplerDesc.IsErr()) {
                return Result<void>::Err(std::move(samplerDesc).TakeError());
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = srvFormat;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            if (texture.info.dimension == TextureDimension::TextureCube) {
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
                srv.TextureCube.MostDetailedMip = 0;
                srv.TextureCube.MipLevels = texture.info.mipLevels;
                srv.TextureCube.ResourceMinLODClamp = 0.0f;
            } else if (texture.info.arrayLayers > 1) {
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                srv.Texture2DArray.MostDetailedMip = 0;
                srv.Texture2DArray.MipLevels = texture.info.mipLevels;
                srv.Texture2DArray.FirstArraySlice = 0;
                srv.Texture2DArray.ArraySize = texture.info.arrayLayers;
                srv.Texture2DArray.PlaneSlice = 0;
                srv.Texture2DArray.ResourceMinLODClamp = 0.0f;
            } else {
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srv.Texture2D.MostDetailedMip = 0;
                srv.Texture2D.MipLevels = texture.info.mipLevels;
                srv.Texture2D.PlaneSlice = 0;
                srv.Texture2D.ResourceMinLODClamp = 0.0f;
            }

            impl_->device_->CreateShaderResourceView(texture.resource.Get(), &srv,
                                                     descriptor->view.cpu);
            const D3D12_SAMPLER_DESC nativeSamplerDesc = samplerDesc.Unwrap();
            impl_->device_->CreateSampler(&nativeSamplerDesc, descriptor->sampler.cpu);
            descriptor->bufferHandle.Reset();
            descriptor->textureHandle = write.image.texture;
            descriptor->samplerHandle = write.image.sampler;
            break;
        }
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::rhi::d3d12
