#include "engine/rendering/vulkan/vk_descriptor_binder.h"

#include "engine/rendering/vulkan/resources/vk_sampler.h"
#include "engine/rendering/vulkan/vk_buffer.h"
#include "engine/rendering/vulkan/vk_common.h"
#include "engine/rendering/vulkan/vk_texture.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <utility>

namespace duct::rhi::vulkan {

namespace {

[[nodiscard]] auto ToVkWriteDescriptorType(BindingType type) -> Result<VkDescriptorType> {
    switch (type) {
    case BindingType::StorageBuffer:
    case BindingType::ReadOnlyStorageBuffer:
        return Result<VkDescriptorType>::Ok(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
    case BindingType::UniformBuffer:
        return Result<VkDescriptorType>::Ok(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
    case BindingType::StorageTexture:
        return Result<VkDescriptorType>::Ok(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    case BindingType::AccelerationStructure:
        return Result<VkDescriptorType>::Ok(VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR);
    case BindingType::CombinedImageSampler:
        return Result<VkDescriptorType>::Ok(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    case BindingType::SampledTexture:
        return Result<VkDescriptorType>::Ok(VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    case BindingType::Sampler:
        return Result<VkDescriptorType>::Ok(VK_DESCRIPTOR_TYPE_SAMPLER);
    }
    return Result<VkDescriptorType>::Err(ErrorCode::InvalidData,
                                         "UpdateBindGroup: unsupported binding type",
                                         duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto FindBindingEntry(const std::vector<BindGroupLayoutEntry>& bindings,
                                    std::uint32_t binding) noexcept -> const BindGroupLayoutEntry* {
    for (const auto& entry : bindings) {
        if (entry.binding == binding) {
            return &entry;
        }
    }
    return nullptr;
}

} // namespace

DescriptorBinder::~DescriptorBinder() {
    Shutdown();
}

auto DescriptorBinder::Init(DescriptorBinderInitInfo info) -> Result<void> {
    Shutdown();

    device_ = info.device;
    uniformBufferOffsetAlignment_ = info.uniformBufferOffsetAlignment;
    maxUniformBufferRange_ = info.maxUniformBufferRange;
    storageBufferOffsetAlignment_ = info.storageBufferOffsetAlignment;
    maxStorageBufferRange_ = info.maxStorageBufferRange;
    callbacks_ = std::move(info.callbacks);

    if (device_ == VK_NULL_HANDLE || uniformBufferOffsetAlignment_ == 0 ||
        maxUniformBufferRange_ == 0) {
        Shutdown();
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "VulkanDescriptorBinder::Init: requires a device and uniform buffer limits",
            duct::ErrorSubsystem::Rendering);
    }
    auto callbackResult = ValidateCallbacks();
    if (callbackResult.IsErr()) {
        Shutdown();
        return callbackResult;
    }
    if (info.indexedVersions != 0) {
        indexedTable_ = info.indexedTable;
        const std::array sizes{
            VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, info.indexedVersions},
            VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                                 info.indexedVersions * indexedTable_.sampledTextures},
            VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_SAMPLER,
                                 info.indexedVersions * indexedTable_.samplers}};
        const VkDescriptorPoolCreateInfo poolInfo{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT |
                     VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
            .maxSets = info.indexedVersions,
            .poolSizeCount = static_cast<std::uint32_t>(sizes.size()),
            .pPoolSizes = sizes.data()};
        const auto result = vkCreateDescriptorPool(device_, &poolInfo, nullptr, &indexedPool_);
        if (result != VK_SUCCESS) {
            return Result<void>::Err(
                MakeVkError("vkCreateDescriptorPool(indexed material table)", result));
        }
        indexedVersions_.resize(info.indexedVersions);
    }
    return Result<void>::Ok();
}

void DescriptorBinder::Shutdown() noexcept {
    descriptorSets_.clear();
    freeDescriptorSetIndices_.clear();
    descriptorPoolManager_.Destroy();
    if (indexedPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, indexedPool_, nullptr);
        indexedPool_ = VK_NULL_HANDLE;
    }
    indexedVersions_.clear();

    for (auto& entry : bindGroupLayouts_) {
        entry.layout = DescriptorLayout{};
        entry.bindings.clear();
        entry.inUse = false;
    }
    bindGroupLayouts_.clear();
    freeDescriptorLayoutIndices_.clear();

    callbacks_ = {};
    device_ = VK_NULL_HANDLE;
}

auto DescriptorBinder::CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
    -> Result<BindGroupLayoutHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<BindGroupLayoutHandle>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<BindGroupLayoutHandle>::Err(ErrorCode::DeviceLost,
                                                  DeviceLostMessage("CreateBindGroupLayout"),
                                                  duct::ErrorSubsystem::Rendering);
    }

