#include "texture_decode.h"

#include <algorithm>
#include <limits>
#include <string>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

namespace duct::asset_importer {

auto DecodeImageFileToRgba8(const std::filesystem::path& path)
    -> duct::Result<DecodedImageRgba8> {
    int width = 0;
    int height = 0;
    int components = 0;
    unsigned char* decoded = stbi_load(path.string().c_str(), &width, &height, &components, 4);
    if (decoded == nullptr) {
        const char* reason = stbi_failure_reason();
        return duct::Result<DecodedImageRgba8>::Err(
            duct::ErrorCode::InvalidData,
            "Failed to decode image " + path.string() + ": " +
                (reason != nullptr ? std::string(reason) : std::string("unknown error")));
    }

    if (width <= 0 || height <= 0) {
        stbi_image_free(decoded);
        return duct::Result<DecodedImageRgba8>::Err(duct::ErrorCode::InvalidData,
                                                    "Decoded image has invalid dimensions");
    }
    const auto pixelCount = static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
    if (pixelCount > std::numeric_limits<std::size_t>::max() / 4U) {
        stbi_image_free(decoded);
        return duct::Result<DecodedImageRgba8>::Err(duct::ErrorCode::InvalidData,
                                                    "Decoded image byte size overflows");
    }

    const auto byteSize = static_cast<std::size_t>(pixelCount * 4U);
    std::vector<std::byte> pixels(byteSize);
    std::copy_n(reinterpret_cast<const std::byte*>(decoded), byteSize, pixels.data());
    stbi_image_free(decoded);

    return duct::Result<DecodedImageRgba8>::Ok(
        DecodedImageRgba8{static_cast<std::uint32_t>(width),
                          static_cast<std::uint32_t>(height), std::move(pixels)});
}

} // namespace duct::asset_importer
