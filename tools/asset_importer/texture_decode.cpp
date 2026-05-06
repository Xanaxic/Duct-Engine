#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include "tools/asset_importer/texture_decode.h"

#include <string>

namespace duct::asset_importer {

auto DecodeImageFileToRgba8(const std::filesystem::path& path) -> Result<DecodedTexture> {
    int w = 0;
    int h = 0;
    int comp = 0;

    unsigned char* data =
        stbi_load(path.string().c_str(), &w, &h, &comp, 4); // 4 = force RGBA
    if (!data) {
        const char* reason = stbi_failure_reason();
        return Result<DecodedTexture>::Err(
            ErrorCode::InvalidData,
            std::string("Failed to decode image: ") + (reason ? reason : "unknown error"));
    }

    if (w <= 0 || h <= 0) {
        stbi_image_free(data);
        return Result<DecodedTexture>::Err(ErrorCode::InvalidData,
                                            "Decoded image has invalid dimensions");
    }

    const auto pixelCount = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    const auto byteCount = pixelCount * 4;

    DecodedTexture decoded;
    decoded.width = static_cast<std::uint32_t>(w);
    decoded.height = static_cast<std::uint32_t>(h);
    decoded.pixels.resize(byteCount);
    std::memcpy(decoded.pixels.data(), data, byteCount);

    stbi_image_free(data);

    return Result<DecodedTexture>::Ok(std::move(decoded));
}

} // namespace duct::asset_importer