    if (!callbacks_.getTlas && std::ranges::any_of(desc.bindings, [](const auto& binding) {
            return binding.type == BindingType::AccelerationStructure;
        })) {
        return Result<BindGroupLayoutHandle>::Err(ErrorCode::InvalidData,
                                                  "Vulkan inline ray query is unavailable",
                                                  ErrorSubsystem::Rendering);
    }
    if (desc.mode == DescriptorLayoutMode::Indexed) {
        DUCT_TRY(ValidateIndexedTableLayout(desc, indexedTable_, indexedVersions_.size()));
    }
    DUCT_TRY_ASSIGN(auto layout, DescriptorLayout::Create(device_, desc));
    std::vector<BindGroupLayoutEntry> bindings(desc.bindings.begin(), desc.bindings.end());

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freeDescriptorLayoutIndices_.empty()) {
        index = freeDescriptorLayoutIndices_.back();
        freeDescriptorLayoutIndices_.pop_back();
        generation = ++bindGroupLayouts_[index].generation;
        bindGroupLayouts_[index].layout = std::move(layout);
        bindGroupLayouts_[index].bindings = std::move(bindings);
        bindGroupLayouts_[index].inUse = true;
        bindGroupLayouts_[index].mode = desc.mode;
    } else {
        index = static_cast<std::uint32_t>(bindGroupLayouts_.size());
        bindGroupLayouts_.push_back(
            {std::move(layout), std::move(bindings), generation, true, desc.mode});
    }

    return Result<BindGroupLayoutHandle>::Ok(BindGroupLayoutHandle(index, generation));
}

void DescriptorBinder::DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept {
    if (!handle.IsValid() || handle.index >= bindGroupLayouts_.size()) {
        return;
    }

    auto& entry = bindGroupLayouts_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse) {
        return;
    }

    entry.layout = DescriptorLayout{};
    entry.bindings.clear();
    entry.inUse = false;
    ++entry.generation;
    freeDescriptorLayoutIndices_.push_back(handle.index);
}

auto DescriptorBinder::GetDescriptorLayout(BindGroupLayoutHandle handle)
    -> Result<std::reference_wrapper<DescriptorLayout>> {
    return GetDescriptorLayoutEntry(handle, "GetDescriptorLayout").Map([&](auto slot) {
        return std::ref(slot.get().layout);
    });
}

