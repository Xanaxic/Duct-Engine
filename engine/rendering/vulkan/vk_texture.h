#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/vulkan/vk_gpu_allocator.h"

#include <vulkan/vulkan.h>

#include <vector>

#include <cstdint>

namespace duct::rhi::vulkan {

[[nodiscard]] auto MakeImageCreateInfo(const TextureDesc& desc, bool aliasCapable = false)
    -> Result<VkImageCreateInfo>;
[[nodiscard]] auto MakeImageViewCreateInfo(VkImage image, const TextureDesc& desc,
                                           VkFormat vkFormat) -> Result<VkImageViewCreateInfo>;

// Vulkan image wrapper; memory allocation policy is owned by GpuAllocator.
// Move-only. Destructor releases Vulkan resources.
class Texture {
  public:
    Texture() noexcept = default;
    ~Texture();

    Texture(const Texture&) = delete;
    auto operator=(const Texture&) -> Texture& = delete;
    Texture(Texture&& other) noexcept;
    auto operator=(Texture&& other) noexcept -> Texture&;

    // Create texture from RHI descriptor.
    static auto Create(GpuAllocator& allocator, VkDevice device, const TextureDesc& desc,
                       bool dedicated = false) -> Result<Texture>;
    static auto CreatePlaced(GpuAllocator& allocator, VkDevice device,
                             GpuAllocation& backingAllocation, VkDeviceSize offset,
                             const TextureDesc& desc) -> Result<Texture>;

    // Accessors
    [[nodiscard]] VkImage GetVkImage() const noexcept { return image_; }
    [[nodiscard]] VkImageView GetVkImageView() const noexcept { return imageView_; }
    [[nodiscard]] auto GetStorageView(std::uint32_t mip) const noexcept -> VkImageView {
        return storageViews_[mip];
    }
    [[nodiscard]] VkFormat GetVkFormat() const noexcept { return format_; }
    [[nodiscard]] std::uint32_t GetWidth() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t GetHeight() const noexcept { return height_; }
    [[nodiscard]] std::uint32_t GetMipLevels() const noexcept { return mipLevels_; }
    [[nodiscard]] std::uint32_t GetArrayLayers() const noexcept { return arrayLayers_; }
    [[nodiscard]] TextureDimension GetDimension() const noexcept { return dimension_; }
    [[nodiscard]] bool IsValid() const noexcept { return image_ != VK_NULL_HANDLE; }

  private:
    [[nodiscard]] auto CreateStorageViews() -> Result<void>;

    Texture(VkDevice device, GpuAllocator* allocator, VkImage image, GpuAllocation allocation,
            VkImageView imageView, VkFormat format, std::uint32_t width, std::uint32_t height,
            std::uint32_t mipLevels, std::uint32_t arrayLayers, TextureDimension dimension);

    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    GpuAllocator* allocator_ = nullptr;
    VkImage image_ = VK_NULL_HANDLE;
    GpuAllocation allocation_;
    std::vector<VkImageView> storageViews_;
    VkImageView imageView_ = VK_NULL_HANDLE;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    std::uint32_t mipLevels_ = 1;
    std::uint32_t arrayLayers_ = 1;
    TextureDimension dimension_ = TextureDimension::Texture2D;
};

} // namespace duct::rhi::vulkan
