#include "vk_texture.h"

#include "vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <string>

namespace duct::rhi::vulkan {

// ── Helpers ──────────────────────────────────────────────────────

// Convert RHI Format to Vulkan VkFormat.
[[nodiscard]] static VkFormat ConvertTextureFormat(Format format) noexcept {
    return ToVkFormat(format);
}

// Convert RHI TextureUsage flags to Vulkan VkImageUsageFlags.
[[nodiscard]] static VkImageUsageFlags ConvertTextureUsage(TextureUsage usage) noexcept {
    VkImageUsageFlags flags = 0;
    if (HasAnyFlag(usage, TextureUsage::Sampled))
        flags |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (HasAnyFlag(usage, TextureUsage::TransferDst))
        flags |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (HasAnyFlag(usage, TextureUsage::TransferSrc))
        flags |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (HasAnyFlag(usage, TextureUsage::ColorAttachment))
        flags |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (HasAnyFlag(usage, TextureUsage::DepthStencilAttachment))
        flags |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    return flags;
}

// ── VulkanTexture ─────────────────────────────────────────────────

VulkanTexture::VulkanTexture(VkDevice device, VulkanGpuAllocator* allocator, VkImage image,
                             VulkanGpuAllocation allocation, VkImageView imageView, VkFormat format,
                             std::uint32_t width, std::uint32_t height, std::uint32_t mipLevels,
                             std::uint32_t arrayLayers, TextureDimension dimension)
    : device_(device), allocator_(allocator), image_(image), allocation_(std::move(allocation)),
      imageView_(imageView), format_(format), width_(width), height_(height), mipLevels_(mipLevels),
      arrayLayers_(arrayLayers), dimension_(dimension) {}

VulkanTexture::~VulkanTexture() {
    Destroy();
}

VulkanTexture::VulkanTexture(VulkanTexture&& other) noexcept
    : device_(other.device_), allocator_(other.allocator_), image_(other.image_),
      allocation_(std::move(other.allocation_)), imageView_(other.imageView_),
      format_(other.format_), width_(other.width_), height_(other.height_),
      mipLevels_(other.mipLevels_), arrayLayers_(other.arrayLayers_), dimension_(other.dimension_) {
    other.device_ = VK_NULL_HANDLE;
    other.allocator_ = nullptr;
    other.image_ = VK_NULL_HANDLE;
    other.imageView_ = VK_NULL_HANDLE;
    other.format_ = VK_FORMAT_UNDEFINED;
    other.width_ = 0;
    other.height_ = 0;
    other.mipLevels_ = 1;
    other.arrayLayers_ = 1;
    other.dimension_ = TextureDimension::Texture2D;
}

auto VulkanTexture::operator=(VulkanTexture&& other) noexcept -> VulkanTexture& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        allocator_ = other.allocator_;
        image_ = other.image_;
        allocation_ = std::move(other.allocation_);
        imageView_ = other.imageView_;
        format_ = other.format_;
        width_ = other.width_;
        height_ = other.height_;
        mipLevels_ = other.mipLevels_;
        arrayLayers_ = other.arrayLayers_;
        dimension_ = other.dimension_;
        other.device_ = VK_NULL_HANDLE;
        other.allocator_ = nullptr;
        other.image_ = VK_NULL_HANDLE;
        other.imageView_ = VK_NULL_HANDLE;
        other.format_ = VK_FORMAT_UNDEFINED;
        other.width_ = 0;
        other.height_ = 0;
        other.mipLevels_ = 1;
        other.arrayLayers_ = 1;
        other.dimension_ = TextureDimension::Texture2D;
    }
    return *this;
}

// ── Create ───────────────────────────────────────────────────────

