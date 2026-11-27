#include "vk_sampler.h"

#include "engine/rendering/vulkan/vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <string>

namespace duct::rhi::vulkan {

// ── Helpers ──────────────────────────────────────────────────────

// Convert RHI FilterMode to Vulkan VkFilter.
[[nodiscard]] static VkFilter ConvertFilterMode(FilterMode mode) noexcept {
    switch (mode) {
    case FilterMode::Nearest:
        return VK_FILTER_NEAREST;
    case FilterMode::Linear:
        return VK_FILTER_LINEAR;
    }
    return VK_FILTER_NEAREST;
}

// Convert RHI FilterMode to Vulkan VkSamplerMipmapMode.
[[nodiscard]] static VkSamplerMipmapMode ConvertMipmapMode(FilterMode mode) noexcept {
    switch (mode) {
    case FilterMode::Nearest:
        return VK_SAMPLER_MIPMAP_MODE_NEAREST;
    case FilterMode::Linear:
        return VK_SAMPLER_MIPMAP_MODE_LINEAR;
    }
    return VK_SAMPLER_MIPMAP_MODE_NEAREST;
}

// Convert RHI AddressMode to Vulkan VkSamplerAddressMode.
[[nodiscard]] static VkSamplerAddressMode ConvertAddressMode(AddressMode mode) noexcept {
    switch (mode) {
    case AddressMode::Repeat:
        return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case AddressMode::MirroredRepeat:
        return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case AddressMode::ClampToEdge:
        return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case AddressMode::ClampToBorder:
        return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    }
    return VK_SAMPLER_ADDRESS_MODE_REPEAT;
}

// ── VulkanSampler ─────────────────────────────────────────────────

Sampler::Sampler(VkDevice device, VkSampler sampler, bool comparison)
    : device_(device), sampler_(sampler), comparison_(comparison) {}

Sampler::~Sampler() {
    Destroy();
}

Sampler::Sampler(Sampler&& other) noexcept
    : device_(other.device_), sampler_(other.sampler_), comparison_(other.comparison_) {
    other.device_ = VK_NULL_HANDLE;
    other.sampler_ = VK_NULL_HANDLE;
}

auto Sampler::operator=(Sampler&& other) noexcept -> Sampler& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        sampler_ = other.sampler_;
        comparison_ = other.comparison_;
        other.device_ = VK_NULL_HANDLE;
        other.sampler_ = VK_NULL_HANDLE;
    }
    return *this;
}

// ── Create ───────────────────────────────────────────────────────

auto Sampler::Create(VkPhysicalDevice physicalDevice, VkDevice device, const SamplerDesc& desc)
    -> Result<Sampler> {
    // 1. Validate descriptor
    auto validateResult = rhi::Validate(desc);
    if (validateResult.IsErr()) {
        return Result<Sampler>::Err(std::move(validateResult).TakeError());
    }

    // 2. Check anisotropy support if requested
    bool anisotropyEnable = desc.maxAnisotropy > 1.0f;
    if (anisotropyEnable) {
        VkPhysicalDeviceFeatures features{};
        vkGetPhysicalDeviceFeatures(physicalDevice, &features);
        if (!features.samplerAnisotropy) {
            return Result<Sampler>::Err(ErrorCode::InvalidData,
                                        "VulkanSampler: samplerAnisotropy not supported",
                                        duct::ErrorSubsystem::Rendering);
        }
    }

    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice, &properties);
    if (desc.maxAnisotropy > properties.limits.maxSamplerAnisotropy ||
        std::abs(desc.mipLodBias) > properties.limits.maxSamplerLodBias) {
        return Result<Sampler>::Err(ErrorCode::InvalidData,
                                    "VulkanSampler: anisotropy or LOD bias exceeds device limits",
                                    duct::ErrorSubsystem::Rendering);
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
    samplerInfo.compareOp =
        desc.enableCompare ? ConvertCompareOp(desc.compareOp) : VK_COMPARE_OP_NEVER;
    samplerInfo.minLod = desc.minLod;
    samplerInfo.maxLod = desc.maxLod;
    samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    samplerInfo.unnormalizedCoordinates = VK_FALSE;

    VkSampler sampler = VK_NULL_HANDLE;
    DUCT_VK_CHECK_RET(vkCreateSampler(device, &samplerInfo, nullptr, &sampler), Sampler);

    // 4. Debug naming (best-effort)
    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_SAMPLER, reinterpret_cast<std::uint64_t>(sampler),
                           desc.debugName);
    }

    DUCT_LOG_VERBOSE(log::Category{"Vulkan"}, "Sampler created: anisotropy=%d, compare=%d, name=%s",
                     anisotropyEnable ? 1 : 0, desc.enableCompare ? 1 : 0,
                     desc.debugName ? desc.debugName : "(unnamed)");

    return Result<Sampler>::Ok(Sampler(device, sampler, desc.enableCompare));
}

// ── Destroy ──────────────────────────────────────────────────────

void Sampler::Destroy() noexcept {
    if (sampler_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroySampler(device_, sampler_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
}

} // namespace duct::rhi::vulkan
