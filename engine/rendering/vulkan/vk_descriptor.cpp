#include "vk_descriptor.h"

#include "vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <vector>

namespace duct::rhi::vulkan {

// ── Helpers ──────────────────────────────────────────────────────

[[nodiscard]] auto ToVkDescriptorType(BindingType type) noexcept -> VkDescriptorType {
    switch (type) {
    case BindingType::UniformBuffer:
        return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    case BindingType::CombinedImageSampler:
        return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    }
    return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
}

// ── VulkanDescriptorLayout ───────────────────────────────────────

VulkanDescriptorLayout::VulkanDescriptorLayout(VkDevice device, VkDescriptorSetLayout layout)
    : device_(device), layout_(layout) {}

VulkanDescriptorLayout::~VulkanDescriptorLayout() {
    Destroy();
}

VulkanDescriptorLayout::VulkanDescriptorLayout(VulkanDescriptorLayout&& other) noexcept
    : device_(other.device_), layout_(other.layout_) {
    other.device_ = VK_NULL_HANDLE;
    other.layout_ = VK_NULL_HANDLE;
}

auto VulkanDescriptorLayout::operator=(VulkanDescriptorLayout&& other) noexcept
    -> VulkanDescriptorLayout& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        layout_ = other.layout_;
        other.device_ = VK_NULL_HANDLE;
        other.layout_ = VK_NULL_HANDLE;
    }
    return *this;
}

auto VulkanDescriptorLayout::Create(VkDevice device, const BindGroupLayoutDesc& desc)
    -> Result<VulkanDescriptorLayout> {
    // Validate descriptor.
    auto validationResult = rhi::Validate(desc);
    if (validationResult.IsErr()) {
        return Result<VulkanDescriptorLayout>::Err(validationResult.GetError(),
                                                   std::string(validationResult.GetMessage()));
    }

    // Convert bindings to Vulkan types.
    std::vector<VkDescriptorSetLayoutBinding> vkBindings;
    vkBindings.reserve(desc.bindings.size());
    for (const auto& binding : desc.bindings) {
        VkDescriptorSetLayoutBinding vkBinding{};
        vkBinding.binding = binding.binding;
        vkBinding.descriptorType = ToVkDescriptorType(binding.type);
        vkBinding.descriptorCount = binding.count;
        vkBinding.stageFlags = ToVkShaderStageFlags(binding.stages);
        vkBinding.pImmutableSamplers = nullptr;
        vkBindings.push_back(vkBinding);
    }

    VkDescriptorSetLayoutCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    createInfo.bindingCount = static_cast<std::uint32_t>(vkBindings.size());
    createInfo.pBindings = vkBindings.data();

    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    const VkResult result = vkCreateDescriptorSetLayout(device, &createInfo, nullptr, &layout);
    if (result != VK_SUCCESS) {
        return Result<VulkanDescriptorLayout>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkCreateDescriptorSetLayout", result));
    }

    // Debug naming (best-effort).
    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT,
                           reinterpret_cast<std::uint64_t>(layout), desc.debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"}, "Bind group layout created: name=%s, bindings=%zu",
                   desc.debugName ? desc.debugName : "(unnamed)", vkBindings.size());

    return Result<VulkanDescriptorLayout>::Ok(VulkanDescriptorLayout(device, layout));
}

void VulkanDescriptorLayout::Destroy() noexcept {
    if (layout_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
}

} // namespace duct::rhi::vulkan