auto VulkanTexture::Create(VulkanGpuAllocator& allocator, VkDevice device, const TextureDesc& desc)
    -> Result<VulkanTexture> {
    // 1. Validate descriptor
    auto validateResult = rhi::Validate(desc);
    if (validateResult.IsErr()) {
        return Result<VulkanTexture>::Err(validateResult.GetError(),
                                          std::string(validateResult.GetMessage()));
    }

    // 2. Dimension support: 2D and cube. 1D/3D remain rejected by RHI Validate.
    if (desc.dimension != TextureDimension::Texture2D &&
        desc.dimension != TextureDimension::TextureCube) {
        return Result<VulkanTexture>::Err(
            ErrorCode::InvalidData, "VulkanTexture: only Texture2D and TextureCube are supported");
    }

    // 3. Multisampling has not been exposed through this texture path yet.
    if (desc.samples != 1) {
        return Result<VulkanTexture>::Err(ErrorCode::InvalidData,
                                          "VulkanTexture: samples must be 1");
    }

    // 4. Convert format
    VkFormat vkFormat = ConvertTextureFormat(desc.format);
    if (vkFormat == VK_FORMAT_UNDEFINED) {
        return Result<VulkanTexture>::Err(ErrorCode::InvalidData,
                                          "VulkanTexture: unsupported format");
    }

    // 5. Convert usage flags
    const auto supportedUsage = TextureUsage::Sampled | TextureUsage::TransferDst |
                                TextureUsage::TransferSrc | TextureUsage::ColorAttachment |
                                TextureUsage::DepthStencilAttachment;
    if ((desc.usage & ~supportedUsage) != TextureUsage::None) {
        return Result<VulkanTexture>::Err(ErrorCode::InvalidData,
                                          "VulkanTexture: unsupported texture usage");
    }

    VkImageUsageFlags vkUsage = ConvertTextureUsage(desc.usage);
    if (vkUsage == 0) {
        return Result<VulkanTexture>::Err(ErrorCode::InvalidData,
                                          "VulkanTexture: usage must not be None");
    }

    // 6. Create VkImage
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = vkFormat;
    imageInfo.extent.width = desc.width;
    imageInfo.extent.height = desc.height;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = desc.mipLevels;
    imageInfo.arrayLayers = desc.arrayLayers;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = vkUsage;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (desc.dimension == TextureDimension::TextureCube) {
        imageInfo.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }

    VkImage image = VK_NULL_HANDLE;
    DUCT_VK_CHECK_RET(vkCreateImage(device, &imageInfo, nullptr, &image), VulkanTexture);

    // 7. Allocate and bind memory through the backend allocator boundary.
    auto allocationResult = allocator.AllocateForImage(
        image, {
                   .size = 0,
                   .domain = VulkanGpuAllocationDomain::DeviceLocal,
                   .resourceKind = VulkanGpuAllocationResourceKind::Texture,
                   .debugName = desc.debugName,
                   .budgetClass = GpuMemoryBudgetClass::Default,
               });
    if (allocationResult.IsErr()) {
        vkDestroyImage(device, image, nullptr);
        return Result<VulkanTexture>::Err(allocationResult.GetError(),
                                          std::string(allocationResult.GetMessage()));
    }
    auto allocation = std::move(allocationResult).Unwrap();

    auto bindResult = allocator.BindImageMemory(allocation, image);
    if (bindResult.IsErr()) {
        allocator.Release(allocation);
        vkDestroyImage(device, image, nullptr);
        return Result<VulkanTexture>::Err(bindResult.GetError(),
                                          std::string(bindResult.GetMessage()));
    }

    // 8. Create image view
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = desc.dimension == TextureDimension::TextureCube ? VK_IMAGE_VIEW_TYPE_CUBE
                                                                        : VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = vkFormat;
    viewInfo.subresourceRange.aspectMask =
        IsDepthFormat(desc.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = desc.mipLevels;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = desc.arrayLayers;

    VkImageView imageView = VK_NULL_HANDLE;
    {
        const VkResult viewResult = vkCreateImageView(device, &viewInfo, nullptr, &imageView);
        if (viewResult != VK_SUCCESS) {
            allocator.Release(allocation);
            vkDestroyImage(device, image, nullptr);
            return Result<VulkanTexture>::Err(VkResultToErrorCode(viewResult),
                                              BuildVkErrorMessage("vkCreateImageView", viewResult));
        }
    }

    // 9. Debug naming (best-effort, failures must not affect result)
    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_IMAGE, reinterpret_cast<std::uint64_t>(image),
                           desc.debugName);
        SetDebugObjectName(device, VK_OBJECT_TYPE_IMAGE_VIEW,
                           reinterpret_cast<std::uint64_t>(imageView), desc.debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"}, "Texture created: %ux%u, format=%u, name=%s",
                   desc.width, desc.height, static_cast<std::uint32_t>(desc.format),
                   desc.debugName ? desc.debugName : "(unnamed)");

    return Result<VulkanTexture>::Ok(
        VulkanTexture(device, &allocator, image, std::move(allocation), imageView, vkFormat,
                      desc.width, desc.height, desc.mipLevels, desc.arrayLayers, desc.dimension));
}

