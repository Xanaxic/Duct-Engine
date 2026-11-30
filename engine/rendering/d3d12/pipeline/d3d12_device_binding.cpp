#include "engine/rendering/d3d12/d3d12_debug.h"
#include "engine/rendering/d3d12/d3d12_device_internal.h"
#include "engine/rendering/d3d12/d3d12_pipeline.h"
#include "engine/rendering/d3d12/execution/d3d12_device_util.h"
#include "engine/rendering/d3d12/resources/d3d12_device_resource_util_internal.h"
#include "engine/rendering/d3d12/resources/d3d12_format.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace duct::rhi::d3d12 {

using namespace device_detail;

namespace {

auto ValidateNativeStorageBinding(const BufferBinding& binding, const BufferInfo& info)
    -> Result<void> {
    DUCT_TRY(ValidateStorageBinding(binding, info));
    constexpr auto kMaxElements = std::uint64_t{1}
                                  << D3D12_REQ_BUFFER_RESOURCE_TEXEL_COUNT_2_TO_EXP;
    if ((binding.offset + binding.range) / binding.stride > kMaxElements) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Structured buffer range exceeds the D3D12 element limit",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace

void Device::Impl::ReleaseRetiredDescriptors() noexcept {
    const GpuProgressValue completed = RefreshCompletedGpuProgress();
    if (!completed.IsValid()) {
        return;
    }
    descriptorStorage_.ReleaseCompleted(completed.value);
    registries_.bindGroups.ReleaseRetired(completed);
}

[[nodiscard]] auto Device::Impl::ReleaseDescriptor(DescriptorAllocation allocation,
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

[[nodiscard]] auto Device::Impl::ReleaseBindGroupDescriptors(BindGroupRecord& record,
                                                             const char* operation)
    -> Result<void> {
    if (record.indexedVersion) {
        descriptorStorage_.ReleaseIndexedVersion(
            *record.indexedVersion,
            record.lastUseProgress.IsValid() ? record.lastUseProgress.value : 0);
        record.indexedVersion.reset();
        record.descriptors.clear();
        return Result<void>::Ok();
    }
    for (auto& descriptor : record.descriptors) {
        if (descriptor.hasView) {
            auto release = ReleaseDescriptor(descriptor.view, record.lastUseProgress, operation);
            if (release.IsErr()) {
                return release;
            }
            descriptor.hasView = false;
        }
        descriptor.hasSampler = false;
        descriptor.bufferHandle.Reset();
        descriptor.textureHandle.Reset();
        descriptor.samplerHandle.Reset();
    }
    for (auto& table : record.samplerTables) {
        descriptorStorage_.ReleaseSamplerTable(
            table, record.lastUseProgress.IsValid() ? record.lastUseProgress.value : 0);
    }
    record.samplerTables.clear();
    record.descriptors.clear();
    return Result<void>::Ok();
}

auto Device::QueryPipelineCacheIdentity() const -> Result<PipelineCacheIdentity> {
    if (!impl_ || !impl_->device_)
        return Result<PipelineCacheIdentity>::Err(
            ErrorCode::NotInitialized, "D3D12 device not initialized", ErrorSubsystem::Rendering);
    PipelineCacheIdentity identity{.backend = Backend::D3D12};
    DXGI_ADAPTER_DESC1 properties{};
    const auto queried = impl_->adapter_->GetDesc1(&properties);
    if (FAILED(queried))
        return Result<PipelineCacheIdentity>::Err(
            MakeError(impl_->deviceLostTracker_, "GetDesc1", queried, impl_->device_.Get()));
    identity.vendorId = properties.VendorId;
    identity.deviceId = properties.DeviceId;
    D3D12_FEATURE_DATA_SHADER_CACHE support{};
    const auto feature =
        impl_->device_->CheckFeatureSupport(D3D12_FEATURE_SHADER_CACHE, &support, sizeof(support));
    if (FAILED(feature)) {
        auto error = MakeError(impl_->deviceLostTracker_, "CheckFeatureSupport(shader cache)",
                               feature, impl_->device_.Get());
        if (error.Code() == ErrorCode::DeviceLost)
            return Result<PipelineCacheIdentity>::Err(std::move(error));
    }
    if ((support.SupportFlags & D3D12_SHADER_CACHE_SUPPORT_LIBRARY) == 0) {
        identity.unavailableReason = "D3D12 driver has no pipeline library support";
        return Result<PipelineCacheIdentity>::Ok(std::move(identity));
    }
    LARGE_INTEGER driver{};
    const auto version = impl_->adapter_->CheckInterfaceSupport(__uuidof(IDXGIDevice), &driver);
    if (FAILED(version) || driver.QuadPart == 0) {
        identity.unavailableReason = "D3D12 driver version is unavailable";
        return Result<PipelineCacheIdentity>::Ok(std::move(identity));
    }
    identity.driverVersion = static_cast<std::uint64_t>(driver.QuadPart);
    identity.backendProfileDigest = PipelineProfileDigest(GetFeatureProfile(), D3D12_SDK_VERSION,
                                                          impl_->device_->GetNodeCount());
    identity.persistent = true;
    return Result<PipelineCacheIdentity>::Ok(std::move(identity));
}

auto Device::InitializePipelineCache(PipelineCacheSeed seed) -> Result<PipelineCacheInitReport> {
    DUCT_TRY_ASSIGN(auto identity, QueryPipelineCacheIdentity());
    return impl_->pipelineLibrary_.Initialize(*impl_->device_.Get(), impl_->deviceLostTracker_,
                                              identity, std::move(seed));
}

auto Device::ExportPipelineCacheData() -> Result<PipelineCacheExport> {
    if (!impl_ || !impl_->device_ || impl_->IsFrameInProgress() || IsDeviceLost())
        return Result<PipelineCacheExport>::Err(
            ErrorCode::InvalidState, "D3D12 pipeline cache export requires an idle device",
            ErrorSubsystem::Rendering);
    impl_->ReleaseRetired();
    bool live = false;
    const auto check = [&](std::uint32_t, const auto& record) {
        live |= record.state == RegistryRecordState::Live ||
                record.state == RegistryRecordState::Retired;
    };
    impl_->registries_.graphicsPipelines.ForEachRecord(check);
    impl_->registries_.computePipelines.ForEachRecord(check);
    if (live)
        return Result<PipelineCacheExport>::Err(ErrorCode::InvalidState,
                                                "D3D12 pipeline cache export requires retired PSOs",
                                                ErrorSubsystem::Rendering);
    return impl_->pipelineLibrary_.Export(impl_->deviceLostTracker_, *impl_->device_.Get());
}

auto Device::GetPipelineCacheStats() const noexcept -> PipelineCacheStats {
    return impl_ ? impl_->pipelineLibrary_.Stats() : PipelineCacheStats{};
}

auto Device::CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle> {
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

    auto moduleResult = ShaderModule::Create(desc);
    if (moduleResult.IsErr()) {
        return duct::PropagateError(std::move(moduleResult).TakeError(),
                                    "Device::CreateShaderModule");
    }

    const ShaderHandle handle = impl_->registries_.shaderModules.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.shaderModules.Lookup(handle, "CreateShaderModule");
    if (recordResult.IsErr()) {
        impl_->registries_.shaderModules.Destroy(handle);
        return Result<ShaderHandle>::Err(std::move(recordResult).TakeError());
    }

    ShaderModuleRecord& record = recordResult.Unwrap().get();
    record.debugName = DebugName(desc.debugName);
    record.stage = desc.stage;
    record.format = desc.format;
    record.module = std::move(moduleResult).Unwrap();

    return Result<ShaderHandle>::Ok(handle);
}

void Device::DestroyShaderModule(ShaderHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    auto recordResult = impl_->registries_.shaderModules.Lookup(handle, "DestroyShaderModule");
    if (recordResult.IsOk()) {
        ShaderModuleRecord& record = recordResult.Unwrap().get();
        record.module = ShaderModule{};
    }
    impl_->registries_.shaderModules.Destroy(handle);
}

auto Device::CreatePipelineLayout(const PipelineLayoutDesc& desc) -> Result<PipelineHandle> {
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
    DUCT_TRY(Validate(desc));

    std::vector<BindGroupLayoutHandle> bindGroupLayoutHandles;
    bindGroupLayoutHandles.reserve(desc.bindGroupLayouts.size());
    std::vector<std::vector<BindGroupLayoutEntry>> layoutBindingCopies;
    layoutBindingCopies.reserve(desc.bindGroupLayouts.size());
    std::vector<BindGroupLayoutDesc> bindGroupLayoutDescs;
    bindGroupLayoutDescs.reserve(desc.bindGroupLayouts.size());
    std::vector<std::shared_ptr<const BindGroupTablePlan>> groupTables;
    groupTables.reserve(desc.bindGroupLayouts.size());

    for (BindGroupLayoutHandle layout : desc.bindGroupLayouts) {
        auto layoutRecord =
            impl_->registries_.bindGroupLayouts.Lookup(layout, "CreatePipelineLayout");
        if (layoutRecord.IsErr()) {
            return Result<PipelineHandle>::Err(std::move(layoutRecord).TakeError());
        }
        const BindGroupLayoutRecord& layoutData = layoutRecord.Unwrap().get();
        bindGroupLayoutHandles.push_back(layout);
        groupTables.push_back(layoutData.tables);
        std::vector<BindGroupLayoutEntry>& bindingCopy =
            layoutBindingCopies.emplace_back(layoutData.bindings);
        bindGroupLayoutDescs.push_back(BindGroupLayoutDesc{
            .bindings = std::span<const BindGroupLayoutEntry>(bindingCopy),
            .debugName = layoutData.debugName.c_str(),
            .mode = layoutData.mode,
        });
    }

    std::vector<PushConstantRange> pushConstantRanges(desc.pushConstantRanges.begin(),
                                                      desc.pushConstantRanges.end());

    RootSignatureDesc rootSignatureDesc;
    rootSignatureDesc.bindGroupLayouts = std::span<const BindGroupLayoutDesc>(bindGroupLayoutDescs);
    rootSignatureDesc.pushConstantRanges = std::span<const PushConstantRange>(pushConstantRanges);
    rootSignatureDesc.debugName = desc.debugName;
    rootSignatureDesc.enableDebugLabels = impl_->enableDebugLabels_;
    rootSignatureDesc.groupTables = groupTables;

    auto rootSignatureResult = RootSignature::Create(*impl_->device_.Get(), rootSignatureDesc);
    if (rootSignatureResult.IsErr()) {
        return duct::PropagateError(std::move(rootSignatureResult).TakeError(),
                                    "Device::CreatePipelineLayout");
    }
    RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();
    RootSignaturePlan rootSignaturePlan = rootSignature.Plan();
    std::vector<core::Sha256Digest> groupDigests;
    groupDigests.reserve(bindGroupLayoutDescs.size());
    for (const auto& group : bindGroupLayoutDescs)
        groupDigests.push_back(DescribeBindGroupLayout(group));
    const auto recipe =
        DescribePipelineLayout(groupDigests, pushConstantRanges, &rootSignature.Digest());

    const PipelineHandle handle = impl_->registries_.pipelineLayouts.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.pipelineLayouts.Lookup(handle, "CreatePipelineLayout");
    if (recordResult.IsErr()) {
        impl_->registries_.pipelineLayouts.Destroy(handle);
        return Result<PipelineHandle>::Err(std::move(recordResult).TakeError());
    }

    PipelineLayoutRecord& record = recordResult.Unwrap().get();
    record.debugName = DebugName(desc.debugName);
    record.bindGroupLayouts = std::move(bindGroupLayoutHandles);
    record.pushConstantRanges = std::move(pushConstantRanges);
    record.rootSignature = std::move(rootSignature);
    record.rootSignaturePlan = std::move(rootSignaturePlan);
    record.recipe = recipe;

    return Result<PipelineHandle>::Ok(handle);
}

void Device::DestroyPipelineLayout(PipelineHandle handle) noexcept {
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
    PipelineLayoutRecord& record = recordResult.Unwrap().get();
    if (record.lastUseProgress.IsValid()) {
        auto retire = impl_->registries_.pipelineLayouts.Retire(handle, record.lastUseProgress,
                                                                "DestroyPipelineLayout");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        impl_->ReleaseRetired();
        return;
    }
    record.bindGroupLayouts.clear();
    record.pushConstantRanges.clear();
    record.rootSignature = RootSignature{};
    record.rootSignaturePlan = RootSignaturePlan{};
    impl_->registries_.pipelineLayouts.Destroy(handle);
}

auto Device::CreateGraphicsPipeline(const rhi::GraphicsPipelineDesc& desc)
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
    DUCT_TRY(Validate(desc));
    DUCT_TRY(ValidateGraphicsPipelineSupport(desc, impl_->featureProfile_));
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
    const ShaderModuleRecord* fragmentShaderData = nullptr;
    if (desc.fragmentShader.IsValid()) {
        DUCT_TRY_ASSIGN(auto record, impl_->registries_.shaderModules.Lookup(
                                         desc.fragmentShader, "CreateGraphicsPipeline"));
        fragmentShaderData = &record.get();
    }

    const PipelineLayoutRecord& layoutData = layoutRecord.Unwrap().get();
    const ShaderModuleRecord& vertexShaderData = vertexShaderRecord.Unwrap().get();
    if (vertexShaderData.format != ShaderBytecodeFormat::Dxil ||
        !vertexShaderData.module.IsValid()) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 CreateGraphicsPipeline requires a live DXIL vertex shader module",
            duct::ErrorSubsystem::Rendering);
    }
    if (fragmentShaderData != nullptr &&
        (fragmentShaderData->format != ShaderBytecodeFormat::Dxil ||
         !fragmentShaderData->module.IsValid())) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 CreateGraphicsPipeline requires a live DXIL fragment shader module",
            duct::ErrorSubsystem::Rendering);
    }

    GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = &vertexShaderData.module;
    pipelineDesc.fragmentShader = fragmentShaderData ? &fragmentShaderData->module : nullptr;
    pipelineDesc.rootSignature = &layoutData.rootSignature;
    pipelineDesc.colorAttachmentFormat = desc.colorAttachmentFormat;
    pipelineDesc.topology = desc.topology;
    pipelineDesc.vertexBuffers = desc.vertexBuffers;
    pipelineDesc.depthStencil = desc.depthStencil;
    pipelineDesc.colorBlend = desc.colorBlend;
    pipelineDesc.fillMode = desc.fillMode;
    pipelineDesc.cullMode = desc.cullMode;
    pipelineDesc.frontFace = desc.frontFace;
    pipelineDesc.debugName = desc.debugName;
    pipelineDesc.enableDebugLabels = impl_->enableDebugLabels_;

    const GraphicsPipelinePersistence persistence{
        impl_->pipelineLibrary_, impl_->deviceLostTracker_, layoutData.recipe, desc};
    auto pipelineResult =
        GraphicsPipeline::Create(*impl_->device_.Get(), pipelineDesc, &persistence);
    if (pipelineResult.IsErr()) {
        return duct::PropagateError(std::move(pipelineResult).TakeError(),
                                    "Device::CreateGraphicsPipeline");
    }
    if (!pipelineResult.Unwrap().IsValid())
        return Result<PipelineHandle>::Ok({});

    const PipelineHandle handle = impl_->registries_.graphicsPipelines.Allocate(desc.debugName);
    auto recordResult =
        impl_->registries_.graphicsPipelines.Lookup(handle, "CreateGraphicsPipeline");
    if (recordResult.IsErr()) {
        impl_->registries_.graphicsPipelines.Destroy(handle);
        return Result<PipelineHandle>::Err(std::move(recordResult).TakeError());
    }

    GraphicsPipelineRecord& record = recordResult.Unwrap().get();
    record.debugName = DebugName(desc.debugName);
    record.vertexShader = desc.vertexShader;
    record.fragmentShader = desc.fragmentShader;
    record.pipelineLayout = desc.pipelineLayout;
    record.colorAttachmentFormat = desc.colorAttachmentFormat;
    record.depthAttachmentFormat = desc.depthStencil.depthAttachmentFormat;
    record.depthWriteEnable = desc.depthStencil.depthWriteEnable;
    record.topology = desc.topology;
    for (const auto& vb : desc.vertexBuffers) {
        record.vertexStrides[vb.binding] = vb.stride;
        record.vertexSlots |= 1U << vb.binding;
    }
    record.pipeline = std::move(pipelineResult).Unwrap();
    record.prewarmed = desc.creationMode == rhi::detail::PipelineCreationMode::PrewarmIfSeen;

    return Result<PipelineHandle>::Ok(handle);
}

