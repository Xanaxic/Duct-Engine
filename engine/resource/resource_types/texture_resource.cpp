#include "engine/resource/resource_types/texture_resource.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result.h"
#include "engine/resource/resource_file_extensions.h"
#include "engine/resource/resource_types/resource_binary_io.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <istream>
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
                                    duct::core::TextureBlockLayout block,
                                    std::uint32_t levels) noexcept -> std::optional<std::size_t> {
    if (width == 0 || height == 0 || block.bytesPerBlock == 0 || levels == 0 ||
        levels > static_cast<std::uint32_t>(std::bit_width((std::max)(width, height)))) {
        return std::nullopt;
    }
    std::size_t total = 0;
    for (std::uint32_t level = 0; level < levels; ++level) {
        const auto bytes = CheckedMul(static_cast<std::size_t>(block.RowBytes(width)),
                                      static_cast<std::size_t>(block.Rows(height)));
        if (!bytes || *bytes > (std::numeric_limits<std::size_t>::max)() - total) {
            return std::nullopt;
        }
        total += *bytes;
        width = (std::max)(width / 2, 1U);
        height = (std::max)(height / 2, 1U);
    }
    return total;
}

[[nodiscard]] auto GetTextureFormatBytesPerPixel(duct::resource::TextureFormat format) noexcept
    -> std::uint32_t {
    const auto block = duct::resource::TextureFormatBlockLayout(format);
    return block.compressed ? 0 : block.bytesPerBlock;
}

} // namespace

namespace duct::resource {

[[nodiscard]] auto TextureFormatStorageId(duct::resource::TextureFormat format) noexcept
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
    case duct::resource::TextureFormat::BC1_UNorm:
        return 4;
    case duct::resource::TextureFormat::BC1_SRGB:
        return 5;
    case duct::resource::TextureFormat::BC3_UNorm:
        return 6;
    case duct::resource::TextureFormat::BC3_SRGB:
        return 7;
    case duct::resource::TextureFormat::BC5_UNorm:
        return 8;
    case duct::resource::TextureFormat::BC7_UNorm:
        return 9;
    case duct::resource::TextureFormat::BC7_SRGB:
        return 10;
    case duct::resource::TextureFormat::BC6H_UFloat:
        return 11;
    case duct::resource::TextureFormat::Unknown:
        return std::numeric_limits<std::uint32_t>::max();
    }
    return std::numeric_limits<std::uint32_t>::max();
}

[[nodiscard]] auto TextureFormatFromStorageId(std::uint32_t value) noexcept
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
    case 4:
        return duct::resource::TextureFormat::BC1_UNorm;
    case 5:
        return duct::resource::TextureFormat::BC1_SRGB;
    case 6:
        return duct::resource::TextureFormat::BC3_UNorm;
    case 7:
        return duct::resource::TextureFormat::BC3_SRGB;
    case 8:
        return duct::resource::TextureFormat::BC5_UNorm;
    case 9:
        return duct::resource::TextureFormat::BC7_UNorm;
    case 10:
        return duct::resource::TextureFormat::BC7_SRGB;
    case 11:
        return duct::resource::TextureFormat::BC6H_UFloat;
    default:
        return duct::resource::TextureFormat::Unknown;
    }
}

static constexpr std::uint32_t kMagicDTEX = 0x58455444; // "DTEX" in LE
static constexpr std::uint32_t kFormatVersion = 3;
static constexpr std::size_t kHeaderSize = 28;

auto TextureFormatBlockLayout(TextureFormat format) noexcept -> core::TextureBlockLayout {
    switch (format) {
    case TextureFormat::BC1_UNorm:
    case TextureFormat::BC1_SRGB:
        return {true, 4, 4, 1, 8};
    case TextureFormat::BC3_UNorm:
    case TextureFormat::BC3_SRGB:
    case TextureFormat::BC5_UNorm:
    case TextureFormat::BC7_UNorm:
    case TextureFormat::BC7_SRGB:
    case TextureFormat::BC6H_UFloat:
        return {true, 4, 4, 1, 16};
    case TextureFormat::R16G16B16A16_SFloat:
        return {false, 1, 1, 1, 8};
    case TextureFormat::R16G16_SFloat:
    case TextureFormat::R8G8B8A8_UNorm:
    case TextureFormat::R8G8B8A8_SRGB:
        return {false, 1, 1, 1, 4};
    case TextureFormat::Unknown:
        return {};
    }
    return {};
}

