#include "engine/resource/resource_types/texture_resource.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result.h"
#include "engine/resource/resource_file_extensions.h"
#include "engine/resource/resource_types/resource_binary_io.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace {

using duct::resource::detail::ReadU32LE;
using duct::resource::detail::WriteU32LE;

// --- Validation helpers ---

[[nodiscard]] auto CheckedMul(std::size_t lhs, std::size_t rhs) noexcept
    -> std::optional<std::size_t> {
    if (lhs != 0 && rhs > std::numeric_limits<std::size_t>::max() / lhs) {
        return std::nullopt;
    }
    return lhs * rhs;
}

[[nodiscard]] auto MipChainByteSize(std::uint32_t width, std::uint32_t height,
                                    std::uint32_t bytesPerPixel, std::uint32_t levels) noexcept
    -> std::optional<std::size_t> {
    if (width == 0 || height == 0 || bytesPerPixel == 0 || levels == 0 ||
        levels > static_cast<std::uint32_t>(std::bit_width((std::max)(width, height)))) {
        return std::nullopt;
    }
    std::size_t total = 0;
    for (std::uint32_t level = 0; level < levels; ++level) {
        const auto pixels = CheckedMul(width, height);
        const auto bytes = pixels ? CheckedMul(*pixels, bytesPerPixel) : std::nullopt;
        if (!bytes || *bytes > (std::numeric_limits<std::size_t>::max)() - total) {
            return std::nullopt;
        }
        total += *bytes;
        width = (std::max)(width / 2, 1U);
        height = (std::max)(height / 2, 1U);
    }
    return total;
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
static constexpr std::uint32_t kFormatVersion = 2;
static constexpr std::size_t kHeaderSize = 28;

TextureResource::TextureResource() : Resource(TypeHash("duct.resource.TextureResource")) {}

TextureResource::TextureResource(std::uint32_t width, std::uint32_t height, TextureFormat format,
                                 std::vector<std::byte> pixels, std::uint32_t mipLevels)
    : Resource(TypeHash("duct.resource.TextureResource")), width_(width), height_(height),
      format_(format), mipLevels_(mipLevels), pixels_(std::move(pixels)) {
    DUCT_ASSERT(width > 0 && height > 0 && format != TextureFormat::Unknown,
                "TextureResource: width and height must be positive, format must not be Unknown");

    const auto bpp = GetTextureFormatBytesPerPixel(format);
    DUCT_ASSERT(bpp != 0, "TextureResource: unsupported texture format");

    const auto expectedByteSize = MipChainByteSize(width, height, bpp, mipLevels);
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

auto TextureResource::GetMipLevels() const noexcept -> std::uint32_t {
    return mipLevels_;
}

auto TextureResource::GetMipData(std::uint32_t level) const noexcept -> std::span<const std::byte> {
    DUCT_ASSERT(level < mipLevels_, "TextureResource: mip level is out of range");
    std::size_t offset = 0;
    auto width = width_;
    auto height = height_;
    for (std::uint32_t i = 0; i < level; ++i) {
        offset += std::size_t(width) * height * GetBytesPerPixel();
        width = (std::max)(width / 2, 1U);
        height = (std::max)(height / 2, 1U);
    }
    return std::span{pixels_}.subspan(offset, std::size_t(width) * height * GetBytesPerPixel());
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
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Texture format is Unknown", duct::ErrorSubsystem::Resource);
    }
    if (w == 0 || h == 0) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Texture has zero dimensions", duct::ErrorSubsystem::Resource);
    }

    const auto bpp = GetTextureFormatBytesPerPixel(fmt);
    const auto expectedSize = MipChainByteSize(w, h, bpp, texture.GetMipLevels());
    if (!expectedSize.has_value()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Texture mip layout is invalid or overflows",
                                                   duct::ErrorSubsystem::Resource);
    }

    const auto pixelData = texture.GetData();
    if (pixelData.size() != *expectedSize) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData,
            "Pixel data size mismatch: have " + std::to_string(pixelData.size()) + ", expected " +
                std::to_string(*expectedSize),
            duct::ErrorSubsystem::Resource);
    }

    std::vector<std::byte> out;
    out.reserve(kHeaderSize + *expectedSize);

    // Header
    WriteU32LE(out, kMagicDTEX);
    WriteU32LE(out, kFormatVersion);
    WriteU32LE(out, 0); // flags
    WriteU32LE(out, w);
    WriteU32LE(out, h);
    WriteU32LE(out, GetTextureFormatValue(fmt));
    WriteU32LE(out, texture.GetMipLevels());

    // Pixel data
    out.insert(out.end(), pixelData.begin(), pixelData.end());

    return Result<std::vector<std::byte>>::Ok(std::move(out));
}

} // namespace duct::resource

auto duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::TextureResource> {

    using namespace duct::resource;

    if (data.size() < kHeaderSize) {
        return duct::Result<TextureResource>::Err(
            duct::ErrorCode::InvalidData,
            "Data too small for " + std::string(duct::resource::kTextureFileExtension) +
                " header (got " + std::to_string(data.size()) +
                " bytes, need >= " + std::to_string(kHeaderSize) + ")",
            duct::ErrorSubsystem::Resource);
    }

    const std::byte* ptr = data.data();

    std::uint32_t magic = ReadU32LE(ptr);
    if (magic != kMagicDTEX) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Bad magic: expected 0x" +
                                                      std::to_string(kMagicDTEX) +
                                                      " (DTEX), got 0x" + std::to_string(magic),
                                                  duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t version = ReadU32LE(ptr);
    if (version != kFormatVersion) {
        return duct::Result<TextureResource>::Err(
            duct::ErrorCode::InvalidData,
            "Unsupported version: " + std::to_string(version) + ", expected " +
                std::to_string(kFormatVersion) + "; reimport the source or regenerate the texture",
            duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t flags = ReadU32LE(ptr);
    if (flags != 0) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Non-zero flags: " + std::to_string(flags),
                                                  duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t width = ReadU32LE(ptr);
    if (width == 0) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData, "Zero width",
                                                  duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t height = ReadU32LE(ptr);
    if (height == 0) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData, "Zero height",
                                                  duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t formatValue = ReadU32LE(ptr);
    auto format = TextureFormatFromValue(formatValue);
    if (format == TextureFormat::Unknown) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Unsupported texture format value: " +
                                                      std::to_string(formatValue),
                                                  duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    const std::uint32_t mipLevels = ReadU32LE(ptr);
    ptr += 4;

    const auto bytesPerPixel = GetTextureFormatBytesPerPixel(format);
    const auto pixelDataSize = MipChainByteSize(width, height, bytesPerPixel, mipLevels);
    if (!pixelDataSize.has_value()) {
        return duct::Result<TextureResource>::Err(duct::ErrorCode::InvalidData,
                                                  "Texture mip layout is invalid or overflows",
                                                  duct::ErrorSubsystem::Resource);
    }

    if (data.size() - kHeaderSize != *pixelDataSize) {
        return duct::Result<TextureResource>::Err(
            duct::ErrorCode::InvalidData,
            "Size mismatch: have " + std::to_string(data.size()) + " bytes, expected " +
                std::to_string(*pixelDataSize) + " pixel bytes plus header",
            duct::ErrorSubsystem::Resource);
    }

    std::vector<std::byte> pixels(ptr, ptr + *pixelDataSize);

    return duct::Result<TextureResource>::Ok(
        TextureResource(width, height, format, std::move(pixels), mipLevels));
}
