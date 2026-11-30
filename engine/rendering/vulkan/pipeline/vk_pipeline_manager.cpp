#include "vk_pipeline_manager.h"

#include "engine/core/error/result_macros.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/vulkan/vk_common.h"

#include <utility>

namespace duct::rhi::vulkan {
namespace {

auto MatchesCacheHeader(std::span<const std::byte> blob, const PipelineCacheIdentity& identity)
    -> bool {
    if (blob.size() < 32)
        return false;
    const auto field = [&](std::size_t offset) {
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < 4; ++i)
            value |= std::to_integer<std::uint32_t>(blob[offset + i]) << (8 * i);
        return value;
    };
    return field(0) == 32 && field(4) == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
           field(8) == identity.vendorId && field(12) == identity.deviceId &&
           std::ranges::equal(blob.subspan(16, 16), identity.cacheUuid);
}

} // namespace

PipelineManager::~PipelineManager() {
    Shutdown();
}

auto PipelineManager::Init(PipelineManagerInitInfo info) -> Result<void> {
    Shutdown();

    device_ = info.device;
    featureProfile_ = info.featureProfile;
    maxBindGroups_ = info.maxBindGroups;
    maxPushConstantBytes_ = info.maxPushConstantBytes;
    callbacks_ = std::move(info.callbacks);

    if (device_ == VK_NULL_HANDLE) {
        Shutdown();
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanPipelineManager::Init: device is null",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (featureProfile_ == nullptr) {
        Shutdown();
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanPipelineManager::Init: feature profile is null",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto callbackResult = ValidateCallbacks();
    if (callbackResult.IsErr()) {
        Shutdown();
        return callbackResult;
    }
    return Result<void>::Ok();
}

void PipelineManager::Shutdown() noexcept {
    for (auto& entry : pipelines_) {
        entry.pipeline = GraphicsPipeline{};
    }
    pipelines_.clear();
    freePipelineIndices_.clear();

    for (auto& entry : pipelineLayouts_) {
        entry.layout = PipelineLayout{};
        entry.bindGroupLayouts.clear();
    }
    pipelineLayouts_.clear();
    freePipelineLayoutIndices_.clear();

    for (auto& entry : shaders_) {
        entry.shader = ShaderModule{};
    }
    shaders_.clear();
    freeShaderIndices_.clear();

    if (cache_ != VK_NULL_HANDLE)
        vkDestroyPipelineCache(device_, std::exchange(cache_, VK_NULL_HANDLE), nullptr);
    cacheDirectory_.clear();
    seedDirectory_.clear();
    cacheStats_ = {};
    cacheInitialized_ = attemptedCreation_ = cacheExported_ = cacheDirty_ = false;
    cacheHealthy_ = true;
    callbacks_ = {};
    featureProfile_ = nullptr;
    maxBindGroups_ = 0;
    maxPushConstantBytes_ = 0;
    device_ = VK_NULL_HANDLE;
}

auto PipelineManager::InitializePipelineCache(const PipelineCacheIdentity& identity,
                                              PipelineCacheSeed seed)
    -> Result<PipelineCacheInitReport> {
    using InitResult = Result<PipelineCacheInitReport>;
    if (cacheInitialized_ || attemptedCreation_ || cacheExported_)
        return InitResult::Err(ErrorCode::InvalidState,
                               "Vulkan pipeline cache must initialize once before PSO creation",
                               ErrorSubsystem::Rendering);
    if (IsDeviceLost())
        return InitResult::Err(ErrorCode::DeviceLost, DeviceLostMessage("InitializePipelineCache"),
                               ErrorSubsystem::Rendering);
    cacheInitialized_ = true;
    cacheProfile_ = identity.backendProfileDigest;
    PipelineCacheInitReport report;
    if (seed.nativeBlob.size() > kPipelineCacheBlobLimit ||
        seed.directory.size() > kPipelineCacheKeyLimit ||
        !IsPipelineCacheDirectoryOrdered(seed.directory) ||
        (seed.nativeBlob.empty() ? !seed.directory.empty()
                                 : !MatchesCacheHeader(seed.nativeBlob, identity))) {
        report.discardReason = "invalid Vulkan pipeline cache header or signature directory";
        seed = {};
    }
    report.seedBytes = seed.nativeBlob.size();
    VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    info.initialDataSize = seed.nativeBlob.size();
    info.pInitialData = seed.nativeBlob.empty() ? nullptr : seed.nativeBlob.data();
    auto result = vkCreatePipelineCache(device_, &info, nullptr, &cache_);
    if (result != VK_SUCCESS && result != VK_ERROR_DEVICE_LOST && info.initialDataSize != 0) {
        report.discardReason = BuildVkErrorMessage("vkCreatePipelineCache(seed)", result);
        seed.directory.clear();
        info.initialDataSize = 0;
        info.pInitialData = nullptr;
        result = vkCreatePipelineCache(device_, &info, nullptr, &cache_);
    }
    if (result == VK_ERROR_DEVICE_LOST) {
        if (callbacks_.recordFailure)
            callbacks_.recordFailure("vkCreatePipelineCache", result);
        return InitResult::Err(MakeVkError("vkCreatePipelineCache", result));
    }
    if (result != VK_SUCCESS) {
        report.discardReason = BuildVkErrorMessage("vkCreatePipelineCache", result);
        cache_ = VK_NULL_HANDLE;
    } else {
        report.available = true;
        report.nativeSeedAccepted = info.initialDataSize != 0;
        cacheDirectory_.insert(seed.directory.begin(), seed.directory.end());
        seedDirectory_ = std::move(seed.directory);
        cacheStats_.seededRecipes = seedDirectory_.size();
    }
    return InitResult::Ok(std::move(report));
}

auto PipelineManager::ExportPipelineCacheData() -> Result<PipelineCacheExport> {
    using ExportResult = Result<PipelineCacheExport>;
    if (cacheExported_ || !std::ranges::all_of(pipelines_, [](const auto& entry) {
            return std::visit([](const auto& pipeline) { return !pipeline.IsValid(); },
                              entry.pipeline);
        }))
        return ExportResult::Err(ErrorCode::InvalidState,
                                 "Vulkan pipeline cache export requires retired PSOs",
                                 ErrorSubsystem::Rendering);
    if (IsDeviceLost())
        return ExportResult::Err(ErrorCode::DeviceLost, DeviceLostMessage("ExportPipelineCache"),
                                 ErrorSubsystem::Rendering);
    cacheExported_ = true;
    if (cache_ == VK_NULL_HANDLE || !cacheDirty_ || !cacheHealthy_)
        return ExportResult::Ok({});
    const auto failure = [&](VkResult result) {
        if (callbacks_.recordFailure)
            callbacks_.recordFailure("vkGetPipelineCacheData", result);
        return ExportResult::Err(MakeVkError("vkGetPipelineCacheData", result));
    };
    PipelineCacheExport output;
    for (int attempt = 0; attempt < 3; ++attempt) {
        std::size_t bytes = 0;
        auto result = vkGetPipelineCacheData(device_, cache_, &bytes, nullptr);
        if (result != VK_SUCCESS)
            return failure(result);
        if (bytes < 32 || bytes > kPipelineCacheBlobLimit)
            return ExportResult::Err(ErrorCode::InvalidData,
                                     "Vulkan pipeline cache size is invalid",
                                     ErrorSubsystem::Rendering);
        output.data.nativeBlob.resize(bytes);
        result = vkGetPipelineCacheData(device_, cache_, &bytes, output.data.nativeBlob.data());
        if (result == VK_INCOMPLETE)
            continue;
        if (result != VK_SUCCESS)
            return failure(result);
        output.data.nativeBlob.resize(bytes);
        output.data.directory.assign(cacheDirectory_.begin(), cacheDirectory_.end());
        return ExportResult::Ok(std::move(output));
    }
    return failure(VK_INCOMPLETE);
}

void PipelineManager::ObserveCreation(const PipelineCreation& creation, PipelineDomain domain,
                                      bool created) {
    if (creation.prewarm) {
        ++cacheStats_.prewarmCandidates;
        if (!creation.attempted)
            return;
        ++cacheStats_.prewarmAttempted;
        cacheStats_.prewarmNs += creation.elapsedNs;
        if (created)
            ++cacheStats_.prewarmedPipelines;
    }
    cacheStats_.nativeCreateNs += creation.elapsedNs;
    cacheStats_.slowestNativeNs = std::max(cacheStats_.slowestNativeNs, creation.elapsedNs);
    if (!created) {
        if (creation.result == VK_ERROR_DEVICE_LOST && callbacks_.recordFailure)
            callbacks_.recordFailure("vkCreatePipelines", creation.result);
        return;
    }
    if (!creation.recipe)
        return;
    const auto flags = creation.feedback.flags;
    if ((flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) == 0) {
        ++cacheStats_.unknown;
    } else if ((flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT) != 0) {
        ++cacheStats_.confirmedHits;
        ++(domain == PipelineDomain::Graphics ? cacheStats_.graphicsHits : cacheStats_.computeHits);
    } else {
        ++cacheStats_.misses;
    }
    const auto signature = creation.recipe->Signature();
    if (cacheDirectory_.size() < kPipelineCacheKeyLimit)
        cacheDirty_ |= cacheDirectory_.insert(signature).second;
    else if (!cacheDirectory_.contains(signature))
        cacheHealthy_ = false;
}

auto PipelineManager::CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<ShaderHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<ShaderHandle>::Err(ErrorCode::DeviceLost,
                                         DeviceLostMessage("CreateShaderModule"),
                                         duct::ErrorSubsystem::Rendering);
    }

    DUCT_TRY(rhi::Validate(desc));
    if (desc.format != ShaderBytecodeFormat::Spirv) {
        return Result<ShaderHandle>::Err(
            ErrorCode::InvalidData,
            "VulkanPipelineManager::CreateShaderModule: only SPIR-V bytecode is supported",
            duct::ErrorSubsystem::Rendering);
    }

    auto shaderResult = ShaderModule::Create(device_, ToVkShaderStage(desc.stage), desc.bytecode,
                                             desc.entryPoint, desc.debugName);
    if (shaderResult.IsErr()) {
        return Result<ShaderHandle>::Err(std::move(shaderResult).TakeError());
    }

    auto shader = std::move(shaderResult).Unwrap();
    const auto digest = core::Sha256(desc.bytecode);

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freeShaderIndices_.empty()) {
        index = freeShaderIndices_.back();
        freeShaderIndices_.pop_back();
        generation = ++shaders_[index].generation;
        shaders_[index].shader = std::move(shader);
        shaders_[index].digest = digest;
    } else {
        index = static_cast<std::uint32_t>(shaders_.size());
        shaders_.push_back({std::move(shader), generation, digest});
    }

    return Result<ShaderHandle>::Ok(ShaderHandle(index, generation));
}