TextureResource::TextureResource() : Resource(TypeHash("duct.resource.TextureResource")) {}

TextureResource::TextureResource(std::uint32_t width, std::uint32_t height, TextureFormat format,
                                 std::vector<std::byte> pixels, std::uint32_t mipLevels)
    : Resource(TypeHash("duct.resource.TextureResource")), width_(width), height_(height),
      format_(format), mipLevels_(mipLevels), pixels_(std::move(pixels)) {
    DUCT_ASSERT(width > 0 && height > 0 && format != TextureFormat::Unknown,
                "TextureResource: width and height must be positive, format must not be Unknown");

    const auto block = TextureFormatBlockLayout(format);
    DUCT_ASSERT(block.bytesPerBlock != 0, "TextureResource: unsupported texture format");

    [[maybe_unused]] const auto expectedByteSize =
        MipChainByteSize(width, height, block, mipLevels);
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
    const auto block = TextureFormatBlockLayout(format_);
    auto width = width_;
    auto height = height_;
    for (std::uint32_t i = 0; i < level; ++i) {
        offset += static_cast<std::size_t>(block.RowBytes(width) * block.Rows(height));
        width = (std::max)(width / 2, 1U);
        height = (std::max)(height / 2, 1U);
    }
    return std::span{pixels_}.subspan(
        offset, static_cast<std::size_t>(block.RowBytes(width) * block.Rows(height)));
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

    const auto block = TextureFormatBlockLayout(fmt);
    const auto expectedSize = MipChainByteSize(w, h, block, texture.GetMipLevels());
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
    WriteU32LE(out, TextureFormatStorageId(fmt));
    WriteU32LE(out, texture.GetMipLevels());

    // Pixel data
    out.insert(out.end(), pixelData.begin(), pixelData.end());

    return Result<std::vector<std::byte>>::Ok(std::move(out));
}