auto VulkanTexture::CreatePlaced(VulkanGpuAllocator& allocator, VkDevice device,
                                 VulkanGpuAllocation& backingAllocation, VkDeviceSize offset,
                                 const TextureDesc& desc) -> Result<VulkanTexture> {
    auto validateResult = rhi::Validate(desc);
    if (validateResult.IsErr()) {
        return Result<VulkanTexture>::Err(validateResult.GetError(),
                                          std::string(validateResult.GetMessage()));
    }
    if (desc.dimension != TextureDimension::Texture2D &&
        desc.dimension != TextureDimension::TextureCube) {
        return Result<VulkanTexture>::Err(
            ErrorCode::InvalidData, "VulkanTexture: only Texture2D and TextureCube are supported");
    }
    if (desc.samples != 1) {
        return Result<VulkanTexture>::Err(ErrorCode::InvalidData,
                                          "VulkanTexture: samples must be 1");
    }

    VkFormat vkFormat = ConvertTextureFormat(desc.format);
    if (vkFormat == VK_FORMAT_UNDEFINED) {
        return Result<VulkanTexture>::Err(ErrorCode::InvalidData,
                                          "VulkanTexture: unsupported format");
    }

    const auto supportedUsage = TextureUsage::Sampled | TextureUsage::TransferDst |
                                TextureUsage::TransferSrc | TextureUsage::ColorAttachment |
                                TextureUsage::DepthStencilAttachment;
    if ((desc.usage & ~supportedUsage) != TextureUsage::None) {
        return Result<VulkanTexture>::Err(ErrorCode::InvalidData,
                                          "VulkanTexture: unsupported texture usage");
    }
    VkImageUsageFlags vkUsage = ConvertTextureUsage(desc.usage);
    if (vkUsage == 0) {
        return Result<VulkanTexture>::Err(ErrorCode::InvalidData,
                                          "VulkanTexture: usage must not be None");
    }

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = vkFormat;
    imageInfo.extent.width = desc.width;
    imageInfo.extent.height = desc.height;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = desc.mipLevels;
    imageInfo.arrayLayers = desc.arrayLayers;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = vkUsage;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (desc.dimension == TextureDimension::TextureCube) {
        imageInfo.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }

    auto imageResult = allocator.CreateAliasingImage(backingAllocation, offset, imageInfo);
    if (imageResult.IsErr()) {
        return Result<VulkanTexture>::Err(imageResult.GetError(),
                                          std::string(imageResult.GetMessage()));
    }
    VkImage image = imageResult.Unwrap();

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = desc.dimension == TextureDimension::TextureCube ? VK_IMAGE_VIEW_TYPE_CUBE
                                                                        : VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = vkFormat;
    viewInfo.subresourceRange.aspectMask =
        IsDepthFormat(desc.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = desc.mipLevels;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = desc.arrayLayers;

    VkImageView imageView = VK_NULL_HANDLE;
    const VkResult viewResult = vkCreateImageView(device, &viewInfo, nullptr, &imageView);
    if (viewResult != VK_SUCCESS) {
        vkDestroyImage(device, image, nullptr);
        return Result<VulkanTexture>::Err(VkResultToErrorCode(viewResult),
                                          BuildVkErrorMessage("vkCreateImageView", viewResult));
    }

    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_IMAGE, reinterpret_cast<std::uint64_t>(image),
                           desc.debugName);
        SetDebugObjectName(device, VK_OBJECT_TYPE_IMAGE_VIEW,
                           reinterpret_cast<std::uint64_t>(imageView), desc.debugName);
    }

    return Result<VulkanTexture>::Ok(
        VulkanTexture(device, &allocator, image, VulkanGpuAllocation{}, imageView, vkFormat,
                      desc.width, desc.height, desc.mipLevels, desc.arrayLayers, desc.dimension));
}

// ── Destroy ──────────────────────────────────────────────────────

void VulkanTexture::Destroy() noexcept {
    if (imageView_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, imageView_, nullptr);
    }
    if (image_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyImage(device_, image_, nullptr);
    }
    if (allocation_.IsValid() && allocator_ != nullptr) {
        allocator_->Release(allocation_);
    }
    device_ = VK_NULL_HANDLE;
    allocator_ = nullptr;
    image_ = VK_NULL_HANDLE;
    imageView_ = VK_NULL_HANDLE;
    format_ = VK_FORMAT_UNDEFINED;
    width_ = 0;
    height_ = 0;
    mipLevels_ = 1;
    arrayLayers_ = 1;
    dimension_ = TextureDimension::Texture2D;
}

} // namespace duct::rhi::vulkan