void Device::DestroyGraphicsPipeline(PipelineHandle handle) noexcept {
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
    GraphicsPipelineRecord& record = recordResult.Unwrap().get();
    if (record.lastUseProgress.IsValid()) {
        auto retire = impl_->registries_.graphicsPipelines.Retire(handle, record.lastUseProgress,
                                                                  "DestroyGraphicsPipeline");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        impl_->ReleaseRetired();
        return;
    }
    record.pipeline = GraphicsPipeline{};
    impl_->registries_.graphicsPipelines.Destroy(handle);
}

auto Device::CreateComputePipeline(const ComputePipelineDesc& desc) -> Result<PipelineHandle> {
    if (!impl_) {
        return Result<PipelineHandle>::Err(ErrorCode::NotInitialized,
                                           "CreateComputePipeline: device not initialized",
                                           ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<PipelineHandle>::Err(ErrorCode::DeviceLost,
                                           impl_->DeviceLostMessage("CreateComputePipeline"),
                                           ErrorSubsystem::Rendering);
    }
    DUCT_TRY(rhi::Validate(desc));
    DUCT_TRY_ASSIGN(auto layout, impl_->registries_.pipelineLayouts.Lookup(
                                     desc.pipelineLayout, "CreateComputePipeline"));
    DUCT_TRY_ASSIGN(auto shader, impl_->registries_.shaderModules.Lookup(desc.computeShader,
                                                                         "CreateComputePipeline"));
    if (shader.get().module.Stage() != ShaderStage::Compute) {
        return Result<PipelineHandle>::Err(ErrorCode::InvalidData,
                                           "CreateComputePipeline: shader stage must be Compute",
                                           ErrorSubsystem::Rendering);
    }
    DUCT_TRY(ValidateRootSignatureCompatibility(layout.get().rootSignaturePlan,
                                                shader.get().module.Reflection()));
    D3D12_COMPUTE_PIPELINE_STATE_DESC native{};
    native.pRootSignature = layout.get().rootSignature.Native();
    const auto bytes = shader.get().module.Bytecode();
    native.CS = {bytes.data(), bytes.size()};
    auto& cache = impl_->pipelineLibrary_;
    PipelineRecipeSignature signature;
    if (cache.HasLibrary()) {
        auto key =
            BeginPipelineRecipe(Backend::D3D12, PipelineDomain::Compute, cache.ProfileDigest(),
                                layout.get().recipe, shader.get().module.Recipe());
        key.Put(native.NodeMask);
        key.Put(native.Flags);
        signature = key.Signature();
    }
    DUCT_TRY_ASSIGN(auto pipeline, cache.Create(*impl_->device_.Get(), impl_->deviceLostTracker_,
                                                native, signature, desc.creationMode));
    if (!pipeline)
        return Result<PipelineHandle>::Ok({});
    SetObjectName(*pipeline.Get(), desc.debugName, impl_->enableDebugLabels_);
    const auto handle = impl_->registries_.computePipelines.Allocate(desc.debugName);
    auto& record =
        impl_->registries_.computePipelines.Lookup(handle, "CreateComputePipeline").Unwrap().get();
    record.pipeline = std::move(pipeline);
    record.pipelineLayout = desc.pipelineLayout;
    record.prewarmed = desc.creationMode == rhi::detail::PipelineCreationMode::PrewarmIfSeen;
    return Result<PipelineHandle>::Ok(handle);
}

void Device::DestroyComputePipeline(PipelineHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->IsFrameInProgress()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "DestroyComputePipeline rejected while a D3D12 frame is active");
        return;
    }
    auto lookup = impl_->registries_.computePipelines.Lookup(handle, "DestroyComputePipeline");
    if (lookup.IsErr()) {
        return;
    }
    auto& record = lookup.Unwrap().get();
    if (record.lastUseProgress.IsValid()) {
        auto retire = impl_->registries_.computePipelines.Retire(handle, record.lastUseProgress,
                                                                 "DestroyComputePipeline");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        impl_->ReleaseRetired();
    } else {
        record.pipeline.Reset();
        impl_->registries_.computePipelines.Destroy(handle);
    }
}