auto DescriptorBinder::AllocateBindGroup(BindGroupLayoutHandle layout,
                                         std::optional<std::uint32_t> version)
    -> Result<BindGroupHandle> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<BindGroupHandle>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                            duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<BindGroupHandle>::Err(ErrorCode::DeviceLost,
                                            DeviceLostMessage("AllocateBindGroup"),
                                            duct::ErrorSubsystem::Rendering);
    }

    DUCT_TRY_ASSIGN(auto layoutEntry, GetDescriptorLayoutEntry(layout, "AllocateBindGroup"));
    const bool indexed = layoutEntry.get().mode == DescriptorLayoutMode::Indexed;
    if (indexed != version.has_value() ||
        (version && (*version >= indexedVersions_.size() || indexedVersions_[*version]))) {
        return Result<BindGroupHandle>::Err(
            ErrorCode::InvalidData, "Vulkan indexed bind group requires a free reserved version",
            ErrorSubsystem::Rendering);
    }

    if (!indexed && !descriptorPoolManager_.IsValid()) {
        DescriptorPoolBudget budget{};
        budget.sampledImagesPerPool = budget.setsPerPool;
        budget.samplersPerPool = budget.setsPerPool;
        if (callbacks_.getTlas)
            budget.accelerationStructuresPerPool = budget.setsPerPool;
        auto managerResult = DescriptorPoolManager::Create(device_, budget);
        if (managerResult.IsErr()) {
            return Result<BindGroupHandle>::Err(std::move(managerResult).TakeError());
        }
        descriptorPoolManager_ = std::move(managerResult).Unwrap();
    }

    VkDescriptorSetLayout vkLayout = layoutEntry.get().layout.GetVkDescriptorSetLayout();
    DescriptorSetAllocation allocation{};
    if (indexed) {
        const VkDescriptorSetAllocateInfo info{.sType =
                                                   VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                               .descriptorPool = indexedPool_,
                                               .descriptorSetCount = 1,
                                               .pSetLayouts = &vkLayout};
        const auto result = vkAllocateDescriptorSets(device_, &info, &allocation.set);
        if (result != VK_SUCCESS) {
            return Result<BindGroupHandle>::Err(
                MakeVkError("vkAllocateDescriptorSets(indexed material table)", result));
        }
        indexedVersions_[*version] = true;
    } else {
        DUCT_TRY_ASSIGN(allocation, descriptorPoolManager_.Allocate(vkLayout));
    }
    std::size_t elementCount = 0;
    for (const auto& binding : layoutEntry.get().bindings)
        elementCount += binding.count;
    std::vector<bool> initialized(elementCount, false);

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freeDescriptorSetIndices_.empty()) {
        index = freeDescriptorSetIndices_.back();
        freeDescriptorSetIndices_.pop_back();
        generation = ++descriptorSets_[index].generation;
        descriptorSets_[index].initialized = std::move(initialized);
        descriptorSets_[index].vkSet = allocation.set;
        descriptorSets_[index].descriptorPoolIndex = allocation.poolIndex;
        descriptorSets_[index].layout = layout;
        descriptorSets_[index].inUse = true;
        descriptorSets_[index].version = version;
        descriptorSets_[index].published = false;
    } else {
        index = static_cast<std::uint32_t>(descriptorSets_.size());
        descriptorSets_.push_back({std::move(initialized), allocation.set, allocation.poolIndex,
                                   layout, generation, true, version});
    }

    return Result<BindGroupHandle>::Ok(BindGroupHandle(index, generation));
}

void DescriptorBinder::FreeBindGroup(BindGroupHandle set) noexcept {
    if (!set.IsValid() || set.index >= descriptorSets_.size()) {
        return;
    }

    auto& entry = descriptorSets_[set.index];
    if (entry.generation != set.generation || !entry.inUse) {
        return;
    }

    if (entry.version) {
        const auto result = vkFreeDescriptorSets(device_, indexedPool_, 1, &entry.vkSet);
        if (result != VK_SUCCESS && result != VK_ERROR_DEVICE_LOST) {
            DUCT_LOG_ERROR(log::Category{"Vulkan"}, "vkFreeDescriptorSets(indexed): %d", result);
        }
        indexedVersions_[*entry.version] = false;
        entry.version.reset();
    } else {
        descriptorPoolManager_.Free(
            DescriptorSetAllocation{entry.vkSet, entry.descriptorPoolIndex});
    }
    entry.initialized.clear();
    entry.vkSet = VK_NULL_HANDLE;
    entry.descriptorPoolIndex = 0;
    entry.layout = BindGroupLayoutHandle{};
    entry.inUse = false;
    ++entry.generation;
    freeDescriptorSetIndices_.push_back(set.index);
}

auto DescriptorBinder::GetDescriptorSet(BindGroupHandle handle) -> Result<VkDescriptorSet> {
    return GetDescriptorSetEntry(handle, "GetDescriptorSet").Map([&](auto slot) {
        return slot.get().vkSet;
    });
}

