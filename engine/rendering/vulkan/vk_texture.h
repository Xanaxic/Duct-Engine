#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/vulkan/vk_gpu_allocator.h"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace duct::rhi::vulkan {

[[nodiscard]] auto MakeVulkanImageCreateInfo(const TextureDesc& desc) -> Result<VkImageCreateInfo>;
[[nodiscard]] auto MakeVulkanImageViewCreateInfo(VkImage image, const TextureDesc& desc,
                                                 VkFormat vkFormat)
    -> Result<VkImageViewCreateInfo>;

// Vulkan image wrapper; memory allocation policy is owned by VulkanGpuAllocator.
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
    static auto Create(VulkanGpuAllocator& allocator, VkDevice device, const TextureDesc& desc)
        -> Result<VulkanTexture>;
    static auto CreatePlaced(VulkanGpuAllocator& allocator, VkDevice device,
                             VulkanGpuAllocation& backingAllocation, VkDeviceSize offset,
                             const TextureDesc& desc) -> Result<VulkanTexture>;

    // Accessors
    [[nodiscard]] VkImage GetVkImage() const noexcept { return image_; }
    [[nodiscard]] VkImageView GetVkImageView() const noexcept { return imageView_; }
    [[nodiscard]] VkFormat GetVkFormat() const noexcept { return format_; }
    [[nodiscard]] std::uint32_t GetWidth() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t GetHeight() const noexcept { return height_; }
    [[nodiscard]] std::uint32_t GetMipLevels() const noexcept { return mipLevels_; }
    [[nodiscard]] std::uint32_t GetArrayLayers() const noexcept { return arrayLayers_; }
    [[nodiscard]] TextureDimension GetDimension() const noexcept { return dimension_; }
    [[nodiscard]] bool IsValid() const noexcept { return image_ != VK_NULL_HANDLE; }

  private:
    VulkanTexture(VkDevice device, VulkanGpuAllocator* allocator, VkImage image,
                  VulkanGpuAllocation allocation, VkImageView imageView, VkFormat format,
                  std::uint32_t width, std::uint32_t height, std::uint32_t mipLevels,
                  std::uint32_t arrayLayers, TextureDimension dimension);

    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VulkanGpuAllocator* allocator_ = nullptr;
    VkImage image_ = VK_NULL_HANDLE;
    VulkanGpuAllocation allocation_;
    VkImageView imageView_ = VK_NULL_HANDLE;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    std::uint32_t mipLevels_ = 1;
    std::uint32_t arrayLayers_ = 1;
    TextureDimension dimension_ = TextureDimension::Texture2D;
};

} // namespace duct::rhi::vulkan