auto Device::CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> {
    if (!impl_) {
        return Result<SamplerHandle>::Err(ErrorCode::NotInitialized,
                                          "D3D12 CreateSampler requires an initialized device",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<SamplerHandle>::Err(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("CreateSampler"),
                                          duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(Validate(desc));
    auto nativeDesc = BuildSamplerDesc(desc);
    if (nativeDesc.IsErr()) {
        return Result<SamplerHandle>::Err(std::move(nativeDesc).TakeError());
    }

    const SamplerHandle handle = impl_->registries_.samplers.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.samplers.Lookup(handle, "CreateSampler");
    if (recordResult.IsErr()) {
        return Result<SamplerHandle>::Err(std::move(recordResult).TakeError());
    }
    SamplerRecord& record = recordResult.Unwrap().get();
    record.desc = desc;
    record.debugName = DebugName(desc.debugName);
    return Result<SamplerHandle>::Ok(handle);
}

void Device::DestroySampler(SamplerHandle handle) noexcept {
    if (impl_) {
        impl_->registries_.samplers.Destroy(handle);
    }
}

auto Device::CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
    -> Result<BindGroupLayoutHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<BindGroupLayoutHandle>::Err(
            ErrorCode::NotInitialized, "D3D12 CreateBindGroupLayout requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BindGroupLayoutHandle>::Err(ErrorCode::DeviceLost,
                                                  impl_->DeviceLostMessage("CreateBindGroupLayout"),
                                                  duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(Validate(desc));
    if (desc.mode == DescriptorLayoutMode::Indexed) {
        const auto& budget = impl_->descriptorStorage_.Budget();
        DUCT_TRY(ValidateIndexedTableLayout(desc, budget.indexedTable, budget.indexedVersions));
    }
    if (!impl_->featureProfile_.supportsInlineRayQuery &&
        std::ranges::any_of(desc.bindings, [](const auto& binding) {
            return binding.type == BindingType::AccelerationStructure;
        })) {
        return Result<BindGroupLayoutHandle>::Err(ErrorCode::InvalidData,
                                                  "D3D12 inline ray query is unavailable",
                                                  ErrorSubsystem::Rendering);
    }

    DUCT_TRY_ASSIGN(auto tables, BuildBindGroupTablePlan(desc));
    const BindGroupLayoutHandle handle =
        impl_->registries_.bindGroupLayouts.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.bindGroupLayouts.Lookup(handle, "CreateBindGroupLayout");
    if (recordResult.IsErr()) {
        impl_->registries_.bindGroupLayouts.Destroy(handle);
        return Result<BindGroupLayoutHandle>::Err(std::move(recordResult).TakeError());
    }

    BindGroupLayoutRecord& record = recordResult.Unwrap().get();
    record.bindings.assign(desc.bindings.begin(), desc.bindings.end());
    record.tables = std::move(tables);
    record.mode = desc.mode;
    return Result<BindGroupLayoutHandle>::Ok(handle);
}

void Device::DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept {
    if (impl_) {
        impl_->registries_.bindGroupLayouts.Destroy(handle);
    }
}

auto Device::AllocateBindGroup(BindGroupLayoutHandle layout) -> Result<BindGroupHandle> {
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
    const BindGroupLayoutRecord& layoutData = layoutRecord.Unwrap().get();
    if (layoutData.mode == DescriptorLayoutMode::Indexed) {
        return Result<BindGroupHandle>::Err(ErrorCode::InvalidData,
                                            "Indexed layout requires AllocateIndexedBindGroup",
                                            ErrorSubsystem::Rendering);
    }
    const BindGroupHandle handle =
        impl_->registries_.bindGroups.Allocate(layoutData.debugName.c_str());
    auto bindGroupRecord = impl_->registries_.bindGroups.Lookup(handle, "AllocateBindGroup");
    if (bindGroupRecord.IsErr()) {
        impl_->registries_.bindGroups.Destroy(handle);
        return Result<BindGroupHandle>::Err(std::move(bindGroupRecord).TakeError());
    }

    BindGroupRecord& record = bindGroupRecord.Unwrap().get();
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

    record.samplerTables.resize(layoutData.tables->size());
    for (const auto& table : *layoutData.tables) {
        if (table.sampler)
            continue;
        auto views = impl_->descriptorStorage_.AllocateRange(DescriptorHeapKind::View,
                                                             table.descriptorCount);
        if (views.IsErr())
            return failAllocation(std::move(views).TakeError());
        std::size_t offset = 0;
        for (const auto& binding : table.bindings) {
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                record.descriptors.push_back({
                    .binding = binding.binding,
                    .arrayElement = element,
                    .type = binding.type,
                    .view = views.Unwrap()[offset++],
                    .hasView = true,
                });
            }
        }
    }
    for (const auto& binding : layoutData.bindings) {
        if (binding.type == BindingType::Sampler) {
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                record.descriptors.push_back(
                    {.binding = binding.binding, .arrayElement = element, .type = binding.type});
            }
        }
    }

    return Result<BindGroupHandle>::Ok(handle);
}

auto Device::AllocateIndexedBindGroup(BindGroupLayoutHandle layout, std::uint32_t version)
    -> Result<BindGroupHandle> {
    if (!impl_) {
        return Result<BindGroupHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                            ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BindGroupHandle>::Err(ErrorCode::DeviceLost,
                                            impl_->DeviceLostMessage("AllocateIndexedBindGroup"),
                                            ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto found,
                    impl_->registries_.bindGroupLayouts.Lookup(layout, "AllocateIndexedBindGroup"));
    const auto& info = found.get();
    if (info.mode != DescriptorLayoutMode::Indexed) {
        return Result<BindGroupHandle>::Err(ErrorCode::InvalidData,
                                            "AllocateIndexedBindGroup requires an indexed layout",
                                            ErrorSubsystem::Rendering);
    }
    impl_->ReleaseRetiredDescriptors();
    DUCT_TRY(impl_->descriptorStorage_.ClaimIndexedVersion(version));
    const auto handle = impl_->registries_.bindGroups.Allocate(info.debugName.c_str());
    auto& record =
        impl_->registries_.bindGroups.Lookup(handle, "AllocateIndexedBindGroup").Unwrap().get();
    record.layout = layout;
    record.indexedVersion = version;
    const auto& reservation = impl_->descriptorStorage_.Budget().indexedTable;
    const auto add = [&](const BindGroupLayoutEntry& entry, DescriptorHeapKind kind,
                         std::uint32_t offset) {
        for (std::uint32_t element = 0; element < entry.count; ++element) {
            const auto slot =
                impl_->descriptorStorage_.IndexedDescriptor(kind, version, offset + element);
            record.descriptors.push_back({
                .binding = entry.binding,
                .arrayElement = element,
                .type = entry.type,
                .view = kind == DescriptorHeapKind::View ? slot : DescriptorAllocation{},
                .sampler = kind == DescriptorHeapKind::Sampler ? slot : DescriptorAllocation{},
                .hasView = kind == DescriptorHeapKind::View,
            });
        }
    };
    record.descriptors.reserve(1 + reservation.sampledTextures + reservation.samplers);
    add(*FindBindingEntry(info.bindings, 0), DescriptorHeapKind::View, 0);
    add(*FindBindingEntry(info.bindings, 1), DescriptorHeapKind::View, 1);
    add(*FindBindingEntry(info.bindings, 2), DescriptorHeapKind::Sampler, 0);
    return Result<BindGroupHandle>::Ok(handle);
}

void Device::FreeBindGroup(BindGroupHandle set) noexcept {
    if (!impl_) {
        return;
    }
    auto recordResult = impl_->registries_.bindGroups.Lookup(set, "FreeBindGroup");
    if (recordResult.IsErr()) {
        return;
    }

    BindGroupRecord& record = recordResult.Unwrap().get();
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
        impl_->ReleaseRetired();
        return;
    }
    impl_->registries_.bindGroups.Destroy(set);
}

auto Device::SetIndexedBindGroupPublished(BindGroupHandle group, bool published) -> Result<void> {
    if (!impl_)
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 ErrorSubsystem::Rendering);
    if (impl_->deviceLostTracker_.IsDeviceLost())
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("SetIndexedBindGroupPublished"),
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto found,
                    impl_->registries_.bindGroups.Lookup(group, "SetIndexedBindGroupPublished"));
    auto& record = found.get();
    if (!record.indexedVersion || (published && !record.descriptors.front().bufferHandle.IsValid()))
        return Result<void>::Err(ErrorCode::InvalidData, "Indexed bind group is not initialized",
                                 ErrorSubsystem::Rendering);
    record.indexedPublished = published;
    return Result<void>::Ok();
}

