#include "engine/resource/resource_types/texture_resource.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace {

static_assert(std::endian::native == std::endian::little,
              "ducttexture v0 requires little-endian platform");

// --- Little-endian write helpers ---

void WriteU32LE(std::vector<std::byte>& out, std::uint32_t value) {
    out.push_back(static_cast<std::byte>(value & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 8) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 16) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 24) & 0xFFU));
}

// --- Little-endian read helpers ---

std::uint32_t ReadU32LE(const std::byte* data) {
    return static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

// --- Validation helpers ---

[[nodiscard]] auto CheckedMul(std::size_t lhs, std::size_t rhs) noexcept
    -> std::optional<std::size_t> {
    if (lhs != 0 && rhs > std::numeric_limits<std::size_t>::max() / lhs) {
        return std::nullopt;
    }
    return lhs * rhs;
}

[[nodiscard]] auto GetTextureFormatValue(duct::resource::TextureFormat format) noexcept
    -> std::uint32_t {
    switch (format) {
    case duct::resource::TextureFormat::R8G8B8A8_UNorm:
        return 0;
    case duct::resource::TextureFormat::R8G8B8A8_SRGB:
        return 1;
    case duct::resource::TextureFormat::R16G16B16A16_SFloat:
        return 2;
    case duct::resource::TextureFormat::R16G16_SFloat:
        return 3;
    case duct::resource::TextureFormat::Unknown:
        return std::numeric_limits<std::uint32_t>::max();
    }
    return std::numeric_limits<std::uint32_t>::max();
}

[[nodiscard]] auto TextureFormatFromValue(std::uint32_t value) noexcept
    -> duct::resource::TextureFormat {
    switch (value) {
    case 0:
        return duct::resource::TextureFormat::R8G8B8A8_UNorm;
    case 1:
        return duct::resource::TextureFormat::R8G8B8A8_SRGB;
    case 2:
        return duct::resource::TextureFormat::R16G16B16A16_SFloat;
    case 3:
        return duct::resource::TextureFormat::R16G16_SFloat;
    default:
        return duct::resource::TextureFormat::Unknown;
    }
}

[[nodiscard]] auto GetTextureFormatBytesPerPixel(duct::resource::TextureFormat format) noexcept
    -> std::uint32_t {
    switch (format) {
    case duct::resource::TextureFormat::R8G8B8A8_UNorm:
    case duct::resource::TextureFormat::R8G8B8A8_SRGB:
        return 4;
    case duct::resource::TextureFormat::R16G16B16A16_SFloat:
        return 8;
    case duct::resource::TextureFormat::R16G16_SFloat:
        return 4;
    case duct::resource::TextureFormat::Unknown:
        return 0;
    }
    return 0;
}

} // namespace

namespace duct::resource {

static constexpr std::uint32_t kMagicDTEX = 0x58455444; // "DTEX" in LE
static constexpr std::uint32_t kVersionV0 = 1;
static constexpr std::size_t kHeaderSize = 28;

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

    const auto pixelCount =
        CheckedMul(static_cast<std::size_t>(width), static_cast<std::size_t>(height));
    DUCT_ASSERT(pixelCount.has_value(), "TextureResource: pixel count exceeds addressable range");

    const auto expectedByteSize = pixelCount.has_value()
                                      ? CheckedMul(*pixelCount, static_cast<std::size_t>(bpp))
                                      : std::optional<std::size_t>{};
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
    const auto w = texture.GetWidth();
    const auto h = texture.GetHeight();
    const auto fmt = texture.GetFormat();

