#include "vk_sampler.h"

#include "vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <string>

namespace duct {
namespace rhi {
namespace vulkan {

// ── Helpers ──────────────────────────────────────────────────────

// Convert RHI FilterMode to Vulkan VkFilter.
[[nodiscard]] static VkFilter ConvertFilterMode(FilterMode mode) noexcept {
    switch (mode) {
    case FilterMode::Nearest: return VK_FILTER_NEAREST;
    case FilterMode::Linear:  return VK_FILTER_LINEAR;
    }
    return VK_FILTER_NEAREST;
}

// Convert RHI FilterMode to Vulkan VkSamplerMipmapMode.
[[nodiscard]] static VkSamplerMipmapMode ConvertMipmapMode(FilterMode mode) noexcept {
    switch (mode) {
    case FilterMode::Nearest: return VK_SAMPLER_MIPMAP_MODE_NEAREST;
    case FilterMode::Linear:  return VK_SAMPLER_MIPMAP_MODE_LINEAR;
    }
    return VK_SAMPLER_MIPMAP_MODE_NEAREST;
}

// Convert RHI AddressMode to Vulkan VkSamplerAddressMode.
[[nodiscard]] static VkSamplerAddressMode ConvertAddressMode(AddressMode mode) noexcept {
    switch (mode) {
    case AddressMode::Repeat:         return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case AddressMode::MirroredRepeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case AddressMode::ClampToEdge:    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case AddressMode::ClampToBorder:  return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    }
    return VK_SAMPLER_ADDRESS_MODE_REPEAT;
}

// Convert RHI CompareOp to Vulkan VkCompareOp.
[[nodiscard]] static VkCompareOp ConvertCompareOp(CompareOp op) noexcept {
    switch (op) {
    case CompareOp::Never:          return VK_COMPARE_OP_NEVER;
    case CompareOp::Less:           return VK_COMPARE_OP_LESS;
    case CompareOp::Equal:          return VK_COMPARE_OP_EQUAL;
    case CompareOp::LessOrEqual:    return VK_COMPARE_OP_LESS_OR_EQUAL;
    case CompareOp::Greater:        return VK_COMPARE_OP_GREATER;
    case CompareOp::NotEqual:       return VK_COMPARE_OP_NOT_EQUAL;
    case CompareOp::GreaterOrEqual: return VK_COMPARE_OP_GREATER_OR_EQUAL;
    case CompareOp::Always:         return VK_COMPARE_OP_ALWAYS;
    }
    return VK_COMPARE_OP_NEVER;
}

// Best-effort debug object naming via VK_EXT_debug_utils.
static void SetDebugObjectName(VkDevice device,
                               VkObjectType objectType,
                               std::uint64_t objectHandle,
                               const char* name) noexcept {
    if (!name || !device || objectHandle == 0) return;

    auto func = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
        vkGetDeviceProcAddr(device, "vkSetDebugUtilsObjectNameEXT"));
    if (!func) return;

    VkDebugUtilsObjectNameInfoEXT nameInfo{};
    nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
    nameInfo.objectType = objectType;
    nameInfo.objectHandle = objectHandle;
    nameInfo.pObjectName = name;
    func(device, &nameInfo);
}

// ── VulkanSampler ─────────────────────────────────────────────────

VulkanSampler::VulkanSampler(VkDevice device, VkSampler sampler)
    : device_(device)
    , sampler_(sampler) {}

VulkanSampler::~VulkanSampler() {
    Destroy();
}

VulkanSampler::VulkanSampler(VulkanSampler&& other) noexcept
    : device_(other.device_)
    , sampler_(other.sampler_) {
    other.device_ = VK_NULL_HANDLE;
    other.sampler_ = VK_NULL_HANDLE;
}

auto VulkanSampler::operator=(VulkanSampler&& other) noexcept -> VulkanSampler& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        sampler_ = other.sampler_;
        other.device_ = VK_NULL_HANDLE;
        other.sampler_ = VK_NULL_HANDLE;
    }
    return *this;
}

// ── Create ───────────────────────────────────────────────────────

auto VulkanSampler::Create(VkPhysicalDevice physicalDevice,
                           VkDevice device,
                           const SamplerDesc& desc) -> Result<VulkanSampler> {
    // 1. Validate descriptor
    auto validateResult = rhi::Validate(desc);
    if (validateResult.IsErr()) {
        return Result<VulkanSampler>::Err(
            validateResult.GetError(),
            std::string(validateResult.GetMessage()));
    }

    // 2. Check anisotropy support if requested
    bool anisotropyEnable = desc.maxAnisotropy > 1.0f;
    if (anisotropyEnable) {
        VkPhysicalDeviceFeatures features{};
        vkGetPhysicalDeviceFeatures(physicalDevice, &features);
        if (!features.samplerAnisotropy) {
            return Result<VulkanSampler>::Err(
                ErrorCode::InvalidData,
                "VulkanSampler: samplerAnisotropy not supported");
        }
    }

    // 3. Create VkSampler
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = ConvertFilterMode(desc.magFilter);
    samplerInfo.minFilter = ConvertFilterMode(desc.minFilter);
    samplerInfo.mipmapMode = ConvertMipmapMode(desc.mipFilter);
    samplerInfo.addressModeU = ConvertAddressMode(desc.addressU);
    samplerInfo.addressModeV = ConvertAddressMode(desc.addressV);
    samplerInfo.addressModeW = ConvertAddressMode(desc.addressW);
    samplerInfo.mipLodBias = desc.mipLodBias;
    samplerInfo.anisotropyEnable = anisotropyEnable ? VK_TRUE : VK_FALSE;
    samplerInfo.maxAnisotropy = anisotropyEnable ? desc.maxAnisotropy : 1.0f;
    samplerInfo.compareEnable = desc.enableCompare ? VK_TRUE : VK_FALSE;
    samplerInfo.compareOp = desc.enableCompare ? ConvertCompareOp(desc.compareOp) : VK_COMPARE_OP_NEVER;
    samplerInfo.minLod = 0.0f;
    samplerInfo.maxLod = 0.0f;
    samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    samplerInfo.unnormalizedCoordinates = VK_FALSE;

    VkSampler sampler = VK_NULL_HANDLE;
    DUCT_VK_CHECK_RET(vkCreateSampler(device, &samplerInfo, nullptr, &sampler),
                      VulkanSampler);

    // 4. Debug naming (best-effort)
    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_SAMPLER,
                           reinterpret_cast<std::uint64_t>(sampler),
                           desc.debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"},
        "Sampler created: anisotropy=%d, compare=%d, name=%s",
        anisotropyEnable ? 1 : 0,
        desc.enableCompare ? 1 : 0,
        desc.debugName ? desc.debugName : "(unnamed)");

    return Result<VulkanSampler>::Ok(VulkanSampler(device, sampler));
}

// ── Destroy ──────────────────────────────────────────────────────

void VulkanSampler::Destroy() noexcept {
    if (sampler_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroySampler(device_, sampler_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
}

} // namespace vulkan
} // namespace rhi
} // namespace duct