void PipelineManager::DestroyShaderModule(ShaderHandle handle) noexcept {
    if (!handle.IsValid() || handle.index >= shaders_.size()) {
        return;
    }

    auto& entry = shaders_[handle.index];
    if (entry.generation != handle.generation) {
        return;
    }

    entry.shader = ShaderModule{};
    ++entry.generation;
    freeShaderIndices_.push_back(handle.index);
}

auto PipelineManager::GetShaderModule(ShaderHandle handle)
    -> Result<std::reference_wrapper<ShaderModule>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<ShaderModule>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<ShaderModule>>::Err(
            ErrorCode::InvalidData, "Invalid shader handle", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<ShaderModule>>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("GetShaderModule"),
            duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= shaders_.size()) {
        return Result<std::reference_wrapper<ShaderModule>>::Err(
            ErrorCode::InvalidData, "Shader handle index is out of range",
            duct::ErrorSubsystem::Rendering);
    }
    auto& entry = shaders_[handle.index];
    if (entry.generation != handle.generation || !entry.shader.IsValid()) {
        return Result<std::reference_wrapper<ShaderModule>>::Err(
            ErrorCode::InvalidData, "Shader handle is stale or destroyed",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<ShaderModule>>::Ok(std::ref(entry.shader));
}

auto PipelineManager::CreatePipelineLayout(const PipelineLayoutDesc& desc)
    -> Result<PipelineHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<PipelineHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                           duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<PipelineHandle>::Err(ErrorCode::DeviceLost,
                                           DeviceLostMessage("CreatePipelineLayout"),
                                           duct::ErrorSubsystem::Rendering);
    }

    DUCT_TRY(rhi::Validate(desc));
    if (desc.bindGroupLayouts.size() > maxBindGroups_) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData,
            "PipelineLayoutDesc: bind group layout count exceeds Vulkan device limit",
            duct::ErrorSubsystem::Rendering);
    }
    for (const auto& pcRange : desc.pushConstantRanges) {
        const auto end =
            static_cast<std::uint64_t>(pcRange.offset) + static_cast<std::uint64_t>(pcRange.size);
        if (end > maxPushConstantBytes_) {
            return Result<PipelineHandle>::Err(
                ErrorCode::InvalidData,
                "PipelineLayoutDesc: push constant range exceeds Vulkan device limit",
                duct::ErrorSubsystem::Rendering);
        }
    }

    std::vector<VkDescriptorSetLayout> vkLayouts;
    vkLayouts.reserve(desc.bindGroupLayouts.size());
    std::vector<BindGroupLayoutHandle> bindGroupLayouts;
    bindGroupLayouts.reserve(desc.bindGroupLayouts.size());
    std::vector<core::Sha256Digest> groupDigests;
    groupDigests.reserve(desc.bindGroupLayouts.size());
    for (const auto& descriptorLayout : desc.bindGroupLayouts) {
        auto layoutResult = callbacks_.getDescriptorLayout(descriptorLayout);
        if (layoutResult.IsErr()) {
            return duct::PropagateError(std::move(layoutResult).TakeError(), "PipelineLayoutDesc");
        }
        vkLayouts.push_back(layoutResult.Unwrap().get().GetVkDescriptorSetLayout());
        groupDigests.push_back(layoutResult.Unwrap().get().Digest());
        bindGroupLayouts.push_back(descriptorLayout);
    }

    std::vector<VkPushConstantRange> vkPushConstantRanges;
    vkPushConstantRanges.reserve(desc.pushConstantRanges.size());
    for (const auto& pcRange : desc.pushConstantRanges) {
        VkPushConstantRange vkRange{};
        vkRange.stageFlags = ToVkShaderStageFlags(pcRange.stages);
        vkRange.offset = pcRange.offset;
        vkRange.size = pcRange.size;
        vkPushConstantRanges.push_back(vkRange);
    }

    auto layoutResult = PipelineLayout::Create(device_, vkLayouts, vkPushConstantRanges,
                                               desc.pushConstantRanges, desc.debugName);
    if (layoutResult.IsErr()) {
        return Result<PipelineHandle>::Err(std::move(layoutResult).TakeError());
    }

    auto layout = std::move(layoutResult).Unwrap();
    const auto digest = DescribePipelineLayout(groupDigests, desc.pushConstantRanges);

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freePipelineLayoutIndices_.empty()) {
        index = freePipelineLayoutIndices_.back();
        freePipelineLayoutIndices_.pop_back();
        generation = ++pipelineLayouts_[index].generation;
        pipelineLayouts_[index].layout = std::move(layout);
        pipelineLayouts_[index].bindGroupLayouts = std::move(bindGroupLayouts);
        pipelineLayouts_[index].digest = digest;
    } else {
        index = static_cast<std::uint32_t>(pipelineLayouts_.size());
        pipelineLayouts_.push_back(
            {std::move(layout), std::move(bindGroupLayouts), generation, digest});
    }

    return Result<PipelineHandle>::Ok(PipelineHandle(index, generation));
}