    // Reject default/empty textures
    if (fmt == TextureFormat::Unknown) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Texture format is Unknown");
    }
    if (w == 0 || h == 0) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Texture has zero dimensions");
    }

    const auto bpp = GetTextureFormatBytesPerPixel(fmt);
    const auto pixelCount = CheckedMul(static_cast<std::size_t>(w), static_cast<std::size_t>(h));
    if (!pixelCount.has_value()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Texture dimensions overflow");
    }
    const auto expectedSize = CheckedMul(*pixelCount, static_cast<std::size_t>(bpp));
    if (!expectedSize.has_value()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Texture byte size overflow");
    }

    const auto pixelData = texture.GetData();
    if (pixelData.size() != *expectedSize) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Pixel data size mismatch: have " +
                                        std::to_string(pixelData.size()) + ", expected " +
                                        std::to_string(*expectedSize));
    }

    std::vector<std::byte> out;
    out.reserve(kHeaderSize + *expectedSize);

    // Header
    WriteU32LE(out, kMagicDTEX);
    WriteU32LE(out, kVersionV0);
    WriteU32LE(out, 0); // flags
    WriteU32LE(out, w);
    WriteU32LE(out, h);
    WriteU32LE(out, GetTextureFormatValue(fmt));
    WriteU32LE(out, 0); // reserved

    // Pixel data
    out.insert(out.end(), pixelData.begin(), pixelData.end());

    return Result<std::vector<std::byte>>::Ok(std::move(out));
}

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::TextureResource> {

    using namespace duct::resource;

    if (data.size() < kHeaderSize) {
        return duct::Result<TextureResource>::Err(
            duct::ErrorCode::InvalidData,
            "Data too small for .ducttexture header (got " + std::to_string(data.size()) +
                " bytes, need >= " + std::to_string(kHeaderSize) + ")");
    }

    const std::byte* ptr = data.data();

    std::uint32_t magic = ReadU32LE(ptr);
    if (magic != kMagicDTEX) {
        return duct::Result<TextureResource>::Err(
            duct::ErrorCode::InvalidData, "Bad magic: expected 0x" + std::to_string(kMagicDTEX) +
                                              " (DTEX), got 0x" + std::to_string(magic));
    }
    ptr += 4;

    std::uint32_t version = ReadU32LE(ptr);
    if (version != kVersionV0) {
        return duct::Result<TextureResource>::Err(
            duct::ErrorCode::InvalidData, "Unsupported version: " + std::to_string(version) +
                                              ", expected " + std::to_string(kVersionV0));
    }
    ptr += 4;

    std::uint32_t flags = ReadU32LE(ptr);
    if (flags != 0) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Non-zero flags: " + std::to_string(flags));
    }
    ptr += 4;

    std::uint32_t width = ReadU32LE(ptr);
    if (width == 0) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData, "Zero width");
    }
    ptr += 4;

    std::uint32_t height = ReadU32LE(ptr);
    if (height == 0) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData, "Zero height");
    }
    ptr += 4;

    std::uint32_t formatValue = ReadU32LE(ptr);
    auto format = TextureFormatFromValue(formatValue);
    if (format == TextureFormat::Unknown) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Unsupported texture format value: " +
                                                      std::to_string(formatValue));
    }
    ptr += 4;

    std::uint32_t reserved = ReadU32LE(ptr);
    if (reserved != 0) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Non-zero reserved: " + std::to_string(reserved));
    }
    ptr += 4;

    const auto pixelCount =
        CheckedMul(static_cast<std::size_t>(width), static_cast<std::size_t>(height));
    if (!pixelCount.has_value()) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Texture dimensions overflow");
    }
    const auto bytesPerPixel = GetTextureFormatBytesPerPixel(format);
    const auto pixelDataSize = CheckedMul(*pixelCount, bytesPerPixel);
    if (!pixelDataSize.has_value()) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Texture byte size overflow");
    }

    std::size_t expectedSize = kHeaderSize + *pixelDataSize;
    if (data.size() != expectedSize) {
        return duct::Result<TextureResource>::Err(
            duct::ErrorCode::InvalidData, "Size mismatch: have " + std::to_string(data.size()) +
                                              " bytes, expected " + std::to_string(expectedSize) +
                                              " bytes");
    }

    std::vector<std::byte> pixels(ptr, ptr + *pixelDataSize);

    return duct::Result<TextureResource>::Ok(
        TextureResource(width, height, format, std::move(pixels)));
}
