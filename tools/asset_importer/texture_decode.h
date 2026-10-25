#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/render_assets/environment/environment_convolution.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace duct::asset_importer {

[[nodiscard]] auto DecodeHdrFile(const std::filesystem::path& path)
    -> Result<render_assets::EquirectangularRadiance>;
[[nodiscard]] auto DecodeHdrMemory(std::span<const std::byte> bytes, std::string_view label)
    -> Result<render_assets::EquirectangularRadiance>;

struct DecodedTexture {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::byte> pixels;
};

[[nodiscard]] auto DecodeImageFileToRgba8(const std::filesystem::path& path)
    -> Result<DecodedTexture>;
[[nodiscard]] auto DecodeImageMemoryToRgba8(std::span<const std::byte> bytes,
                                            std::string_view label) -> Result<DecodedTexture>;
[[nodiscard]] auto DecodeBgra8ToRgba8(std::uint32_t width, std::uint32_t height,
                                      std::span<const std::byte> bgraPixels)
    -> Result<DecodedTexture>;

} // namespace duct::asset_importer
