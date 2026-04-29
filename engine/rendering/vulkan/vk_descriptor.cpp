#include "vk_descriptor.h"

#include "vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <array>
#include <vector>

namespace duct {
namespace rhi {
namespace vulkan {

// ── Helpers ──────────────────────────────────────────────────────

static void SetDescriptorSetLayoutDebugName(VkDevice device,
                                            VkDescriptorSetLayout layout,
                                            const char* name) noexcept {
    if (!name || !device || layout == VK_NULL_HANDLE) return;

    auto func = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
        vkGetDeviceProcAddr(device, "vkSetDebugUtilsObjectNameEXT"));
    if (!func) return;

    VkDebugUtilsObjectNameInfoEXT nameInfo{};
    nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
    nameInfo.objectType = VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT;
    nameInfo.objectHandle = reinterpret_cast<std::uint64_t>(layout);
    nameInfo.pObjectName = name;
    func(device, &nameInfo);
}

static VkDescriptorType ToVkDescriptorType(DescriptorType type) {
    switch (type) {
    case DescriptorType::UniformBuffer:       return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    case DescriptorType::CombinedImageSampler: return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    }
    return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
}

static VkShaderStageFlags ToVkShaderStageFlags(ShaderStageMask stages) {
    VkShaderStageFlags flags = 0;
    if (HasAnyFlag(stages, ShaderStageMask::Vertex))   flags |= VK_SHADER_STAGE_VERTEX_BIT;
    if (HasAnyFlag(stages, ShaderStageMask::Fragment)) flags |= VK_SHADER_STAGE_FRAGMENT_BIT;
    if (HasAnyFlag(stages, ShaderStageMask::Compute))  flags |= VK_SHADER_STAGE_COMPUTE_BIT;
    return flags;
}

// ── VulkanDescriptorLayout ───────────────────────────────────────

VulkanDescriptorLayout::VulkanDescriptorLayout(VkDevice device, VkDescriptorSetLayout layout)
    : device_(device)
    , layout_(layout) {}

VulkanDescriptorLayout::~VulkanDescriptorLayout() {
    Destroy();
}

VulkanDescriptorLayout::VulkanDescriptorLayout(VulkanDescriptorLayout&& other) noexcept
    : device_(other.device_)
    , layout_(other.layout_) {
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

auto VulkanDescriptorLayout::Create(VkDevice device,
                                    const DescriptorLayoutDesc& desc)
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
    const VkResult result =
        vkCreateDescriptorSetLayout(device, &createInfo, nullptr, &layout);
    if (result != VK_SUCCESS) {
        return Result<VulkanDescriptorLayout>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkCreateDescriptorSetLayout", result));
    }

    // Debug naming (best-effort).
    if (desc.debugName) {
        SetDescriptorSetLayoutDebugName(device, layout, desc.debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"},
        "Descriptor layout created: name=%s, bindings=%zu",
        desc.debugName ? desc.debugName : "(unnamed)", vkBindings.size());

    return Result<VulkanDescriptorLayout>::Ok(
        VulkanDescriptorLayout(device, layout));
}

void VulkanDescriptorLayout::Destroy() noexcept {
    if (layout_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
}

// ── VulkanDescriptorPool ─────────────────────────────────────────

VulkanDescriptorPool::VulkanDescriptorPool(VkDevice device, VkDescriptorPool pool)
    : device_(device)
    , pool_(pool) {}

VulkanDescriptorPool::~VulkanDescriptorPool() {
    Destroy();
}

VulkanDescriptorPool::VulkanDescriptorPool(VulkanDescriptorPool&& other) noexcept
    : device_(other.device_)
    , pool_(other.pool_) {
    other.device_ = VK_NULL_HANDLE;
    other.pool_ = VK_NULL_HANDLE;
}

auto VulkanDescriptorPool::operator=(VulkanDescriptorPool&& other) noexcept
    -> VulkanDescriptorPool& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        pool_ = other.pool_;
        other.device_ = VK_NULL_HANDLE;
        other.pool_ = VK_NULL_HANDLE;
    }
    return *this;
}

auto VulkanDescriptorPool::Create(VkDevice device) -> Result<VulkanDescriptorPool> {
    // v0: conservative pool sizes.
    std::array<VkDescriptorPoolSize, 2> poolSizes{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSizes[0].descriptorCount = 64;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[1].descriptorCount = 64;

    VkDescriptorPoolCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    createInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    createInfo.maxSets = 64;
    createInfo.poolSizeCount = static_cast<std::uint32_t>(poolSizes.size());
    createInfo.pPoolSizes = poolSizes.data();

    VkDescriptorPool pool = VK_NULL_HANDLE;
    const VkResult result =
        vkCreateDescriptorPool(device, &createInfo, nullptr, &pool);
    if (result != VK_SUCCESS) {
        return Result<VulkanDescriptorPool>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkCreateDescriptorPool", result));
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"}, "Descriptor pool created");

    return Result<VulkanDescriptorPool>::Ok(VulkanDescriptorPool(device, pool));
}

void VulkanDescriptorPool::Destroy() noexcept {
    if (pool_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, pool_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
}

auto VulkanDescriptorPool::Allocate(VkDescriptorSetLayout layout) -> Result<VkDescriptorSet> {
    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = pool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &layout;

    VkDescriptorSet set = VK_NULL_HANDLE;
    const VkResult result = vkAllocateDescriptorSets(device_, &allocInfo, &set);
    if (result != VK_SUCCESS) {
        if (result == VK_ERROR_OUT_OF_POOL_MEMORY) {
            return Result<VkDescriptorSet>::Err(ErrorCode::DescriptorPoolExhausted,
                                                "Descriptor pool exhausted");
        }
        return Result<VkDescriptorSet>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkAllocateDescriptorSets", result));
    }

    return Result<VkDescriptorSet>::Ok(set);
}

void VulkanDescriptorPool::Free(VkDescriptorSet set) noexcept {
    if (set != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkFreeDescriptorSets(device_, pool_, 1, &set);
    }
}

} // namespace vulkan
} // namespace rhi
} // namespace duct
