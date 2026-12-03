#include "engine/rendering/vulkan/vk_texture.h"

#include "engine/rendering/vulkan/vk_common.h"

#include "engine/core/error/result_macros.h"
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
    if (HasAnyFlag(usage, TextureUsage::Storage))
        flags |= VK_IMAGE_USAGE_STORAGE_BIT;
    return flags;
}

auto MakeImageCreateInfo(const TextureDesc& desc, bool aliasCapable) -> Result<VkImageCreateInfo> {
    DUCT_TRY(rhi::Validate(desc));
    if (desc.dimension != TextureDimension::Texture2D &&
        desc.dimension != TextureDimension::Texture3D &&
        desc.dimension != TextureDimension::TextureCube) {
        return Result<VkImageCreateInfo>::Err(ErrorCode::InvalidData,
                                              "VulkanTexture: unsupported texture dimension",
                                              ErrorSubsystem::Rendering);
    }
    if (desc.samples != 1) {
        return Result<VkImageCreateInfo>::Err(ErrorCode::InvalidData,
                                              "VulkanTexture: samples must be 1",
                                              duct::ErrorSubsystem::Rendering);
    }

    const VkFormat vkFormat = ConvertTextureFormat(desc.format);
    if (vkFormat == VK_FORMAT_UNDEFINED) {
        return Result<VkImageCreateInfo>::Err(ErrorCode::InvalidData,
                                              "VulkanTexture: unsupported format",
                                              duct::ErrorSubsystem::Rendering);
    }

    const auto supportedUsage = TextureUsage::Sampled | TextureUsage::TransferDst |
                                TextureUsage::TransferSrc | TextureUsage::ColorAttachment |
                                TextureUsage::DepthStencilAttachment | TextureUsage::Storage;
    if ((desc.usage & ~supportedUsage) != TextureUsage::None) {
        return Result<VkImageCreateInfo>::Err(ErrorCode::InvalidData,
                                              "VulkanTexture: unsupported texture usage",
                                              duct::ErrorSubsystem::Rendering);
    }
    const VkImageUsageFlags vkUsage = ConvertTextureUsage(desc.usage);
    if (vkUsage == 0) {
        return Result<VkImageCreateInfo>::Err(ErrorCode::InvalidData,
                                              "VulkanTexture: usage must not be None",
                                              duct::ErrorSubsystem::Rendering);
    }

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType =
        desc.dimension == TextureDimension::Texture3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    imageInfo.format = vkFormat;
    imageInfo.extent.width = desc.width;
    imageInfo.extent.height = desc.height;
    imageInfo.extent.depth = desc.depth;
    imageInfo.mipLevels = desc.mipLevels;
    imageInfo.arrayLayers = desc.arrayLayers;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = vkUsage;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (aliasCapable)
        imageInfo.flags |= VK_IMAGE_CREATE_ALIAS_BIT;
    if (desc.dimension == TextureDimension::TextureCube) {
        imageInfo.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }
    return Result<VkImageCreateInfo>::Ok(imageInfo);
}