namespace {

struct TextureHeader {
    std::uint32_t width;
    std::uint32_t height;
    TextureFormat format;
    std::uint32_t mipLevels;
};

auto ParseTextureHeader(std::span<const std::byte> data, std::size_t fileSize)
    -> Result<TextureHeader> {
    if (fileSize < kHeaderSize) {
        return Result<TextureHeader>::Err(
            duct::ErrorCode::InvalidData,
            "Data too small for " + std::string(duct::resource::kTextureFileExtension) +
                " header (got " + std::to_string(fileSize) +
                " bytes, need >= " + std::to_string(kHeaderSize) + ")",
            duct::ErrorSubsystem::Resource);
    }

    const std::byte* ptr = data.data();

    std::uint32_t magic = ReadU32LE(ptr);
    if (magic != kMagicDTEX) {
        return Result<TextureHeader>::Err(duct::ErrorCode::InvalidData,
                                          "Bad magic: expected 0x" + std::to_string(kMagicDTEX) +
                                              " (DTEX), got 0x" + std::to_string(magic),
                                          duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t version = ReadU32LE(ptr);
    if (version != kFormatVersion) {
        return Result<TextureHeader>::Err(duct::ErrorCode::InvalidData,
                                          "Unsupported version: " + std::to_string(version) +
                                              ", expected " + std::to_string(kFormatVersion) +
                                              "; reimport the source or regenerate the texture",
                                          duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t flags = ReadU32LE(ptr);
    if (flags != 0) {
        return Result<TextureHeader>::Err(duct::ErrorCode::InvalidData,
                                          "Non-zero flags: " + std::to_string(flags),
                                          duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t width = ReadU32LE(ptr);
    if (width == 0) {
        return Result<TextureHeader>::Err(duct::ErrorCode::InvalidData, "Zero width",
                                          duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t height = ReadU32LE(ptr);
    if (height == 0) {
        return Result<TextureHeader>::Err(duct::ErrorCode::InvalidData, "Zero height",
                                          duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t formatValue = ReadU32LE(ptr);
    auto format = TextureFormatFromStorageId(formatValue);
    if (format == TextureFormat::Unknown) {
        return Result<TextureHeader>::Err(duct::ErrorCode::InvalidData,
                                          "Unsupported texture format value: " +
                                              std::to_string(formatValue),
                                          duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    const std::uint32_t mipLevels = ReadU32LE(ptr);

    const auto block = TextureFormatBlockLayout(format);
    const auto pixelDataSize = MipChainByteSize(width, height, block, mipLevels);
    if (!pixelDataSize.has_value()) {
        return Result<TextureHeader>::Err(duct::ErrorCode::InvalidData,
                                          "Texture mip layout is invalid or overflows",
                                          duct::ErrorSubsystem::Resource);
    }

    if (fileSize - kHeaderSize != *pixelDataSize) {
        return Result<TextureHeader>::Err(duct::ErrorCode::InvalidData,
                                          "Size mismatch: have " + std::to_string(fileSize) +
                                              " bytes, expected " + std::to_string(*pixelDataSize) +
                                              " pixel bytes plus header",
                                          duct::ErrorSubsystem::Resource);
    }

    return Result<TextureHeader>::Ok({width, height, format, mipLevels});
}

} // namespace

auto ReadTextureMipForExtent(std::istream& input, std::size_t fileSize, std::uint32_t targetEdge)
    -> Result<TextureFileMip> {
    std::array<std::byte, kHeaderSize> headerBytes{};
    if (!input.read(reinterpret_cast<char*>(headerBytes.data()), headerBytes.size())) {
        return Result<TextureFileMip>::Err(ErrorCode::InvalidData, "Cannot read DTEX header",
                                           ErrorSubsystem::Resource);
    }
    auto parsed = ParseTextureHeader(headerBytes, fileSize);
    if (parsed.IsErr())
        return Result<TextureFileMip>::Err(std::move(parsed).TakeError());
    const auto header = parsed.Unwrap();
    const auto block = TextureFormatBlockLayout(header.format);
    auto width = header.width;
    auto height = header.height;
    auto offset = kHeaderSize;
    for (std::uint32_t level = 1; level < header.mipLevels; ++level) {
        const auto nextWidth = (std::max)(width / 2, 1U);
        const auto nextHeight = (std::max)(height / 2, 1U);
        if ((std::max)(nextWidth, nextHeight) < targetEdge)
            break;
        offset += static_cast<std::size_t>(block.RowBytes(width) * block.Rows(height));
        width = nextWidth;
        height = nextHeight;
    }
    const auto size = static_cast<std::size_t>(block.RowBytes(width) * block.Rows(height));
    std::vector<std::byte> pixels(size);
    input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!input.read(reinterpret_cast<char*>(pixels.data()), static_cast<std::streamsize>(size))) {
        return Result<TextureFileMip>::Err(ErrorCode::PlatformFailure, "Cannot read DTEX mip",
                                           ErrorSubsystem::Resource);
    }
    return Result<TextureFileMip>::Ok(
        {TextureResource(width, height, header.format, std::move(pixels)), header.width,
         header.height});
}

} // namespace duct::resource

auto duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::TextureResource> {
    using namespace duct::resource;
    auto parsed = ParseTextureHeader(data, data.size());
    if (parsed.IsErr())
        return Result<TextureResource>::Err(std::move(parsed).TakeError());
    const auto header = parsed.Unwrap();
    std::vector<std::byte> pixels(data.begin() + kHeaderSize, data.end());
    return Result<TextureResource>::Ok(TextureResource(header.width, header.height, header.format,
                                                       std::move(pixels), header.mipLevels));
}
