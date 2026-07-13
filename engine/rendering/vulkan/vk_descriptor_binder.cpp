#include "vk_descriptor_binder.h"

#include "vk_buffer.h"
#include "vk_sampler.h"
#include "vk_texture.h"

#include "engine/core/log/log.h"

#include <cassert>
#include <utility>

namespace duct::rhi::vulkan {

namespace {

[[nodiscard]] auto ToVkWriteDescriptorType(BindingType type) -> Result<VkDescriptorType> {
    switch (type) {
    case BindingType::UniformBuffer:
        return Result<VkDescriptorType>::Ok(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
    case BindingType::CombinedImageSampler:
        return Result<VkDescriptorType>::Ok(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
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

VulkanDescriptorBinder::~VulkanDescriptorBinder() {
    Shutdown();
}

auto VulkanDescriptorBinder::Init(VulkanDescriptorBinderInitInfo info) -> Result<void> {
    Shutdown();

    device_ = info.device;
    callbacks_ = std::move(info.callbacks);

    if (device_ == VK_NULL_HANDLE) {
        Shutdown();
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanDescriptorBinder::Init: device is null",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto callbackResult = ValidateCallbacks();
    if (callbackResult.IsErr()) {
        Shutdown();
        return callbackResult;
    }
    return Result<void>::Ok();
}

void VulkanDescriptorBinder::Shutdown() noexcept {
    descriptorSets_.clear();
    freeDescriptorSetIndices_.clear();
    descriptorPoolManager_.Destroy();

    for (auto& entry : bindGroupLayouts_) {
        entry.layout = VulkanDescriptorLayout{};
        entry.bindings.clear();
        entry.inUse = false;
    }
    bindGroupLayouts_.clear();
    freeDescriptorLayoutIndices_.clear();

    callbacks_ = {};
    device_ = VK_NULL_HANDLE;
}

auto VulkanDescriptorBinder::CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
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

    auto layoutResult = VulkanDescriptorLayout::Create(device_, desc);
    if (layoutResult.IsErr()) {
        return Result<BindGroupLayoutHandle>::Err(std::move(layoutResult).TakeError());
    }

    auto layout = std::move(layoutResult).Unwrap();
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
    } else {
        index = static_cast<std::uint32_t>(bindGroupLayouts_.size());
        bindGroupLayouts_.push_back({std::move(layout), std::move(bindings), generation, true});
    }

    return Result<BindGroupLayoutHandle>::Ok(BindGroupLayoutHandle(index, generation));
}

void VulkanDescriptorBinder::DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept {
    if (!handle.IsValid() || handle.index >= bindGroupLayouts_.size()) {
        return;
    }

    auto& entry = bindGroupLayouts_[handle.index];
    if (entry.generation != handle.generation || !entry.inUse) {
        return;
    }

    entry.layout = VulkanDescriptorLayout{};
    entry.bindings.clear();
    entry.inUse = false;
    ++entry.generation;
    freeDescriptorLayoutIndices_.push_back(handle.index);
}

auto VulkanDescriptorBinder::GetDescriptorLayout(BindGroupLayoutHandle handle)
    -> Result<std::reference_wrapper<VulkanDescriptorLayout>> {
    auto entryResult = GetDescriptorLayoutEntry(handle, "GetDescriptorLayout");
    if (entryResult.IsErr()) {
        return Result<std::reference_wrapper<VulkanDescriptorLayout>>::Err(
            std::move(entryResult).TakeError());
    }
    return Result<std::reference_wrapper<VulkanDescriptorLayout>>::Ok(
        std::ref(entryResult.Unwrap().get().layout));
}

auto VulkanDescriptorBinder::AllocateBindGroup(BindGroupLayoutHandle layout)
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

    auto layoutResult = GetDescriptorLayout(layout);
    if (layoutResult.IsErr()) {
        return Result<BindGroupHandle>::Err(std::move(layoutResult).TakeError());
    }

    if (!descriptorPoolManager_.IsValid()) {
        auto managerResult = VulkanDescriptorPoolManager::Create(device_);
        if (managerResult.IsErr()) {
            return Result<BindGroupHandle>::Err(std::move(managerResult).TakeError());
        }
        descriptorPoolManager_ = std::move(managerResult).Unwrap();
    }

    VkDescriptorSetLayout vkLayout = layoutResult.Unwrap().get().GetVkDescriptorSetLayout();
    auto setResult = descriptorPoolManager_.Allocate(vkLayout);
    if (setResult.IsErr()) {
        return Result<BindGroupHandle>::Err(std::move(setResult).TakeError());
    }

    const auto allocation = setResult.Unwrap();

    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    if (!freeDescriptorSetIndices_.empty()) {
        index = freeDescriptorSetIndices_.back();
        freeDescriptorSetIndices_.pop_back();
        generation = ++descriptorSets_[index].generation;
        descriptorSets_[index].vkSet = allocation.set;
        descriptorSets_[index].descriptorPoolIndex = allocation.poolIndex;
        descriptorSets_[index].layout = layout;
        descriptorSets_[index].inUse = true;
    } else {
        index = static_cast<std::uint32_t>(descriptorSets_.size());
        descriptorSets_.push_back({allocation.set, allocation.poolIndex, layout, generation, true});
    }

    return Result<BindGroupHandle>::Ok(BindGroupHandle(index, generation));
}

void VulkanDescriptorBinder::FreeBindGroup(BindGroupHandle set) noexcept {
    if (!set.IsValid() || set.index >= descriptorSets_.size()) {
        return;
    }

    auto& entry = descriptorSets_[set.index];
    if (entry.generation != set.generation || !entry.inUse) {
        return;
    }

    if (!descriptorPoolManager_.IsValid()) {
        DUCT_LOG_ERROR(log::Category{"Vulkan"},
                       "FreeBindGroup: descriptor pool manager is not initialized");
        assert(false && "FreeBindGroup: descriptor pool manager is not initialized");
        return;
    }

    descriptorPoolManager_.Free(
        VulkanDescriptorSetAllocation{entry.vkSet, entry.descriptorPoolIndex});
    entry.vkSet = VK_NULL_HANDLE;
    entry.descriptorPoolIndex = 0;
    entry.layout = BindGroupLayoutHandle{};
    entry.inUse = false;
    ++entry.generation;
    freeDescriptorSetIndices_.push_back(set.index);
}

auto VulkanDescriptorBinder::GetDescriptorSet(BindGroupHandle handle) -> Result<VkDescriptorSet> {
    auto entryResult = GetDescriptorSetEntry(handle, "GetDescriptorSet");
    if (entryResult.IsErr()) {
        return Result<VkDescriptorSet>::Err(std::move(entryResult).TakeError());
    }
    return Result<VkDescriptorSet>::Ok(entryResult.Unwrap().get().vkSet);
}

auto VulkanDescriptorBinder::ValidateBindGroupBinding(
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

    auto compatibility = detail::ValidateBindGroupLayoutSlotCompatibility(
        pipelineLayoutSlots, groupIndex, bindGroupEntry.layout);
    if (compatibility.IsErr()) {
        return Result<VkDescriptorSet>::Err(std::move(compatibility).TakeError());
    }

    return Result<VkDescriptorSet>::Ok(bindGroupEntry.vkSet);
}

auto VulkanDescriptorBinder::UpdateBindGroup(std::span<const BindGroupWrite> writes)
    -> Result<void> {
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

    std::vector<VkWriteDescriptorSet> vkWrites;
    vkWrites.reserve(writes.size());

    std::vector<VkDescriptorBufferInfo> bufferInfos;
    std::vector<VkDescriptorImageInfo> imageInfos;
    bufferInfos.reserve(writes.size());
    imageInfos.reserve(writes.size());

    for (const auto& write : writes) {
        auto setEntryResult = GetDescriptorSetEntry(write.bindGroup, "UpdateBindGroup");
        if (setEntryResult.IsErr()) {
            return Result<void>::Err(std::move(setEntryResult).TakeError());
        }
        const auto& setEntry = setEntryResult.Unwrap().get();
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
        if (bindingEntry->count != 1) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "UpdateBindGroup: descriptor array writes are not supported in v0",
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
        vkWrite.dstArrayElement = 0;
        vkWrite.descriptorCount = bindingEntry->count;
        vkWrite.descriptorType = descriptorTypeResult.Unwrap();

        switch (bindingEntry->type) {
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
            bufferInfo.buffer = buffer.GetVkBuffer();
            bufferInfo.offset = write.buffer.offset;
            bufferInfo.range = write.buffer.range;

            bufferInfos.push_back(bufferInfo);
            vkWrite.pBufferInfo = &bufferInfos.back();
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

        vkWrites.push_back(vkWrite);
    }

    vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(vkWrites.size()), vkWrites.data(), 0,
                           nullptr);
    return Result<void>::Ok();
}

auto VulkanDescriptorBinder::ValidateCallbacks() const -> Result<void> {
    if (!callbacks_.isDeviceLost || !callbacks_.deviceLostMessage || !callbacks_.getBuffer ||
        !callbacks_.getBufferInfo || !callbacks_.getTexture || !callbacks_.getTextureInfo ||
        !callbacks_.getSampler) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanDescriptorBinder::Init: missing required callback",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto VulkanDescriptorBinder::IsDeviceLost() const noexcept -> bool {
    return callbacks_.isDeviceLost();
}

auto VulkanDescriptorBinder::DeviceLostMessage(const char* operation) const -> std::string {
    return callbacks_.deviceLostMessage(operation);
}

auto VulkanDescriptorBinder::GetDescriptorLayoutEntry(BindGroupLayoutHandle handle,
                                                      const char* operation)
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

auto VulkanDescriptorBinder::GetDescriptorSetEntry(BindGroupHandle handle, const char* operation)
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