auto MakeImageViewCreateInfo(VkImage image, const TextureDesc& desc, VkFormat vkFormat)
    -> Result<VkImageViewCreateInfo> {
    if (image == VK_NULL_HANDLE) {
        return Result<VkImageViewCreateInfo>::Err(ErrorCode::InvalidData,
                                                  "VulkanTexture: image view requires an image",
                                                  duct::ErrorSubsystem::Rendering);
    }
    if (vkFormat == VK_FORMAT_UNDEFINED) {
        return Result<VkImageViewCreateInfo>::Err(
            ErrorCode::InvalidData, "VulkanTexture: image view requires a supported format",
            duct::ErrorSubsystem::Rendering);
    }

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    if (desc.dimension == TextureDimension::Texture3D)
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_3D;
    else if (desc.dimension == TextureDimension::TextureCube)
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    else
        viewInfo.viewType =
            desc.arrayLayers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = vkFormat;
    viewInfo.subresourceRange.aspectMask =
        IsDepthFormat(desc.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = desc.mipLevels;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = desc.arrayLayers;
    return Result<VkImageViewCreateInfo>::Ok(viewInfo);
}

// ── VulkanTexture ─────────────────────────────────────────────────

Texture::Texture(VkDevice device, GpuAllocator* allocator, VkImage image, GpuAllocation allocation,
                 VkImageView imageView, VkFormat format, std::uint32_t width, std::uint32_t height,
                 std::uint32_t mipLevels, std::uint32_t arrayLayers, TextureDimension dimension)
    : device_(device), allocator_(allocator), image_(image), allocation_(std::move(allocation)),
      imageView_(imageView), format_(format), width_(width), height_(height), mipLevels_(mipLevels),
      arrayLayers_(arrayLayers), dimension_(dimension) {}

Texture::~Texture() {
    Destroy();
}

Texture::Texture(Texture&& other) noexcept
    : device_(other.device_), allocator_(other.allocator_), image_(other.image_),
      allocation_(std::move(other.allocation_)), storageViews_(std::move(other.storageViews_)),
      imageView_(other.imageView_), format_(other.format_), width_(other.width_),
      height_(other.height_), mipLevels_(other.mipLevels_), arrayLayers_(other.arrayLayers_),
      dimension_(other.dimension_) {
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

auto Texture::operator=(Texture&& other) noexcept -> Texture& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        allocator_ = other.allocator_;
        image_ = other.image_;
        allocation_ = std::move(other.allocation_);
        storageViews_ = std::move(other.storageViews_);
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

// Transfer-only images cannot have views. Both committed and placed textures follow the same
// usage contract; sampled and attachment images keep their full-subresource view.
static auto CreateTextureView(VkDevice device, VkImage image, const TextureDesc& desc,
                              VkFormat format) -> Result<VkImageView> {
    const auto viewUsage = TextureUsage::Sampled | TextureUsage::ColorAttachment |
                           TextureUsage::DepthStencilAttachment;
    if (!HasAnyFlag(desc.usage, viewUsage)) {
        return Result<VkImageView>::Ok(VK_NULL_HANDLE);
    }
    DUCT_TRY_ASSIGN(auto info, MakeImageViewCreateInfo(image, desc, format));
    VkImageView view = VK_NULL_HANDLE;
    const VkResult result = vkCreateImageView(device, &info, nullptr, &view);
    if (result != VK_SUCCESS) {
        return Result<VkImageView>::Err(MakeVkError("vkCreateImageView", result));
    }
    return Result<VkImageView>::Ok(view);
}

// ── Create ───────────────────────────────────────────────────────

auto Texture::CreateStorageViews() -> Result<void> {
    storageViews_.reserve(mipLevels_);
    VkImageViewUsageCreateInfo usage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
    usage.usage = VK_IMAGE_USAGE_STORAGE_BIT;
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.pNext = &usage;
    info.image = image_;
    info.viewType = dimension_ == TextureDimension::Texture3D ? VK_IMAGE_VIEW_TYPE_3D
                    : arrayLayers_ > 1                        ? VK_IMAGE_VIEW_TYPE_2D_ARRAY
                                                              : VK_IMAGE_VIEW_TYPE_2D;
    info.format = format_;
    info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, arrayLayers_};
    for (std::uint32_t mip = 0; mip < mipLevels_; ++mip) {
        info.subresourceRange.baseMipLevel = mip;
        VkImageView view = VK_NULL_HANDLE;
        DUCT_VK_CHECK_RET(vkCreateImageView(device_, &info, nullptr, &view), void);
        storageViews_.push_back(view);
    }
    return Result<void>::Ok();
}

auto Texture::Create(GpuAllocator& allocator, VkDevice device, const TextureDesc& desc,
                     bool dedicated) -> Result<Texture> {
    auto imageInfoResult = MakeImageCreateInfo(desc, dedicated);
    if (imageInfoResult.IsErr()) {
        return Result<Texture>::Err(std::move(imageInfoResult).TakeError());
    }
    VkImageCreateInfo imageInfo = std::move(imageInfoResult).Unwrap();
    const VkFormat vkFormat = imageInfo.format;

    VkImage image = VK_NULL_HANDLE;
    DUCT_VK_CHECK_RET(vkCreateImage(device, &imageInfo, nullptr, &image), Texture);

    // 7. Allocate and bind memory through the backend allocator boundary.
    auto allocationResult =
        allocator.AllocateForImage(image,
                                   {
                                       .size = 0,
                                       .domain = GpuAllocationDomain::DeviceLocal,
                                       .resourceKind = GpuAllocationResourceKind::Texture,
                                       .debugName = desc.debugName,
                                       .budgetClass = dedicated ? GpuMemoryBudgetClass::Transient
                                                                : GpuMemoryBudgetClass::Default,
                                   },
                                   dedicated);
    if (allocationResult.IsErr()) {
        vkDestroyImage(device, image, nullptr);
        return Result<Texture>::Err(std::move(allocationResult).TakeError());
    }
    auto allocation = std::move(allocationResult).Unwrap();

    auto bindResult = allocator.BindImageMemory(allocation, image);
    if (bindResult.IsErr()) {
        allocator.Release(allocation);
        vkDestroyImage(device, image, nullptr);
        return Result<Texture>::Err(std::move(bindResult).TakeError());
    }

    auto viewResult = CreateTextureView(device, image, desc, vkFormat);
    if (viewResult.IsErr()) {
        allocator.Release(allocation);
        vkDestroyImage(device, image, nullptr);
        return Result<Texture>::Err(std::move(viewResult).TakeError());
    }
    const VkImageView imageView = viewResult.Unwrap();

    // 9. Debug naming (best-effort, failures must not affect result)
    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_IMAGE, reinterpret_cast<std::uint64_t>(image),
                           desc.debugName);
        if (imageView != VK_NULL_HANDLE) {
            SetDebugObjectName(device, VK_OBJECT_TYPE_IMAGE_VIEW,
                               reinterpret_cast<std::uint64_t>(imageView), desc.debugName);
        }
    }

    DUCT_LOG_VERBOSE(log::Category{"Vulkan"}, "Texture created: %ux%u, format=%u, name=%s",
                     desc.width, desc.height, static_cast<std::uint32_t>(desc.format),
                     desc.debugName ? desc.debugName : "(unnamed)");

    Texture texture(device, &allocator, image, std::move(allocation), imageView, vkFormat,
                    desc.width, desc.height, desc.mipLevels, desc.arrayLayers, desc.dimension);
    if (HasAnyFlag(desc.usage, TextureUsage::Storage))
        DUCT_TRY(texture.CreateStorageViews());
    return Result<Texture>::Ok(std::move(texture));
}

