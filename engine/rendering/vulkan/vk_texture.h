#pragma once

#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace duct {
namespace rhi {
namespace vulkan {

// Vulkan image wrapper using raw vkAllocateMemory (no VMA).
// Move-only. Destructor releases Vulkan resources.
class VulkanTexture {
public:
    VulkanTexture() noexcept = default;
    ~VulkanTexture();

    VulkanTexture(const VulkanTexture&) = delete;
    auto operator=(const VulkanTexture&) -> VulkanTexture& = delete;
    VulkanTexture(VulkanTexture&& other) noexcept;
    auto operator=(VulkanTexture&& other) noexcept -> VulkanTexture&;

    // Create texture from RHI descriptor.
    static auto Create(VkPhysicalDevice physicalDevice,
                       VkDevice device,
                       const TextureDesc& desc) -> Result<VulkanTexture>;

    // Accessors
    [[nodiscard]] VkImage GetVkImage() const noexcept { return image_; }
    [[nodiscard]] VkImageView GetVkImageView() const noexcept { return imageView_; }
    [[nodiscard]] VkFormat GetVkFormat() const noexcept { return format_; }
    [[nodiscard]] std::uint32_t GetWidth() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t GetHeight() const noexcept { return height_; }
    [[nodiscard]] bool IsValid() const noexcept { return image_ != VK_NULL_HANDLE; }

private:
    VulkanTexture(VkDevice device,
                  VkImage image,
                  VkDeviceMemory memory,
                  VkImageView imageView,
                  VkFormat format,
                  std::uint32_t width,
                  std::uint32_t height);

    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkImage image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView imageView_ = VK_NULL_HANDLE;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
};

} // namespace vulkan
} // namespace rhi
} // namespace duct
