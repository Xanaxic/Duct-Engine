#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace duct::asset_importer {

struct DecodedImageRgba8 {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::byte> pixels;
};

[[nodiscard]] auto DecodeImageFileToRgba8(const std::filesystem::path& path)
    -> duct::Result<DecodedImageRgba8>;

} // namespace duct::asset_importer
