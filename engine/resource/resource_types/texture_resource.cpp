#include "engine/resource/resource_types/texture_resource.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result.h"
#include "engine/core/error/result_macros.h"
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

template <typename Visitor>
[[nodiscard]] auto WalkMipLayout(std::uint32_t width, std::uint32_t height,
                                 duct::core::TextureBlockLayout block, std::uint32_t levels,
                                 std::uint64_t offset, Visitor visit)
    -> std::optional<std::uint64_t> {
    if (width == 0 || height == 0 || block.bytesPerBlock == 0 || levels == 0 ||
        levels > static_cast<std::uint32_t>(std::bit_width((std::max)(width, height)))) {
        return std::nullopt;
    }
    for (std::uint32_t level = 0; level < levels; ++level) {
        const auto pitch = block.RowBytes(width);
        const auto rows = static_cast<std::uint32_t>(block.Rows(height));
        if (rows > ((std::numeric_limits<std::uint64_t>::max)() - offset) / pitch)
            return std::nullopt;
        const auto bytes = pitch * rows;
        visit(duct::resource::TextureFileLevel{width, height, offset, pitch, rows, bytes});
        offset += bytes;
        width = (std::max)(width / 2, 1U);
        height = (std::max)(height / 2, 1U);
    }
    return offset;
}