void PipelineManager::DestroyPipelineLayout(PipelineHandle handle) noexcept {
    if (!handle.IsValid() || handle.index >= pipelineLayouts_.size()) {
        return;
    }

    auto& entry = pipelineLayouts_[handle.index];
    if (entry.generation != handle.generation) {
        return;
    }

    entry.layout = PipelineLayout{};
    entry.bindGroupLayouts.clear();
    ++entry.generation;
    freePipelineLayoutIndices_.push_back(handle.index);
}

auto PipelineManager::GetPipelineLayout(PipelineHandle handle)
    -> Result<std::reference_wrapper<PipelineLayout>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<PipelineLayout>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<PipelineLayout>>::Err(ErrorCode::InvalidData,
                                                                   "Invalid pipeline layout handle",
                                                                   duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<PipelineLayout>>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("GetPipelineLayout"),
            duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= pipelineLayouts_.size()) {
        return Result<std::reference_wrapper<PipelineLayout>>::Err(
            ErrorCode::InvalidData, "Pipeline layout handle index is out of range",
            duct::ErrorSubsystem::Rendering);
    }
    auto& entry = pipelineLayouts_[handle.index];
    if (entry.generation != handle.generation || !entry.layout.IsValid()) {
        return Result<std::reference_wrapper<PipelineLayout>>::Err(
            ErrorCode::InvalidData, "Pipeline layout handle is stale or destroyed",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<PipelineLayout>>::Ok(std::ref(entry.layout));
}

auto PipelineManager::GetPipelineLayoutBindGroupLayouts(PipelineHandle handle) const
    -> Result<std::reference_wrapper<const std::vector<BindGroupLayoutHandle>>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<const std::vector<BindGroupLayoutHandle>>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<const std::vector<BindGroupLayoutHandle>>>::Err(
            ErrorCode::InvalidData, "Invalid pipeline layout handle",
            duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<const std::vector<BindGroupLayoutHandle>>>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("GetPipelineLayoutBindGroupLayouts"),
            duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= pipelineLayouts_.size()) {
        return Result<std::reference_wrapper<const std::vector<BindGroupLayoutHandle>>>::Err(
            ErrorCode::InvalidData, "Pipeline layout handle index is out of range",
            duct::ErrorSubsystem::Rendering);
    }
    const auto& entry = pipelineLayouts_[handle.index];
    if (entry.generation != handle.generation || !entry.layout.IsValid()) {
        return Result<std::reference_wrapper<const std::vector<BindGroupLayoutHandle>>>::Err(
            ErrorCode::InvalidData, "Pipeline layout handle is stale or destroyed",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<const std::vector<BindGroupLayoutHandle>>>::Ok(
        std::cref(entry.bindGroupLayouts));
}

auto PipelineManager::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
    -> Result<PipelineHandle> {
    if (cacheExported_)
        return Result<PipelineHandle>::Err(ErrorCode::InvalidState,
                                           "Vulkan PSO creation after pipeline cache export",
                                           ErrorSubsystem::Rendering);
    attemptedCreation_ = true;
    if (device_ == VK_NULL_HANDLE) {
        return Result<PipelineHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                           duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<PipelineHandle>::Err(ErrorCode::DeviceLost,
                                           DeviceLostMessage("CreateGraphicsPipeline"),
                                           duct::ErrorSubsystem::Rendering);
    }

    DUCT_TRY(rhi::Validate(desc));
    DUCT_TRY(ValidateGraphicsPipelineSupport(desc, *featureProfile_));

    auto vertModule = GetShaderModule(desc.vertexShader);
    if (vertModule.IsErr()) {
        return duct::PropagateError(std::move(vertModule).TakeError(), "GraphicsPipelineDesc");
    }
    VkShaderModule fragmentModule = VK_NULL_HANDLE;
    const char* fragmentEntryPoint = nullptr;
    if (desc.fragmentShader.IsValid()) {
        DUCT_TRY_ASSIGN(auto fragModule, GetShaderModule(desc.fragmentShader));
        fragmentModule = fragModule.get().GetVkShaderModule();
        fragmentEntryPoint = fragModule.get().GetEntryPoint();
    }
    auto pipelineLayout = GetPipelineLayout(desc.pipelineLayout);
    if (pipelineLayout.IsErr()) {
        return duct::PropagateError(std::move(pipelineLayout).TakeError(), "GraphicsPipelineDesc");
    }

    const VkFormat vkFormat = ToVkFormat(desc.colorAttachmentFormat);
    if (desc.colorAttachmentFormat != Format::Undefined && vkFormat == VK_FORMAT_UNDEFINED) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData, "GraphicsPipelineDesc: unsupported color attachment format",
            duct::ErrorSubsystem::Rendering);
    }

    std::vector<VkVertexInputBindingDescription> vkBindings;
    std::vector<VkVertexInputAttributeDescription> vkAttrs;
    for (const auto& vb : desc.vertexBuffers) {
        VkVertexInputBindingDescription binding{};
        binding.binding = vb.binding;
        binding.stride = vb.stride;
        binding.inputRate = vb.stepMode == VertexStepMode::PerInstance
                                ? VK_VERTEX_INPUT_RATE_INSTANCE
                                : VK_VERTEX_INPUT_RATE_VERTEX;
        vkBindings.push_back(binding);
        for (const auto& attr : vb.attributes) {
            VkVertexInputAttributeDescription vkAttr{};
            vkAttr.location = attr.location;
            vkAttr.binding = vb.binding;
            vkAttr.format = ToVkVertexFormat(attr.format);
            vkAttr.offset = attr.offset;
            vkAttrs.push_back(vkAttr);
        }
    }

    auto& vertexShader = vertModule.Unwrap().get();
    auto& pipelineLayoutRef = pipelineLayout.Unwrap().get();

    GraphicsPipeline::CreateInfo createInfo{};
    createInfo.device = device_;
    createInfo.vertexShader = vertexShader.GetVkShaderModule();
    createInfo.fragmentShader = fragmentModule;
    createInfo.vertexEntryPoint = vertexShader.GetEntryPoint();
    createInfo.fragmentEntryPoint = fragmentEntryPoint;
    createInfo.pipelineLayout = pipelineLayoutRef.GetVkPipelineLayout();
    createInfo.colorAttachmentFormat = vkFormat;
    createInfo.topology = ToVkTopology(desc.topology);
    createInfo.vertexBindings = std::move(vkBindings);
    createInfo.vertexAttributes = std::move(vkAttrs);
    createInfo.debugName = desc.debugName;
    createInfo.depthTestEnable = desc.depthStencil.depthTestEnable;
    createInfo.depthWriteEnable = desc.depthStencil.depthWriteEnable;
    createInfo.depthCompareOp = ConvertCompareOp(desc.depthStencil.depthCompareOp);
    createInfo.depthAttachmentFormat = ToVkFormat(desc.depthStencil.depthAttachmentFormat);
    createInfo.colorBlendAttachment = ToVkColorBlendAttachment(desc.colorBlend);
    createInfo.polygonMode = ToVkPolygonMode(desc.fillMode);
    createInfo.cullMode = ToVkCullMode(desc.cullMode);
    createInfo.frontFace = ToVkFrontFace(desc.frontFace);
    createInfo.width = 1;
    createInfo.height = 1;

    const bool prewarm = desc.creationMode == rhi::detail::PipelineCreationMode::PrewarmIfSeen;
    PipelineCreation creation{.cache = cache_, .seedDirectory = seedDirectory_, .prewarm = prewarm};
    PipelineRecipeWriter recipe;
    if (cache_ != VK_NULL_HANDLE) {
        const PipelineShaderRecipe vertex{ShaderStage::Vertex, ShaderBytecodeFormat::Spirv,
                                          shaders_[desc.vertexShader.index].digest,
                                          createInfo.vertexEntryPoint};
        const auto fragment =
            fragmentModule == VK_NULL_HANDLE
                ? std::nullopt
                : std::optional{PipelineShaderRecipe{
                      ShaderStage::Fragment, ShaderBytecodeFormat::Spirv,
                      shaders_[desc.fragmentShader.index].digest, createInfo.fragmentEntryPoint}};
        recipe = BeginPipelineRecipe(Backend::Vulkan, PipelineDomain::Graphics, cacheProfile_,
                                     pipelineLayouts_[desc.pipelineLayout.index].digest, vertex,
                                     fragment ? &*fragment : nullptr);
        AppendGraphicsRecipe(recipe, desc);
        creation.recipe = &recipe;
    }
    auto created = GraphicsPipeline::Create(createInfo, &creation);
    ObserveCreation(creation, PipelineDomain::Graphics, created.IsOk());
    if (prewarm &&
        (!creation.attempted || (created.IsErr() && creation.result != VK_ERROR_DEVICE_LOST)))
        return Result<PipelineHandle>::Ok({});
    DUCT_TRY_ASSIGN(auto pipeline, std::move(created));

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freePipelineIndices_.empty()) {
        index = freePipelineIndices_.back();
        freePipelineIndices_.pop_back();
        generation = ++pipelines_[index].generation;
        pipelines_[index].pipeline = std::move(pipeline);
        pipelines_[index].prewarmed = prewarm;
    } else {
        index = static_cast<std::uint32_t>(pipelines_.size());
        pipelines_.push_back({std::move(pipeline), generation, prewarm});
    }

    return Result<PipelineHandle>::Ok(PipelineHandle(index, generation));
}

