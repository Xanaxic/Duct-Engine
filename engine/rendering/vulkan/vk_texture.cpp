#include "vk_texture.h"

#include "vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <string>

namespace duct {
namespace rhi {
namespace vulkan {

// ── Helpers ──────────────────────────────────────────────────────

// Convert RHI Format to Vulkan VkFormat.
[[nodiscard]] static VkFormat ConvertTextureFormat(Format format) noexcept {
    switch (format) {
    case Format::R8G8B8A8_UNorm: return VK_FORMAT_R8G8B8A8_UNORM;
    case Format::R8G8B8A8_SRGB:  return VK_FORMAT_R8G8B8A8_SRGB;
    case Format::B8G8R8A8_UNorm: return VK_FORMAT_B8G8R8A8_UNORM;
    case Format::B8G8R8A8_SRGB:  return VK_FORMAT_B8G8R8A8_SRGB;
    default: return VK_FORMAT_UNDEFINED;
    }
}

// Convert RHI TextureUsage flags to Vulkan VkImageUsageFlags.
[[nodiscard]] static VkImageUsageFlags ConvertTextureUsage(TextureUsage usage) noexcept {
    VkImageUsageFlags flags = 0;
    if (HasAnyFlag(usage, TextureUsage::Sampled))         flags |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (HasAnyFlag(usage, TextureUsage::TransferDst))     flags |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (HasAnyFlag(usage, TextureUsage::TransferSrc))     flags |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (HasAnyFlag(usage, TextureUsage::ColorAttachment)) flags |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    return flags;
}

// Find a memory type index that supports memoryTypeBits AND has ALL requiredProperties.
[[nodiscard]] static auto FindMemoryType(VkPhysicalDevice physicalDevice,
                                         std::uint32_t memoryTypeBits,
                                         VkMemoryPropertyFlags requiredProperties)
    -> Result<std::uint32_t> {

    VkPhysicalDeviceMemoryProperties memProperties{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memProperties);

    for (std::uint32_t i = 0; i < memProperties.memoryTypeCount; ++i) {
        const bool bitsMatch = (memoryTypeBits & (1u << i)) != 0;
        const bool propsMatch =
            (memProperties.memoryTypes[i].propertyFlags & requiredProperties) == requiredProperties;
        if (bitsMatch && propsMatch) {
            return Result<std::uint32_t>::Ok(i);
        }
    }

    return Result<std::uint32_t>::Err(
        ErrorCode::OutOfGPUMemory,
        "Failed to find suitable memory type for texture");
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

// ── VulkanTexture ─────────────────────────────────────────────────

VulkanTexture::VulkanTexture(VkDevice device,
                             VkImage image,
                             VkDeviceMemory memory,
                             VkImageView imageView,
                             VkFormat format,
                             std::uint32_t width,
                             std::uint32_t height)
    : device_(device)
    , image_(image)
    , memory_(memory)
    , imageView_(imageView)
    , format_(format)
    , width_(width)
    , height_(height) {}

VulkanTexture::~VulkanTexture() {
    Destroy();
}

VulkanTexture::VulkanTexture(VulkanTexture&& other) noexcept
    : device_(other.device_)
    , image_(other.image_)
    , memory_(other.memory_)
    , imageView_(other.imageView_)
    , format_(other.format_)
    , width_(other.width_)
    , height_(other.height_) {
    other.device_ = VK_NULL_HANDLE;
    other.image_ = VK_NULL_HANDLE;
    other.memory_ = VK_NULL_HANDLE;
    other.imageView_ = VK_NULL_HANDLE;
    other.format_ = VK_FORMAT_UNDEFINED;
    other.width_ = 0;
    other.height_ = 0;
}

auto VulkanTexture::operator=(VulkanTexture&& other) noexcept -> VulkanTexture& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        image_ = other.image_;
        memory_ = other.memory_;
        imageView_ = other.imageView_;
        format_ = other.format_;
        width_ = other.width_;
        height_ = other.height_;
        other.device_ = VK_NULL_HANDLE;
        other.image_ = VK_NULL_HANDLE;
        other.memory_ = VK_NULL_HANDLE;
        other.imageView_ = VK_NULL_HANDLE;
        other.format_ = VK_FORMAT_UNDEFINED;
        other.width_ = 0;
        other.height_ = 0;
    }
    return *this;
}

// ── Create ───────────────────────────────────────────────────────

auto VulkanTexture::Create(VkPhysicalDevice physicalDevice,
                           VkDevice device,
                           const TextureDesc& desc) -> Result<VulkanTexture> {
    // 1. Validate descriptor
    auto validateResult = rhi::Validate(desc);
    if (validateResult.IsErr()) {
        return Result<VulkanTexture>::Err(
            validateResult.GetError(),
            std::string(validateResult.GetMessage()));
    }

    // 2. Only support 2D textures
    if (desc.dimension != TextureDimension::Texture2D) {
        return Result<VulkanTexture>::Err(
            ErrorCode::InvalidData,
            "VulkanTexture: only Texture2D is supported");
    }

    // 3. Only support single mip level, single array layer, single sample
    if (desc.mipLevels != 1) {
        return Result<VulkanTexture>::Err(
            ErrorCode::InvalidData,
            "VulkanTexture: mipLevels must be 1");
    }
    if (desc.arrayLayers != 1) {
        return Result<VulkanTexture>::Err(
            ErrorCode::InvalidData,
            "VulkanTexture: arrayLayers must be 1");
    }
    if (desc.samples != 1) {
        return Result<VulkanTexture>::Err(
            ErrorCode::InvalidData,
            "VulkanTexture: samples must be 1");
    }

    // 4. Convert format
    VkFormat vkFormat = ConvertTextureFormat(desc.format);
    if (vkFormat == VK_FORMAT_UNDEFINED) {
        return Result<VulkanTexture>::Err(
            ErrorCode::InvalidData,
            "VulkanTexture: unsupported format");
    }

    // 5. Convert usage flags
    const auto supportedUsage = TextureUsage::Sampled | TextureUsage::TransferDst |
                                TextureUsage::TransferSrc | TextureUsage::ColorAttachment;
    if ((desc.usage & ~supportedUsage) != TextureUsage::None) {
        return Result<VulkanTexture>::Err(
            ErrorCode::InvalidData,
            "VulkanTexture: unsupported texture usage");
    }

    VkImageUsageFlags vkUsage = ConvertTextureUsage(desc.usage);
    if (vkUsage == 0) {
        return Result<VulkanTexture>::Err(
            ErrorCode::InvalidData,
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
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = vkUsage;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VkImage image = VK_NULL_HANDLE;
    DUCT_VK_CHECK_RET(vkCreateImage(device, &imageInfo, nullptr, &image),
                      VulkanTexture);

    // 7. Query memory requirements
    VkMemoryRequirements memReqs{};
    vkGetImageMemoryRequirements(device, image, &memReqs);

    // 8. Find suitable memory type (DEVICE_LOCAL)
    auto memTypeResult = FindMemoryType(
        physicalDevice, memReqs.memoryTypeBits,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memTypeResult.IsErr()) {
        vkDestroyImage(device, image, nullptr);
        return Result<VulkanTexture>::Err(
            memTypeResult.GetError(),
            std::string(memTypeResult.GetMessage()));
    }

    // 9. Allocate memory
    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReqs.size;
    allocInfo.memoryTypeIndex = memTypeResult.Unwrap();

    VkDeviceMemory memory = VK_NULL_HANDLE;
    {
        const VkResult allocResult = vkAllocateMemory(device, &allocInfo, nullptr, &memory);
        if (allocResult != VK_SUCCESS) {
            vkDestroyImage(device, image, nullptr);
            return Result<VulkanTexture>::Err(
                VkResultToErrorCode(allocResult),
                BuildVkErrorMessage("vkAllocateMemory", allocResult));
        }
    }

    // 10. Bind image to memory
    {
        const VkResult bindResult = vkBindImageMemory(device, image, memory, 0);
        if (bindResult != VK_SUCCESS) {
            vkFreeMemory(device, memory, nullptr);
            vkDestroyImage(device, image, nullptr);
            return Result<VulkanTexture>::Err(
                VkResultToErrorCode(bindResult),
                BuildVkErrorMessage("vkBindImageMemory", bindResult));
        }
    }

    // 11. Create image view
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = vkFormat;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    VkImageView imageView = VK_NULL_HANDLE;
    {
        const VkResult viewResult = vkCreateImageView(device, &viewInfo, nullptr, &imageView);
        if (viewResult != VK_SUCCESS) {
            vkFreeMemory(device, memory, nullptr);
            vkDestroyImage(device, image, nullptr);
            return Result<VulkanTexture>::Err(
                VkResultToErrorCode(viewResult),
                BuildVkErrorMessage("vkCreateImageView", viewResult));
        }
    }

    // 12. Debug naming (best-effort, failures must not affect result)
    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_IMAGE,
                           reinterpret_cast<std::uint64_t>(image),
                           desc.debugName);
        SetDebugObjectName(device, VK_OBJECT_TYPE_DEVICE_MEMORY,
                           reinterpret_cast<std::uint64_t>(memory),
                           desc.debugName);
        SetDebugObjectName(device, VK_OBJECT_TYPE_IMAGE_VIEW,
                           reinterpret_cast<std::uint64_t>(imageView),
                           desc.debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"},
        "Texture created: %ux%u, format=%u, name=%s",
        desc.width, desc.height,
        static_cast<std::uint32_t>(desc.format),
        desc.debugName ? desc.debugName : "(unnamed)");

    return Result<VulkanTexture>::Ok(
        VulkanTexture(device, image, memory, imageView, vkFormat, desc.width, desc.height));
}

// ── Destroy ──────────────────────────────────────────────────────

void VulkanTexture::Destroy() noexcept {
    if (imageView_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, imageView_, nullptr);
    }
    if (image_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyImage(device_, image_, nullptr);
    }
    if (memory_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, memory_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    image_ = VK_NULL_HANDLE;
    memory_ = VK_NULL_HANDLE;
    imageView_ = VK_NULL_HANDLE;
    format_ = VK_FORMAT_UNDEFINED;
    width_ = 0;
    height_ = 0;
}

} // namespace vulkan
} // namespace rhi
} // namespace duct