auto Device::UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void> {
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

    struct UniformWrite {
        BindGroupRecord::DescriptorSlot* slot;
        D3D12_CONSTANT_BUFFER_VIEW_DESC view;
        BufferHandle buffer;
    };
    struct StorageWrite {
        BindGroupRecord::DescriptorSlot* slot;
        ID3D12Resource* resource;
        D3D12_UNORDERED_ACCESS_VIEW_DESC view;
        BufferHandle buffer;
        TextureHandle texture{};
    };
    struct StructuredSrvWrite {
        BindGroupRecord::DescriptorSlot* slot;
        ID3D12Resource* resource;
        D3D12_SHADER_RESOURCE_VIEW_DESC view;
        BufferHandle buffer;
        AccelerationStructureHandle accelerationStructure{};
    };
    struct ImageWrite {
        BindGroupRecord::DescriptorSlot* slot;
        BindGroupRecord* group;
        const BindGroupTablePlan* tables;
        ID3D12Resource* resource;
        D3D12_SHADER_RESOURCE_VIEW_DESC view;
        D3D12_SAMPLER_DESC sampler;
        TextureHandle texture;
        SamplerHandle samplerHandle;
    };
    std::vector<std::variant<UniformWrite, StorageWrite, StructuredSrvWrite, ImageWrite>> prepared;
    prepared.reserve(writes.size());

    // No native descriptor or resource reference changes until every write is valid.
    for (const BindGroupWrite& write : writes) {
        DUCT_TRY(ValidatePayload(write));
        auto bindGroupRecord =
            impl_->registries_.bindGroups.Lookup(write.bindGroup, "UpdateBindGroup");
        if (bindGroupRecord.IsErr()) {
            return Result<void>::Err(std::move(bindGroupRecord).TakeError());
        }
        BindGroupRecord& bindGroup = bindGroupRecord.Unwrap().get();
        if (bindGroup.indexedPublished)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Cannot update a published indexed descriptor version",
                                     ErrorSubsystem::Rendering);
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
        }

        auto layoutRecord =
            impl_->registries_.bindGroupLayouts.Lookup(bindGroup.layout, "UpdateBindGroup layout");
        if (layoutRecord.IsErr()) {
            return Result<void>::Err(std::move(layoutRecord).TakeError());
        }
        const BindGroupLayoutRecord& layout = layoutRecord.Unwrap().get();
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
        if (write.arrayElement >= binding->count) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 UpdateBindGroup: array element is outside the layout binding",
                duct::ErrorSubsystem::Rendering);
        }

        const auto textureCount = impl_->descriptorStorage_.Budget().indexedTable.sampledTextures;
        BindGroupRecord::DescriptorSlot* descriptor =
            bindGroup.indexedVersion
                ? &bindGroup
                       .descriptors[write.arrayElement + (write.binding == 0   ? 0
                                                          : write.binding == 1 ? 1
                                                                               : 1 + textureCount)]
                : FindDescriptorSlot(bindGroup.descriptors, write.binding, write.arrayElement);
        if (descriptor == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 UpdateBindGroup: bind group descriptor slot is missing for layout binding",
                duct::ErrorSubsystem::Rendering);
        }

        switch (binding->type) {
        case BindingType::SampledTexture: {
            DUCT_TRY_ASSIGN(auto texture,
                            impl_->registries_.textures.Lookup(write.sampledTexture.texture,
                                                               "UpdateBindGroup Float2D"));
            const auto& record = texture.get();
            DUCT_TRY(ValidateSampledView(record.info, binding->sampledView));
            const auto format = ToD3D12ShaderResourceFormat(record.info.format);
            D3D12_FEATURE_DATA_FORMAT_SUPPORT support{format};
            if (FAILED(impl_->device_->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support,
                                                           sizeof(support))) ||
                !(support.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "D3D12 Float2D format does not support sampling",
                                         ErrorSubsystem::Rendering);
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = format;
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Texture2D.MipLevels = record.info.mipLevels;
            prepared.emplace_back(ImageWrite{.slot = descriptor,
                                             .group = &bindGroup,
                                             .tables = layout.tables.get(),
                                             .resource = record.resource.Get(),
                                             .view = srv,
                                             .texture = write.sampledTexture.texture});
            break;
        }
        case BindingType::Sampler: {
            DUCT_TRY_ASSIGN(auto sampler, impl_->registries_.samplers.Lookup(
                                              write.sampler.sampler, "UpdateBindGroup Sampler"));
            if (sampler.get().desc.enableCompare) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Indexed sampler cannot use comparison sampling",
                                         ErrorSubsystem::Rendering);
            }
            DUCT_TRY_ASSIGN(auto desc, BuildSamplerDesc(sampler.get().desc));
            prepared.emplace_back(ImageWrite{.slot = descriptor,
                                             .group = &bindGroup,
                                             .tables = layout.tables.get(),
                                             .sampler = desc,
                                             .samplerHandle = write.sampler.sampler});
            break;
        }
        case BindingType::StorageTexture: {
            const auto& image = write.storageTexture;
            DUCT_TRY_ASSIGN(auto texture, impl_->registries_.textures.Lookup(
                                              image.texture, "UpdateBindGroup StorageTexture"));
            const auto& record = texture.get();
            DUCT_TRY(ValidateStorageTextureBinding(image, record.info));
            if (image.access == StorageTextureAccess::ReadWrite) {
                DUCT_TRY_ASSIGN(auto support, QueryNativeTextureFormatSupport(
                                                  *impl_->device_.Get(), record.info.format,
                                                  record.info.dimension));
                if (!support.storageReadWrite) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        std::string("D3D12 StorageTexture typed load unavailable for ") +
                            FormatName(record.info.format),
                        ErrorSubsystem::Rendering);
                }
            }
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
            uav.Format = ToDxgiFormat(record.info.format);
            if (record.info.dimension == TextureDimension::Texture3D) {
                uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
                uav.Texture3D.MipSlice = image.baseMipLevel;
                uav.Texture3D.WSize = MipExtent(record.info.depth, image.baseMipLevel);
            } else {
                uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                uav.Texture2D.MipSlice = image.baseMipLevel;
            }
            prepared.emplace_back(
                StorageWrite{descriptor, record.resource.Get(), uav, {}, image.texture});
            break;
        }
        case BindingType::AccelerationStructure: {
            DUCT_TRY_ASSIGN(auto as, impl_->registries_.accelerationStructures.Lookup(
                                         write.accelerationStructure, "UpdateBindGroup TLAS"));
            if (as.get().info.kind != AccelerationStructureKind::TopLevel) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "D3D12 shader AS binding requires a TLAS",
                                         ErrorSubsystem::Rendering);
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
            srv.Format = DXGI_FORMAT_UNKNOWN;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.RaytracingAccelerationStructure.Location =
                as.get().storage.resource->GetGPUVirtualAddress();
            prepared.emplace_back(
                StructuredSrvWrite{descriptor, nullptr, srv, {}, write.accelerationStructure});
            break;
        }
        case BindingType::ReadOnlyStorageBuffer: {
            DUCT_TRY_ASSIGN(auto buffer,
                            impl_->registries_.buffers.Lookup(
                                write.buffer.buffer, "UpdateBindGroup ReadOnlyStorageBuffer"));
            DUCT_TRY(ValidateNativeStorageBinding(write.buffer, buffer.get().info));
            if (bindGroup.indexedVersion &&
                (write.buffer.offset != 0 ||
                 write.buffer.range !=
                     impl_->descriptorStorage_.Budget().indexedTable.storageBufferBytes ||
                 write.buffer.stride != IndexedTableReservation::kRecordStride ||
                 buffer.get().info.memoryUsage != MemoryUsage::GpuOnly))
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 indexed material records must bind the complete GPU-only table",
                    ErrorSubsystem::Rendering);
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            srv.Format = DXGI_FORMAT_UNKNOWN;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Buffer.FirstElement = write.buffer.offset / write.buffer.stride;
            srv.Buffer.NumElements = static_cast<UINT>(write.buffer.range / write.buffer.stride);
            srv.Buffer.StructureByteStride = write.buffer.stride;
            prepared.emplace_back(StructuredSrvWrite{descriptor, buffer.get().resource.Get(), srv,
                                                     write.buffer.buffer});
            break;
        }
        case BindingType::StorageBuffer: {
            DUCT_TRY_ASSIGN(auto buffer, impl_->registries_.buffers.Lookup(
                                             write.buffer.buffer, "UpdateBindGroup StorageBuffer"));
            DUCT_TRY(ValidateNativeStorageBinding(write.buffer, buffer.get().info));
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
            uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            uav.Format = DXGI_FORMAT_UNKNOWN;
            uav.Buffer.FirstElement = write.buffer.offset / write.buffer.stride;
            uav.Buffer.NumElements = static_cast<UINT>(write.buffer.range / write.buffer.stride);
            uav.Buffer.StructureByteStride = write.buffer.stride;
            prepared.emplace_back(
                StorageWrite{descriptor, buffer.get().resource.Get(), uav, write.buffer.buffer});
            break;
        }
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
            const BufferRecord& buffer = bufferRecord.Unwrap().get();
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
            prepared.emplace_back(
                UniformWrite{.slot = descriptor, .view = cbv, .buffer = write.buffer.buffer});
            break;
        }
        case BindingType::CombinedImageSampler: {
            if (!descriptor->hasView) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "D3D12 UpdateBindGroup: combined image sampler binding is "
                                         "missing its SRV descriptor",
                                         duct::ErrorSubsystem::Rendering);
            }
            auto textureRecord =
                impl_->registries_.textures.Lookup(write.image.texture, "UpdateBindGroup texture");
            if (textureRecord.IsErr()) {
                return Result<void>::Err(std::move(textureRecord).TakeError());
            }
            const TextureRecord& texture = textureRecord.Unwrap().get();
            if (!HasAnyFlag(texture.info.usage, TextureUsage::Sampled)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled image write requires Sampled texture usage",
                    duct::ErrorSubsystem::Rendering);
            }
            if (texture.info.dimension != TextureDimension::Texture2D &&
                texture.info.dimension != TextureDimension::Texture3D &&
                texture.info.dimension != TextureDimension::TextureCube) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: unsupported sampled texture dimension",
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
            auto samplerDesc = BuildSamplerDesc(samplerRecord.Unwrap().get().desc);
            if (samplerDesc.IsErr()) {
                return Result<void>::Err(std::move(samplerDesc).TakeError());
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = srvFormat;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            if (texture.info.dimension == TextureDimension::Texture3D) {
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
                srv.Texture3D.MipLevels = texture.info.mipLevels;
            } else if (texture.info.dimension == TextureDimension::TextureCube) {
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

            prepared.emplace_back(ImageWrite{.slot = descriptor,
                                             .group = &bindGroup,
                                             .tables = layout.tables.get(),
                                             .resource = texture.resource.Get(),
                                             .view = srv,
                                             .sampler = samplerDesc.Unwrap(),
                                             .texture = write.image.texture,
                                             .samplerHandle = write.image.sampler});
            break;
        }
        }
    }

    struct SamplerTableWrite {
        BindGroupRecord* group;
        std::size_t index;
        std::vector<BindGroupRecord::DescriptorSlot*> slots;
        std::shared_ptr<SamplerDescriptorTable> table;
    };
    std::vector<SamplerTableWrite> samplerTables;
    for (const auto& write : prepared) {
        const auto* image = std::get_if<ImageWrite>(&write);
        if (!image || !image->samplerHandle.IsValid() || image->group->indexedVersion)
            continue;
        const auto& plan = *image->tables;
        const auto definition = std::ranges::find_if(plan, [&](const auto& table) {
            return table.sampler && FindBindingEntry(table.bindings, image->slot->binding);
        });
        DUCT_ASSERT(definition != plan.end(), "Combined image binding has no sampler table");
        const auto index = static_cast<std::size_t>(definition - plan.begin());
        if (std::ranges::any_of(samplerTables, [&](const auto& table) {
                return table.group == image->group && table.index == index;
            }))
            continue;
        std::vector<D3D12_SAMPLER_DESC> states;
        std::vector<BindGroupRecord::DescriptorSlot*> slots;
        for (const auto& binding : definition->bindings) {
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                auto* slot =
                    FindDescriptorSlot(image->group->descriptors, binding.binding, element);
                DUCT_ASSERT(slot != nullptr, "Sampler table has no descriptor slot");
                slots.push_back(slot);
                const auto latest =
                    std::find_if(prepared.rbegin(), prepared.rend(), [slot](const auto& candidate) {
                        const auto* imageWrite = std::get_if<ImageWrite>(&candidate);
                        return imageWrite && imageWrite->slot == slot;
                    });
                if (latest != prepared.rend())
                    states.push_back(std::get<ImageWrite>(*latest).sampler);
                else if (slot->samplerHandle.IsValid())
                    states.push_back(slot->samplerState);
            }
        }
        // A partly initialized group keeps its logical sampler states until the whole table exists.
        if (states.size() != slots.size())
            continue;
        auto table = impl_->descriptorStorage_.AcquireSamplerTable(*impl_->device_.Get(), states);
        if (table.IsErr()) {
            for (auto& pending : samplerTables)
                impl_->descriptorStorage_.ReleaseSamplerTable(pending.table, 0);
            return duct::PropagateError(std::move(table).TakeError(),
                                        "UpdateBindGroup sampler table");
        }
        samplerTables.push_back({image->group, index, std::move(slots), std::move(table).Unwrap()});
    }

    for (const auto& write : prepared) {
        std::visit(
            [&](const auto& native) {
                auto& slot = *native.slot;
                using Write = std::decay_t<decltype(native)>;
                if constexpr (std::is_same_v<Write, UniformWrite>) {
                    impl_->device_->CreateConstantBufferView(&native.view, slot.view.cpu);
                    slot.bufferHandle = native.buffer;
                    slot.textureHandle.Reset();
                    slot.samplerHandle.Reset();
                } else if constexpr (std::is_same_v<Write, StorageWrite>) {
                    impl_->device_->CreateUnorderedAccessView(native.resource, nullptr,
                                                              &native.view, slot.view.cpu);
                    slot.bufferHandle = native.buffer;
                    slot.textureHandle = native.texture;
                    slot.samplerHandle.Reset();
                } else if constexpr (std::is_same_v<Write, StructuredSrvWrite>) {
                    impl_->device_->CreateShaderResourceView(native.resource, &native.view,
                                                             slot.view.cpu);
                    slot.bufferHandle = native.buffer;
                    slot.accelerationStructure = native.accelerationStructure;
                    slot.textureHandle.Reset();
                    slot.samplerHandle.Reset();
                } else {
                    if (native.texture.IsValid())
                        impl_->device_->CreateShaderResourceView(native.resource, &native.view,
                                                                 slot.view.cpu);
                    if (native.samplerHandle.IsValid() && native.group->indexedVersion) {
                        impl_->device_->CreateSampler(&native.sampler, slot.sampler.cpu);
                        slot.hasSampler = true;
                    }
                    slot.samplerState = native.sampler;
                    slot.bufferHandle.Reset();
                    slot.textureHandle = native.texture;
                    slot.samplerHandle = native.samplerHandle;
                }
            },
            write);
    }
    for (auto& pending : samplerTables) {
        auto& previous = pending.group->samplerTables[pending.index];
        impl_->descriptorStorage_.ReleaseSamplerTable(
            previous,
            pending.group->lastUseProgress.IsValid() ? pending.group->lastUseProgress.value : 0);
        for (std::size_t i = 0; i < pending.slots.size(); ++i) {
            pending.slots[i]->sampler = pending.table->descriptors[i];
            pending.slots[i]->hasSampler = true;
        }
        previous = std::move(pending.table);
    }
    return Result<void>::Ok();
}

} // namespace duct::rhi::d3d12
