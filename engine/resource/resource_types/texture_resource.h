#pragma once

#include "engine/core/error/result.h"
#include "engine/core/image/texture_block_layout.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <span>
#include <vector>

namespace duct::resource {

enum class TextureFormat : std::uint8_t {
    Unknown = 0,
    R8G8B8A8_UNorm,
    R8G8B8A8_SRGB,
    R16G16B16A16_SFloat,
    R16G16_SFloat,
    BC1_UNorm,
    BC1_SRGB,
    BC3_UNorm,
    BC3_SRGB,
    BC5_UNorm,
    BC7_UNorm,
    BC7_SRGB,
    BC6H_UFloat,
};

[[nodiscard]] auto TextureFormatBlockLayout(TextureFormat format) noexcept
    -> core::TextureBlockLayout;

// Stable on-disk tags shared by DTEX and DENV; never serialize enum ordinals.
[[nodiscard]] auto TextureFormatStorageId(TextureFormat format) noexcept -> std::uint32_t;
[[nodiscard]] auto TextureFormatFromStorageId(std::uint32_t id) noexcept -> TextureFormat;

class TextureResource : public Resource {
  public:
    TextureResource();
    TextureResource(std::uint32_t width, std::uint32_t height, TextureFormat format,
                    std::vector<std::byte> pixels, std::uint32_t mipLevels = 1);

    [[nodiscard]] auto GetWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetFormat() const noexcept -> TextureFormat;
    [[nodiscard]] auto GetMipLevels() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetMipData(std::uint32_t level) const noexcept -> std::span<const std::byte>;
    // All mip levels, tightly packed in increasing level order.
    [[nodiscard]] auto GetData() const noexcept -> std::span<const std::byte>;
    [[nodiscard]] auto GetByteSize() const noexcept -> std::size_t;
    // Zero for block-compressed data; use TextureFormatBlockLayout for storage layout.
    [[nodiscard]] auto GetBytesPerPixel() const noexcept -> std::uint32_t;

  private:
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    TextureFormat format_ = TextureFormat::Unknown;
    std::uint32_t mipLevels_ = 0;
    std::vector<std::byte> pixels_;
};

struct TextureFileMip {
    TextureResource texture;
    std::uint32_t sourceWidth;
    std::uint32_t sourceHeight;
};

// Seekable full DTEX stream positioned at byte zero. Reads the header and only the deepest
// available mip whose longest edge is at least targetEdge, or the base mip for smaller sources.
[[nodiscard]] auto ReadTextureMipForExtent(std::istream& input, std::size_t fileSize,
                                           std::uint32_t targetEdge) -> Result<TextureFileMip>;

[[nodiscard]] auto WriteTextureToBytes(const TextureResource& texture)
    -> Result<std::vector<std::byte>>;

} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::TextureResource, "duct.resource.TextureResource")