auto DescriptorBinder::ValidateBindGroupBinding(
    std::uint32_t groupIndex, std::span<const BindGroupLayoutHandle> pipelineLayoutSlots,
    BindGroupHandle bindGroup) -> Result<VkDescriptorSet> {
    auto bindGroupEntryResult = GetDescriptorSetEntry(bindGroup, "SetBindGroup");
    if (bindGroupEntryResult.IsErr()) {
        return Result<VkDescriptorSet>::Err(std::move(bindGroupEntryResult).TakeError());
    }
    const auto& bindGroupEntry = bindGroupEntryResult.Unwrap().get();

    auto layoutEntryResult = GetDescriptorLayoutEntry(bindGroupEntry.layout, "SetBindGroup");
    if (layoutEntryResult.IsErr()) {
        return Result<VkDescriptorSet>::Err(std::move(layoutEntryResult).TakeError());
    }

    auto compatibility =
        detail::ValidateBindGroupLayoutSlot(pipelineLayoutSlots, groupIndex, bindGroupEntry.layout);
    if (compatibility.IsErr()) {
        return Result<VkDescriptorSet>::Err(std::move(compatibility).TakeError());
    }

    const bool complete = bindGroupEntry.version
                              ? bindGroupEntry.published
                              : std::ranges::find(bindGroupEntry.initialized, false) ==
                                    bindGroupEntry.initialized.end();
    if (!complete) {
        return Result<VkDescriptorSet>::Err(ErrorCode::InvalidData,
                                            "SetBindGroup: descriptor group is not ready to bind",
                                            ErrorSubsystem::Rendering);
    }
    return Result<VkDescriptorSet>::Ok(bindGroupEntry.vkSet);
}

auto DescriptorBinder::SetIndexedBindGroupPublished(BindGroupHandle group, bool published)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto found, GetDescriptorSetEntry(group, "SetIndexedBindGroupPublished"));
    auto& entry = found.get();
    if (!entry.version)
        return Result<void>::Err(ErrorCode::InvalidData, "Bind group is not indexed",
                                 ErrorSubsystem::Rendering);
    if (published) {
        DUCT_TRY_ASSIGN(auto layout,
                        GetDescriptorLayoutEntry(entry.layout, "SetIndexedBindGroupPublished"));
        std::size_t offset = 0;
        for (const auto& binding : layout.get().bindings) {
            if (binding.type == BindingType::ReadOnlyStorageBuffer) {
                if (!entry.initialized[offset])
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Indexed material record buffer has not been written",
                                             ErrorSubsystem::Rendering);
                break;
            }
            offset += binding.count;
        }
    }
    entry.published = published;
    return Result<void>::Ok();
}

auto DescriptorBinder::CountStorageImages(std::span<const BindGroupLayoutHandle> layouts)
    -> Result<std::uint64_t> {
    std::uint64_t total = 0;
    for (auto layout : layouts) {
        DUCT_TRY_ASSIGN(auto entry, GetDescriptorLayoutEntry(layout, "CreatePipelineLayout"));
        for (const auto& binding : entry.get().bindings) {
            if (binding.type == BindingType::StorageTexture)
                total += binding.count;
        }
    }
    return Result<std::uint64_t>::Ok(total);
}