auto Texture::CreatePlaced(GpuAllocator& allocator, VkDevice device,
                           GpuAllocation& backingAllocation, VkDeviceSize offset,
                           const TextureDesc& desc) -> Result<Texture> {
    auto imageInfoResult = MakeImageCreateInfo(desc, true);
    if (imageInfoResult.IsErr()) {
        return Result<Texture>::Err(std::move(imageInfoResult).TakeError());
    }
    VkImageCreateInfo imageInfo = std::move(imageInfoResult).Unwrap();
    const VkFormat vkFormat = imageInfo.format;

    auto imageResult = allocator.CreateAliasingImage(backingAllocation, offset, imageInfo);
    if (imageResult.IsErr()) {
        return Result<Texture>::Err(std::move(imageResult).TakeError());
    }
    VkImage image = imageResult.Unwrap();

    auto viewResult = CreateTextureView(device, image, desc, vkFormat);
    if (viewResult.IsErr()) {
        vkDestroyImage(device, image, nullptr);
        return Result<Texture>::Err(std::move(viewResult).TakeError());
    }
    const VkImageView imageView = viewResult.Unwrap();

    if (desc.debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_IMAGE, reinterpret_cast<std::uint64_t>(image),
                           desc.debugName);
        if (imageView != VK_NULL_HANDLE) {
            SetDebugObjectName(device, VK_OBJECT_TYPE_IMAGE_VIEW,
                               reinterpret_cast<std::uint64_t>(imageView), desc.debugName);
        }
    }

    Texture texture(device, &allocator, image, GpuAllocation{}, imageView, vkFormat, desc.width,
                    desc.height, desc.mipLevels, desc.arrayLayers, desc.dimension);
    if (HasAnyFlag(desc.usage, TextureUsage::Storage))
        DUCT_TRY(texture.CreateStorageViews());
    return Result<Texture>::Ok(std::move(texture));
}

// ── Destroy ──────────────────────────────────────────────────────

void Texture::Destroy() noexcept {
    for (auto view : storageViews_)
        vkDestroyImageView(device_, view, nullptr);
    storageViews_.clear();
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