void PipelineManager::DestroyGraphicsPipeline(PipelineHandle handle) noexcept {
    if (!handle.IsValid() || handle.index >= pipelines_.size()) {
        return;
    }

    auto& entry = pipelines_[handle.index];
    if (entry.generation != handle.generation ||
        !std::holds_alternative<GraphicsPipeline>(entry.pipeline)) {
        return;
    }

    entry.pipeline = GraphicsPipeline{};
    ++entry.generation;
    freePipelineIndices_.push_back(handle.index);
}

auto PipelineManager::GetGraphicsPipeline(PipelineHandle handle)
    -> Result<std::reference_wrapper<GraphicsPipeline>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<GraphicsPipeline>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<GraphicsPipeline>>::Err(
            ErrorCode::InvalidData, "Invalid graphics pipeline handle",
            duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<GraphicsPipeline>>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("GetGraphicsPipeline"),
            duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= pipelines_.size()) {
        return Result<std::reference_wrapper<GraphicsPipeline>>::Err(
            ErrorCode::InvalidData, "Graphics pipeline handle index is out of range",
            duct::ErrorSubsystem::Rendering);
    }
    auto& entry = pipelines_[handle.index];
    if (entry.generation != handle.generation ||
        !std::holds_alternative<GraphicsPipeline>(entry.pipeline) ||
        !std::get<GraphicsPipeline>(entry.pipeline).IsValid()) {
        return Result<std::reference_wrapper<GraphicsPipeline>>::Err(
            ErrorCode::InvalidData, "Graphics pipeline handle is stale or destroyed",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<GraphicsPipeline>>::Ok(
        std::ref(std::get<GraphicsPipeline>(entry.pipeline)));
}

auto PipelineManager::CreateComputePipeline(const ComputePipelineDesc& desc)
    -> Result<PipelineHandle> {
    if (cacheExported_)
        return Result<PipelineHandle>::Err(ErrorCode::InvalidState,
                                           "Vulkan PSO creation after pipeline cache export",
                                           ErrorSubsystem::Rendering);
    attemptedCreation_ = true;
    if (device_ == VK_NULL_HANDLE) {
        return Result<PipelineHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                           ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<PipelineHandle>::Err(ErrorCode::DeviceLost,
                                           DeviceLostMessage("CreateComputePipeline"),
                                           ErrorSubsystem::Rendering);
    }
    DUCT_TRY(rhi::Validate(desc));
    DUCT_TRY_ASSIGN(auto shader, GetShaderModule(desc.computeShader));
    DUCT_TRY_ASSIGN(auto layout, GetPipelineLayout(desc.pipelineLayout));
    if (shader.get().GetStage() != VK_SHADER_STAGE_COMPUTE_BIT) {
        return Result<PipelineHandle>::Err(ErrorCode::InvalidData,
                                           "CreateComputePipeline: shader stage must be Compute",
                                           ErrorSubsystem::Rendering);
    }
    const bool prewarm = desc.creationMode == rhi::detail::PipelineCreationMode::PrewarmIfSeen;
    PipelineCreation creation{.cache = cache_, .seedDirectory = seedDirectory_, .prewarm = prewarm};
    PipelineRecipeWriter recipe;
    if (cache_ != VK_NULL_HANDLE) {
        const PipelineShaderRecipe stage{ShaderStage::Compute, ShaderBytecodeFormat::Spirv,
                                         shaders_[desc.computeShader.index].digest,
                                         shader.get().GetEntryPoint()};
        recipe = BeginPipelineRecipe(Backend::Vulkan, PipelineDomain::Compute, cacheProfile_,
                                     pipelineLayouts_[desc.pipelineLayout.index].digest, stage);
        creation.recipe = &recipe;
    }
    auto created = ComputePipeline::Create(
        device_, shader.get().GetVkShaderModule(), shader.get().GetEntryPoint(),
        layout.get().GetVkPipelineLayout(), desc.pipelineLayout, desc.debugName, &creation);
    ObserveCreation(creation, PipelineDomain::Compute, created.IsOk());
    if (prewarm &&
        (!creation.attempted || (created.IsErr() && creation.result != VK_ERROR_DEVICE_LOST)))
        return Result<PipelineHandle>::Ok({});
    DUCT_TRY_ASSIGN(auto pipeline, std::move(created));
    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freePipelineIndices_.empty()) {
        index = freePipelineIndices_.back();
        freePipelineIndices_.pop_back();
        generation = ++pipelines_[index].generation;
        pipelines_[index].pipeline = std::move(pipeline);
        pipelines_[index].prewarmed = prewarm;
    } else {
        index = static_cast<std::uint32_t>(pipelines_.size());
        pipelines_.push_back({std::move(pipeline), generation, prewarm});
    }

    return Result<PipelineHandle>::Ok(PipelineHandle(index, generation));
}