auto DescriptorBinder::ValidateIndexedPipelineLimits(std::span<const BindGroupLayoutHandle> layouts,
                                                     VkPhysicalDevice physicalDevice)
    -> Result<void> {
    enum Kind { Uniform, StorageBuffer, Image, StorageImage, Sampler, Resources, Count };
    using Counts = std::array<std::uint64_t, Count>;
    // Index 3 covers the pipeline layout as a whole.
    constexpr std::array stages{ShaderStageMask::Vertex, ShaderStageMask::Fragment,
                                ShaderStageMask::Compute};
    std::array<Counts, 4> ordinary{}, total{};
    bool indexed = false;
    const auto add = [](Counts& counts, const BindGroupLayoutEntry& binding) {
        const auto type = binding.type;
        const auto n = binding.count;
        if (type == BindingType::UniformBuffer)
            counts[Uniform] += n;
        if (type == BindingType::StorageBuffer || type == BindingType::ReadOnlyStorageBuffer)
            counts[StorageBuffer] += n;
        if (type == BindingType::SampledTexture || type == BindingType::CombinedImageSampler)
            counts[Image] += n;
        if (type == BindingType::StorageTexture)
            counts[StorageImage] += n;
        if (type == BindingType::Sampler || type == BindingType::CombinedImageSampler)
            counts[Sampler] += n;
        if (type != BindingType::Sampler)
            counts[Resources] += n;
    };
    for (auto handle : layouts) {
        DUCT_TRY_ASSIGN(auto found, GetDescriptorLayoutEntry(handle, "CreatePipelineLayout"));
        const auto& layout = found.get();
        const bool updateAfterBind = layout.mode == DescriptorLayoutMode::Indexed;
        indexed |= updateAfterBind;
        for (const auto& binding : layout.bindings) {
            for (std::size_t i = 0; i < total.size(); ++i) {
                if (i < stages.size() && !HasAnyFlag(binding.stages, stages[i]))
                    continue;
                add(total[i], binding);
                if (!updateAfterBind)
                    add(ordinary[i], binding);
            }
        }
    }
    if (!indexed)
        return Result<void>::Ok();
    VkPhysicalDeviceDescriptorIndexingProperties uab{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES};
    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &uab};
    vkGetPhysicalDeviceProperties2(physicalDevice, &properties);
    const auto& l = properties.properties.limits;
    const Counts ordinaryStage{
        l.maxPerStageDescriptorUniformBuffers, l.maxPerStageDescriptorStorageBuffers,
        l.maxPerStageDescriptorSampledImages,  l.maxPerStageDescriptorStorageImages,
        l.maxPerStageDescriptorSamplers,       l.maxPerStageResources};
    const Counts indexedStage{uab.maxPerStageDescriptorUpdateAfterBindUniformBuffers,
                              uab.maxPerStageDescriptorUpdateAfterBindStorageBuffers,
                              uab.maxPerStageDescriptorUpdateAfterBindSampledImages,
                              uab.maxPerStageDescriptorUpdateAfterBindStorageImages,
                              uab.maxPerStageDescriptorUpdateAfterBindSamplers,
                              uab.maxPerStageUpdateAfterBindResources};
    const Counts ordinarySet{l.maxDescriptorSetUniformBuffers, l.maxDescriptorSetStorageBuffers,
                             l.maxDescriptorSetSampledImages,  l.maxDescriptorSetStorageImages,
                             l.maxDescriptorSetSamplers,       UINT64_MAX};
    const Counts indexedSet{uab.maxDescriptorSetUpdateAfterBindUniformBuffers,
                            uab.maxDescriptorSetUpdateAfterBindStorageBuffers,
                            uab.maxDescriptorSetUpdateAfterBindSampledImages,
                            uab.maxDescriptorSetUpdateAfterBindStorageImages,
                            uab.maxDescriptorSetUpdateAfterBindSamplers,
                            UINT64_MAX};
    constexpr std::array names{"uniform buffers", "storage buffers", "sampled images",
                               "storage images",  "samplers",        "resources"};
    const auto check = [&](const Counts& used, const Counts& available, const char* range,
                           bool pipeline) -> Result<void> {
        for (std::size_t i = 0; i < used.size(); ++i)
            if (used[i] > available[i])
                return Result<void>::Err(ErrorCode::InvalidData,
                                         std::string("Vulkan indexed pipeline ") + range +
                                             (pipeline ? " layout " : " stage ") + names[i] +
                                             ": required=" + std::to_string(used[i]) +
                                             ", available=" + std::to_string(available[i]),
                                         ErrorSubsystem::Rendering);
        return Result<void>::Ok();
    };
    for (std::size_t i = 0; i < stages.size(); ++i) {
        DUCT_TRY(check(ordinary[i], ordinaryStage, "ordinary", false));
        DUCT_TRY(check(total[i], indexedStage, "update-after-bind", false));
    }
    DUCT_TRY(check(ordinary.back(), ordinarySet, "ordinary", true));
    return check(total.back(), indexedSet, "update-after-bind", true);
}

