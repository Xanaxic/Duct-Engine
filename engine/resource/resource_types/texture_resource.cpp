#include "engine/resource/resource_types/texture_resource.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result.h"

#include <limits>
#include <optional>
#include <utility>

namespace duct::resource {

namespace {

[[nodiscard]] auto GetTextureFormatBytesPerPixel(TextureFormat format) noexcept -> std::uint32_t {
    switch (format) {
    case TextureFormat::R8G8B8A8_UNorm:
    case TextureFormat::R8G8B8A8_SRGB:
        return 4;
    case TextureFormat::Unknown:
        return 0;
    }
    return 0;
}

[[nodiscard]] auto CheckedMul(std::size_t lhs, std::size_t rhs) noexcept
    -> std::optional<std::size_t> {
    if (lhs != 0 && rhs > std::numeric_limits<std::size_t>::max() / lhs) {
        return std::nullopt;
    }
    return lhs * rhs;
}

[[nodiscard]] auto CheckedTextureByteSize(std::uint32_t width, std::uint32_t height,
                                          std::uint32_t bytesPerPixel) noexcept
    -> std::optional<std::size_t> {
    auto pixelCount = CheckedMul(static_cast<std::size_t>(width), static_cast<std::size_t>(height));
    if (!pixelCount.has_value()) {
        return std::nullopt;
    }
    return CheckedMul(*pixelCount, static_cast<std::size_t>(bytesPerPixel));
}

} // namespace

TextureResource::TextureResource()
    : ResourceBase(ResourceTypeHash("duct.resource.TextureResource")) {}

TextureResource::TextureResource(std::uint32_t width, std::uint32_t height, TextureFormat format,
                                 std::vector<std::byte> pixels)
    : ResourceBase(ResourceTypeHash("duct.resource.TextureResource")), width_(width),
      height_(height), format_(format), pixels_(std::move(pixels)) {
    DUCT_ASSERT(width > 0 && height > 0 && format != TextureFormat::Unknown,
                "TextureResource: width and height must be positive, format must not be Unknown");

    const auto bpp = GetTextureFormatBytesPerPixel(format);
    DUCT_ASSERT(bpp != 0, "TextureResource: unsupported texture format");

    const auto expectedByteSize = CheckedTextureByteSize(width, height, bpp);
    DUCT_ASSERT(expectedByteSize.has_value(),
                "TextureResource: byte size exceeds addressable range");
    DUCT_ASSERT(pixels_.size() == *expectedByteSize,
                "TextureResource: pixel data size does not match expected dimensions");
}

auto TextureResource::GetWidth() const noexcept -> std::uint32_t {
    return width_;
}

auto TextureResource::GetHeight() const noexcept -> std::uint32_t {
    return height_;
}

auto TextureResource::GetFormat() const noexcept -> TextureFormat {
    return format_;
}

auto TextureResource::GetData() const noexcept -> std::span<const std::byte> {
    return std::span<const std::byte>(pixels_);
}

auto TextureResource::GetByteSize() const noexcept -> std::size_t {
    return pixels_.size();
}

auto TextureResource::GetBytesPerPixel() const noexcept -> std::uint32_t {
    return GetTextureFormatBytesPerPixel(format_);
}

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(
    std::span<const std::byte> /*data*/) -> duct::Result<duct::resource::TextureResource> {
    return duct::Result<duct::resource::TextureResource>::Err(
        duct::ErrorCode::InvalidData, "TextureResource binary loading is not supported in v0");
}
