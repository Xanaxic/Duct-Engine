#include "engine/resource/resource_types/texture_resource.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result.h"

#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace duct::resource {

namespace {

constexpr std::uint32_t kMagicDTEX = 0x58455444; // "DTEX" in LE
constexpr std::uint32_t kVersionV0 = 1;
constexpr std::size_t kHeaderSize = 28;

void WriteU32LE(std::vector<std::byte>& out, std::uint32_t value) {
    out.push_back(static_cast<std::byte>(value & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 8) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 16) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 24) & 0xFFU));
}

std::uint32_t ReadU32LE(const std::byte* data) {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8U) |
           (static_cast<std::uint32_t>(data[2]) << 16U) |
           (static_cast<std::uint32_t>(data[3]) << 24U);
}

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

[[nodiscard]] auto TextureFormatToFileValue(TextureFormat format) noexcept
    -> std::optional<std::uint32_t> {
    switch (format) {
    case TextureFormat::R8G8B8A8_UNorm: return 0U;
    case TextureFormat::R8G8B8A8_SRGB: return 1U;
    case TextureFormat::Unknown: return std::nullopt;
    }
    return std::nullopt;
}

[[nodiscard]] auto TextureFormatFromFileValue(std::uint32_t value) noexcept
    -> std::optional<TextureFormat> {
    switch (value) {
    case 0U: return TextureFormat::R8G8B8A8_UNorm;
    case 1U: return TextureFormat::R8G8B8A8_SRGB;
    default: return std::nullopt;
    }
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

auto WriteTextureToBytes(const TextureResource& texture) -> Result<std::vector<std::byte>> {
    if (texture.GetWidth() == 0 || texture.GetHeight() == 0) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Texture has zero dimensions");
    }
    const auto fileFormat = TextureFormatToFileValue(texture.GetFormat());
    if (!fileFormat.has_value()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Texture format is not serializable");
    }

    const auto byteSize =
        CheckedTextureByteSize(texture.GetWidth(), texture.GetHeight(), texture.GetBytesPerPixel());
    if (!byteSize.has_value()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Texture byte size overflows size_t");
    }
    if (texture.GetData().size() != *byteSize) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Texture pixel data size mismatch");
    }

    std::vector<std::byte> out;
    out.reserve(kHeaderSize + *byteSize);
    WriteU32LE(out, kMagicDTEX);
    WriteU32LE(out, kVersionV0);
    WriteU32LE(out, 0U);
    WriteU32LE(out, texture.GetWidth());
    WriteU32LE(out, texture.GetHeight());
    WriteU32LE(out, *fileFormat);
    WriteU32LE(out, 0U);
    const auto pixels = texture.GetData();
    out.insert(out.end(), pixels.begin(), pixels.end());
    return Result<std::vector<std::byte>>::Ok(std::move(out));
}

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::TextureResource> {
    using namespace duct::resource;

    if (data.size() < kHeaderSize) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Data too small for .ducttexture header");
    }

    const std::byte* ptr = data.data();
    const std::uint32_t magic = ReadU32LE(ptr);
    ptr += 4;
    if (magic != kMagicDTEX) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Bad .ducttexture magic");
    }

    const std::uint32_t version = ReadU32LE(ptr);
    ptr += 4;
    if (version != kVersionV0) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Unsupported .ducttexture version");
    }

    const std::uint32_t flags = ReadU32LE(ptr);
    ptr += 4;
    if (flags != 0U) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Unsupported .ducttexture flags");
    }

    const std::uint32_t width = ReadU32LE(ptr);
    ptr += 4;
    const std::uint32_t height = ReadU32LE(ptr);
    ptr += 4;
    if (width == 0 || height == 0) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Invalid .ducttexture dimensions");
    }

    const auto format = TextureFormatFromFileValue(ReadU32LE(ptr));
    ptr += 4;
    if (!format.has_value()) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Unsupported .ducttexture format");
    }

    const std::uint32_t reserved = ReadU32LE(ptr);
    ptr += 4;
    if (reserved != 0U) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Non-zero .ducttexture reserved field");
    }

    const auto pixelBytes = CheckedTextureByteSize(width, height, 4U);
    if (!pixelBytes.has_value()) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  ".ducttexture pixel byte size overflows");
    }
    if (data.size() != kHeaderSize + *pixelBytes) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  ".ducttexture size mismatch");
    }

    std::vector<std::byte> pixels(*pixelBytes);
    std::memcpy(pixels.data(), ptr, *pixelBytes);
    return duct::Result<TextureResource>::Ok(TextureResource(width, height, *format,
                                                             std::move(pixels)));
}