auto DescriptorBinder::UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, DeviceLostMessage("UpdateBindGroup"),
                                 duct::ErrorSubsystem::Rendering);
    }

    if (writes.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UpdateBindGroup: writes must not be empty",
                                 duct::ErrorSubsystem::Rendering);
    }

    std::vector<std::pair<DescriptorSetEntry*, std::size_t>> initializedWrites;
    initializedWrites.reserve(writes.size());
    std::vector<VkWriteDescriptorSet> vkWrites;
    vkWrites.reserve(writes.size());

    std::vector<VkAccelerationStructureKHR> structures;
    std::vector<VkWriteDescriptorSetAccelerationStructureKHR> asWrites;
    structures.reserve(writes.size());
    asWrites.reserve(writes.size());
    std::vector<VkDescriptorBufferInfo> bufferInfos;
    std::vector<VkDescriptorImageInfo> imageInfos;
    bufferInfos.reserve(writes.size());
    imageInfos.reserve(writes.size());

    for (const auto& write : writes) {
        DUCT_TRY(ValidatePayload(write));
        auto setEntryResult = GetDescriptorSetEntry(write.bindGroup, "UpdateBindGroup");
        if (setEntryResult.IsErr()) {
            return Result<void>::Err(std::move(setEntryResult).TakeError());
        }
        auto& setEntry = setEntryResult.Unwrap().get();
        if (setEntry.published)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Cannot update a published indexed descriptor version",
                                     ErrorSubsystem::Rendering);
        auto layoutEntryResult = GetDescriptorLayoutEntry(setEntry.layout, "UpdateBindGroup");
        if (layoutEntryResult.IsErr()) {
            return Result<void>::Err(std::move(layoutEntryResult).TakeError());
        }
        const auto& layoutEntry = layoutEntryResult.Unwrap().get();

        const auto* bindingEntry = FindBindingEntry(layoutEntry.bindings, write.binding);
        if (!bindingEntry) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UpdateBindGroup: binding is not declared by layout",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (bindingEntry->type != write.type) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UpdateBindGroup: write type does not match layout binding",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (write.arrayElement >= bindingEntry->count) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "UpdateBindGroup: array element is outside the layout binding",
                                     duct::ErrorSubsystem::Rendering);
        }

        auto descriptorTypeResult = ToVkWriteDescriptorType(bindingEntry->type);
        if (descriptorTypeResult.IsErr()) {
            return Result<void>::Err(std::move(descriptorTypeResult).TakeError());
        }

        VkWriteDescriptorSet vkWrite{};
        vkWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        vkWrite.dstSet = setEntry.vkSet;
        vkWrite.dstBinding = write.binding;
        vkWrite.dstArrayElement = write.arrayElement;
        vkWrite.descriptorCount = 1;
        vkWrite.descriptorType = descriptorTypeResult.Unwrap();

        switch (bindingEntry->type) {
        case BindingType::SampledTexture: {
            DUCT_TRY_ASSIGN(auto info, callbacks_.getTextureInfo(write.sampledTexture.texture));
            DUCT_TRY(ValidateSampledView(info, bindingEntry->sampledView));
            DUCT_TRY_ASSIGN(auto texture, callbacks_.getTexture(write.sampledTexture.texture));
            imageInfos.push_back({.imageView = texture.get().GetVkImageView(),
                                  .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
            vkWrite.pImageInfo = &imageInfos.back();
            break;
        }
        case BindingType::Sampler: {
            DUCT_TRY_ASSIGN(auto sampler, callbacks_.getSampler(write.sampler.sampler));
            if (sampler.get().IsComparison()) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Indexed sampler cannot use comparison sampling",
                                         ErrorSubsystem::Rendering);
            }
            imageInfos.push_back({.sampler = sampler.get().GetVkSampler()});
            vkWrite.pImageInfo = &imageInfos.back();
            break;
        }
        case BindingType::AccelerationStructure: {
            DUCT_TRY_ASSIGN(const auto tlas, callbacks_.getTlas(write.accelerationStructure));
            structures.push_back(tlas);
            asWrites.push_back({
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
                .accelerationStructureCount = 1,
                .pAccelerationStructures = &structures.back(),
            });
            vkWrite.pNext = &asWrites.back();
            break;
        }
        case BindingType::StorageBuffer:
        case BindingType::ReadOnlyStorageBuffer: {
            DUCT_TRY_ASSIGN(auto buffer, callbacks_.getBuffer(write.buffer.buffer));
            DUCT_TRY_ASSIGN(auto info, callbacks_.getBufferInfo(write.buffer.buffer));
            DUCT_TRY(ValidateStorageBinding(write.buffer, info));
            if (setEntry.version &&
                (write.buffer.offset != 0 ||
                 write.buffer.range != indexedTable_.storageBufferBytes ||
                 write.buffer.stride != IndexedTableReservation::kRecordStride ||
                 info.memoryUsage != MemoryUsage::GpuOnly))
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Vulkan indexed material records must bind the complete GPU-only table",
                    ErrorSubsystem::Rendering);
            if (write.buffer.offset % storageBufferOffsetAlignment_ != 0 ||
                write.buffer.range > maxStorageBufferRange_) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "StorageBuffer: offset or range violates Vulkan device limits",
                    ErrorSubsystem::Rendering);
            }
            bufferInfos.push_back(
                {buffer.get().GetVkBuffer(), write.buffer.offset, write.buffer.range});
            vkWrite.pBufferInfo = &bufferInfos.back();
            break;
        }
        case BindingType::UniformBuffer: {
            auto bufferResult = callbacks_.getBuffer(write.buffer.buffer);
            if (bufferResult.IsErr()) {
                return duct::PropagateError(std::move(bufferResult).TakeError(), "UpdateBindGroup");
            }
            auto& buffer = bufferResult.Unwrap().get();
            auto bufferInfoResult = callbacks_.getBufferInfo(write.buffer.buffer);
            if (bufferInfoResult.IsErr()) {
                return duct::PropagateError(std::move(bufferInfoResult).TakeError(),
                                            "UpdateBindGroup");
            }
            const auto rhiBufferInfo = bufferInfoResult.Unwrap();
            if (!HasAnyFlag(rhiBufferInfo.usage, BufferUsage::Uniform)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "UpdateBindGroup: uniform buffer write requires Uniform usage",
                    duct::ErrorSubsystem::Rendering);
            }
            if (write.buffer.range == 0) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "UpdateBindGroup: uniform buffer range must be > 0",
                                         duct::ErrorSubsystem::Rendering);
            }
            if (write.buffer.offset > rhiBufferInfo.size ||
                write.buffer.range > rhiBufferInfo.size - write.buffer.offset) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "UpdateBindGroup: uniform buffer range exceeds buffer size",
                    duct::ErrorSubsystem::Rendering);
            }

            VkDescriptorBufferInfo bufferInfo{};
            if (write.buffer.offset % uniformBufferOffsetAlignment_ != 0 ||
                write.buffer.range > maxUniformBufferRange_) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "UpdateBindGroup: uniform buffer offset or range violates device limits",
                    ErrorSubsystem::Rendering);
            }
            bufferInfo.buffer = buffer.GetVkBuffer();
            bufferInfo.offset = write.buffer.offset;
            bufferInfo.range = write.buffer.range;

            bufferInfos.push_back(bufferInfo);
            vkWrite.pBufferInfo = &bufferInfos.back();
            break;
        }
        case BindingType::StorageTexture: {
            const auto& binding = write.storageTexture;
            DUCT_TRY_ASSIGN(auto info, callbacks_.getTextureInfo(binding.texture));
            DUCT_TRY(ValidateStorageTextureBinding(binding, info));
            DUCT_TRY_ASSIGN(auto texture, callbacks_.getTexture(binding.texture));
            imageInfos.push_back({.imageView = texture.get().GetStorageView(binding.baseMipLevel),
                                  .imageLayout = VK_IMAGE_LAYOUT_GENERAL});
            vkWrite.pImageInfo = &imageInfos.back();
            break;
        }
        case BindingType::CombinedImageSampler: {
            auto textureResult = callbacks_.getTexture(write.image.texture);
            if (textureResult.IsErr()) {
                return duct::PropagateError(std::move(textureResult).TakeError(),
                                            "UpdateBindGroup");
            }
            auto& texture = textureResult.Unwrap().get();
            auto textureInfoResult = callbacks_.getTextureInfo(write.image.texture);
            if (textureInfoResult.IsErr()) {
                return duct::PropagateError(std::move(textureInfoResult).TakeError(),
                                            "UpdateBindGroup");
            }
            const auto textureInfo = textureInfoResult.Unwrap();
            if (!HasAnyFlag(textureInfo.usage, TextureUsage::Sampled)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "UpdateBindGroup: sampled image write requires Sampled texture usage",
                    duct::ErrorSubsystem::Rendering);
            }

            auto samplerResult = callbacks_.getSampler(write.image.sampler);
            if (samplerResult.IsErr()) {
                return duct::PropagateError(std::move(samplerResult).TakeError(),
                                            "UpdateBindGroup");
            }
            auto& sampler = samplerResult.Unwrap().get();

            VkDescriptorImageInfo imageInfo{};
            imageInfo.sampler = sampler.GetVkSampler();
            imageInfo.imageView = texture.GetVkImageView();
            imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

            imageInfos.push_back(imageInfo);
            vkWrite.pImageInfo = &imageInfos.back();
            break;
        }
        }

        std::size_t element = write.arrayElement;
        for (const auto& binding : layoutEntry.bindings) {
            if (binding.binding == write.binding)
                break;
            element += binding.count;
        }
        initializedWrites.emplace_back(&setEntry, element);
        vkWrites.push_back(vkWrite);
    }

    vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(vkWrites.size()), vkWrites.data(), 0,
                           nullptr);
    for (const auto& [entry, element] : initializedWrites)
        entry->initialized[element] = true;
    return Result<void>::Ok();
}