[[nodiscard]] auto MipChainByteSize(std::uint32_t width, std::uint32_t height,
                                    duct::core::TextureBlockLayout block,
                                    std::uint32_t levels) noexcept -> std::optional<std::size_t> {
    const auto end = WalkMipLayout(width, height, block, levels, 0, [](auto) {});
    if (!end || *end > (std::numeric_limits<std::size_t>::max)())
        return std::nullopt;
    return static_cast<std::size_t>(*end);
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
    out.reserve(kTextureFileHeaderBytes + *expectedSize);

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

auto ParseTextureHeader(std::span<const std::byte> data, std::uint64_t fileSize)
    -> Result<TextureFileLayout> {
    if (fileSize < kTextureFileHeaderBytes) {
        return Result<TextureFileLayout>::Err(
            duct::ErrorCode::InvalidData,
            "Data too small for " + std::string(duct::resource::kTextureFileExtension) +
                " header (got " + std::to_string(fileSize) +
                " bytes, need >= " + std::to_string(kTextureFileHeaderBytes) + ")",
            duct::ErrorSubsystem::Resource);
    }

    const std::byte* ptr = data.data();

    std::uint32_t magic = ReadU32LE(ptr);
    if (magic != kMagicDTEX) {
        return Result<TextureFileLayout>::Err(duct::ErrorCode::InvalidData,
                                              "Bad magic: expected 0x" +
                                                  std::to_string(kMagicDTEX) + " (DTEX), got 0x" +
                                                  std::to_string(magic),
                                              duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t version = ReadU32LE(ptr);
    if (version != kFormatVersion) {
        return Result<TextureFileLayout>::Err(duct::ErrorCode::InvalidData,
                                              "Unsupported version: " + std::to_string(version) +
                                                  ", expected " + std::to_string(kFormatVersion) +
                                                  "; reimport the source or regenerate the texture",
                                              duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t flags = ReadU32LE(ptr);
    if (flags != 0) {
        return Result<TextureFileLayout>::Err(duct::ErrorCode::InvalidData,
                                              "Non-zero flags: " + std::to_string(flags),
                                              duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t width = ReadU32LE(ptr);
    if (width == 0) {
        return Result<TextureFileLayout>::Err(duct::ErrorCode::InvalidData, "Zero width",
                                              duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t height = ReadU32LE(ptr);
    if (height == 0) {
        return Result<TextureFileLayout>::Err(duct::ErrorCode::InvalidData, "Zero height",
                                              duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    std::uint32_t formatValue = ReadU32LE(ptr);
    auto format = TextureFormatFromStorageId(formatValue);
    if (format == TextureFormat::Unknown) {
        return Result<TextureFileLayout>::Err(duct::ErrorCode::InvalidData,
                                              "Unsupported texture format value: " +
                                                  std::to_string(formatValue),
                                              duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    const std::uint32_t mipLevels = ReadU32LE(ptr);

    TextureFileLayout layout{width, height, format, mipLevels, fileSize, {}};
    const auto end =
        WalkMipLayout(width, height, TextureFormatBlockLayout(format), mipLevels,
                      kTextureFileHeaderBytes, [&](auto level) { layout.levels.push_back(level); });
    if (!end) {
        return Result<TextureFileLayout>::Err(ErrorCode::InvalidData,
                                              "Texture mip layout is invalid or overflows",
                                              ErrorSubsystem::Resource);
    }
    if (*end != fileSize) {
        return Result<TextureFileLayout>::Err(
            ErrorCode::InvalidData,
            "Size mismatch: have " + std::to_string(fileSize) + " bytes, expected " +
                std::to_string(*end - kTextureFileHeaderBytes) + " pixel bytes plus header",
            ErrorSubsystem::Resource);
    }
    return Result<TextureFileLayout>::Ok(std::move(layout));
}

auto InvalidMipRead() -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData,
                             "DTEX mip read range or destination is invalid",
                             ErrorSubsystem::Resource);
}

auto ReadMipBytes(std::istream& input, std::uint64_t fileBytes, std::uint64_t offset,
                  std::uint64_t bytes, std::span<std::byte> destination) -> Result<void> {
    constexpr auto maxOffset =
        static_cast<std::uint64_t>((std::numeric_limits<std::streamoff>::max)());
    constexpr auto maxRead =
        static_cast<std::uint64_t>((std::numeric_limits<std::streamsize>::max)());
    if (offset < kTextureFileHeaderBytes || offset > fileBytes || bytes > fileBytes - offset ||
        offset > maxOffset || bytes > maxOffset - offset || bytes > maxRead ||
        bytes != destination.size()) {
        return InvalidMipRead();
    }
    input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!input.read(reinterpret_cast<char*>(destination.data()),
                    static_cast<std::streamsize>(bytes))) {
        return Result<void>::Err(ErrorCode::PlatformFailure, "Cannot read DTEX mip",
                                 ErrorSubsystem::Resource);
    }
    return Result<void>::Ok();
}
} // namespace

auto ReadTextureFileLayout(std::istream& input, std::uint64_t fileBytes)
    -> Result<TextureFileLayout> {
    std::array<std::byte, kTextureFileHeaderBytes> headerBytes{};
    if (!input.read(reinterpret_cast<char*>(headerBytes.data()),
                    static_cast<std::streamsize>(headerBytes.size()))) {
        return Result<TextureFileLayout>::Err(ErrorCode::InvalidData, "Cannot read DTEX header",
                                              ErrorSubsystem::Resource);
    }
    return ParseTextureHeader(headerBytes, fileBytes);
}

auto ReadTextureMipRange(std::istream& input, const TextureFileLayout& layout,
                         std::uint32_t firstMip, std::uint32_t mipCount,
                         std::span<std::byte> destination) -> Result<void> {
    if (layout.levels.size() != layout.mipCount || firstMip >= layout.mipCount || mipCount == 0 ||
        mipCount > layout.mipCount - firstMip)
        return InvalidMipRead();
    const auto offset = layout.levels[firstMip].fileOffset;
    auto end = offset;
    for (const auto& mip : std::span(layout.levels).subspan(firstMip, mipCount)) {
        if (mip.fileOffset != end || end > layout.fileBytes || mip.payloadBytes == 0 ||
            mip.payloadBytes > layout.fileBytes - end)
            return InvalidMipRead();
        end += mip.payloadBytes;
    }
    return ReadMipBytes(input, layout.fileBytes, offset, end - offset, destination);
}

auto ReadTextureMipRows(std::istream& input, const TextureFileLayout& layout, std::uint32_t mip,
                        std::uint32_t firstBlockRow, std::uint32_t blockRowCount,
                        std::span<std::byte> destination) -> Result<void> {
    if (mip >= layout.mipCount || layout.levels.size() != layout.mipCount)
        return InvalidMipRead();
    const auto& level = layout.levels[mip];
    if (blockRowCount == 0 || firstBlockRow >= level.blockRows ||
        blockRowCount > level.blockRows - firstBlockRow || level.tightRowBytes == 0 ||
        level.fileOffset > layout.fileBytes ||
        level.payloadBytes > layout.fileBytes - level.fileOffset ||
        level.blockRows > level.payloadBytes / level.tightRowBytes)
        return InvalidMipRead();
    return ReadMipBytes(input, layout.fileBytes,
                        level.fileOffset + firstBlockRow * level.tightRowBytes,
                        blockRowCount * level.tightRowBytes, destination);
}

auto ReadTextureMipForExtent(std::istream& input, std::size_t fileSize, std::uint32_t targetEdge)
    -> Result<TextureFileMip> {
    DUCT_TRY_ASSIGN(const auto layout, ReadTextureFileLayout(input, fileSize));
    std::uint32_t level = 0;
    while (level + 1 < layout.mipCount) {
        const auto& next = layout.levels[level + 1];
        if ((std::max)(next.width, next.height) < targetEdge)
            break;
        ++level;
    }
    const auto& mip = layout.levels[level];
    if (mip.payloadBytes > (std::numeric_limits<std::size_t>::max)() ||
        mip.fileOffset > static_cast<std::uint64_t>((std::numeric_limits<std::streamoff>::max)()) ||
        mip.payloadBytes >
            static_cast<std::uint64_t>((std::numeric_limits<std::streamsize>::max)()) ||
        mip.payloadBytes >
            static_cast<std::uint64_t>((std::numeric_limits<std::streamoff>::max)()) -
                mip.fileOffset) {
        return Result<TextureFileMip>::Err(ErrorCode::InvalidData, "DTEX mip exceeds stream limits",
                                           ErrorSubsystem::Resource);
    }
    std::vector<std::byte> pixels(static_cast<std::size_t>(mip.payloadBytes));
    DUCT_TRY(ReadTextureMipRange(input, layout, level, 1, pixels));
    return Result<TextureFileMip>::Ok(
        {TextureResource(mip.width, mip.height, layout.format, std::move(pixels)), layout.width,
         layout.height});
}

} // namespace duct::resource

auto duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::TextureResource> {
    using namespace duct::resource;
    auto parsed = ParseTextureHeader(data, data.size());
    if (parsed.IsErr())
        return Result<TextureResource>::Err(std::move(parsed).TakeError());
    const auto& header = parsed.Unwrap();
    std::vector<std::byte> pixels(data.begin() + kTextureFileHeaderBytes, data.end());
    return Result<TextureResource>::Ok(TextureResource(header.width, header.height, header.format,
                                                       std::move(pixels), header.mipCount));
}