void PipelineManager::DestroyComputePipeline(PipelineHandle handle) noexcept {
    if (!handle.IsValid() || handle.index >= pipelines_.size()) {
        return;
    }

    auto& entry = pipelines_[handle.index];
    if (entry.generation != handle.generation ||
        !std::holds_alternative<ComputePipeline>(entry.pipeline)) {
        return;
    }

    entry.pipeline = ComputePipeline{};
    ++entry.generation;
    freePipelineIndices_.push_back(handle.index);
}

void PipelineManager::ObservePipelineBind(PipelineHandle handle) noexcept {
    // Command recording calls this only after resolving and binding the live PSO.
    if (std::exchange(pipelines_[handle.index].prewarmed, false))
        ++cacheStats_.prewarmedThenUsed;
}

auto PipelineManager::GetComputePipeline(PipelineHandle handle)
    -> Result<std::reference_wrapper<ComputePipeline>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<ComputePipeline>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        return Result<std::reference_wrapper<ComputePipeline>>::Err(
            ErrorCode::InvalidData, "Invalid compute pipeline handle",
            duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<ComputePipeline>>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("GetComputePipeline"),
            duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= pipelines_.size()) {
        return Result<std::reference_wrapper<ComputePipeline>>::Err(
            ErrorCode::InvalidData, "Compute pipeline handle index is out of range",
            duct::ErrorSubsystem::Rendering);
    }
    auto& entry = pipelines_[handle.index];
    if (entry.generation != handle.generation ||
        !std::holds_alternative<ComputePipeline>(entry.pipeline) ||
        !std::get<ComputePipeline>(entry.pipeline).IsValid()) {
        return Result<std::reference_wrapper<ComputePipeline>>::Err(
            ErrorCode::InvalidData, "Compute pipeline handle is stale or destroyed",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<ComputePipeline>>::Ok(
        std::ref(std::get<ComputePipeline>(entry.pipeline)));
}

auto PipelineManager::ValidateCallbacks() const -> Result<void> {
    if (!callbacks_.isDeviceLost || !callbacks_.deviceLostMessage ||
        !callbacks_.getDescriptorLayout) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanPipelineManager::Init: missing required callback",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto PipelineManager::IsDeviceLost() const noexcept -> bool {
    return callbacks_.isDeviceLost();
}

auto PipelineManager::DeviceLostMessage(const char* operation) const -> std::string {
    return callbacks_.deviceLostMessage(operation);
}

} // namespace duct::rhi::vulkan