auto DescriptorBinder::ValidateCallbacks() const -> Result<void> {
    if (!callbacks_.isDeviceLost || !callbacks_.deviceLostMessage || !callbacks_.getBuffer ||
        !callbacks_.getBufferInfo || !callbacks_.getTexture || !callbacks_.getTextureInfo ||
        !callbacks_.getSampler) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanDescriptorBinder::Init: missing required callback",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto DescriptorBinder::IsDeviceLost() const noexcept -> bool {
    return callbacks_.isDeviceLost();
}

auto DescriptorBinder::DeviceLostMessage(const char* operation) const -> std::string {
    return callbacks_.deviceLostMessage(operation);
}

auto DescriptorBinder::GetDescriptorLayoutEntry(BindGroupLayoutHandle handle, const char* operation)
    -> Result<std::reference_wrapper<DescriptorLayoutEntry>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<DescriptorLayoutEntry>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        std::string message = operation;
        message += ": invalid bind group layout handle";
        return Result<std::reference_wrapper<DescriptorLayoutEntry>>::Err(
            ErrorCode::InvalidData, std::move(message), duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<DescriptorLayoutEntry>>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage(operation), duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= bindGroupLayouts_.size()) {
        std::string message = operation;
        message += ": bind group layout handle index is out of range";
        return Result<std::reference_wrapper<DescriptorLayoutEntry>>::Err(
            ErrorCode::InvalidData, std::move(message), duct::ErrorSubsystem::Rendering);
    }
    auto& entry = bindGroupLayouts_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse) {
        std::string message = operation;
        message += ": bind group layout handle is stale or destroyed";
        return Result<std::reference_wrapper<DescriptorLayoutEntry>>::Err(
            ErrorCode::InvalidData, std::move(message), duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<DescriptorLayoutEntry>>::Ok(std::ref(entry));
}

auto DescriptorBinder::GetDescriptorSetEntry(BindGroupHandle handle, const char* operation)
    -> Result<std::reference_wrapper<DescriptorSetEntry>> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<DescriptorSetEntry>>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid()) {
        std::string message = operation;
        message += ": invalid bind group handle";
        return Result<std::reference_wrapper<DescriptorSetEntry>>::Err(
            ErrorCode::InvalidData, std::move(message), duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<std::reference_wrapper<DescriptorSetEntry>>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage(operation), duct::ErrorSubsystem::Rendering);
    }
    if (handle.index >= descriptorSets_.size()) {
        std::string message = operation;
        message += ": bind group handle index is out of range";
        return Result<std::reference_wrapper<DescriptorSetEntry>>::Err(
            ErrorCode::InvalidData, std::move(message), duct::ErrorSubsystem::Rendering);
    }
    auto& entry = descriptorSets_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse) {
        std::string message = operation;
        message += ": bind group handle is stale or destroyed";
        return Result<std::reference_wrapper<DescriptorSetEntry>>::Err(
            ErrorCode::InvalidData, std::move(message), duct::ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<DescriptorSetEntry>>::Ok(std::ref(entry));
}

} // namespace duct::rhi::vulkan
