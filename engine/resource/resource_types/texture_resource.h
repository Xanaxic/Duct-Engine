#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace duct::resource {

enum class TextureFormat : std::uint8_t {
    Unknown = 0,
    R8G8B8A8_UNorm,
    R8G8B8A8_SRGB,
    R16G16B16A16_SFloat,
    R16G16_SFloat,
};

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
    [[nodiscard]] auto GetBytesPerPixel() const noexcept -> std::uint32_t;

  private:
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    TextureFormat format_ = TextureFormat::Unknown;
    std::uint32_t mipLevels_ = 0;
    std::vector<std::byte> pixels_;
};

[[nodiscard]] auto WriteTextureToBytes(const TextureResource& texture)
    -> Result<std::vector<std::byte>>;

} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::TextureResource, "duct.resource.TextureResource")
