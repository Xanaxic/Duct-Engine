#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include "tools/asset_importer/texture_decode.h"

#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace duct::asset_importer {

namespace {

static constexpr std::size_t kMaxDecodedTextureBytes = 256ULL * 1024ULL * 1024ULL;

[[nodiscard]] auto CheckedMul(std::size_t lhs, std::size_t rhs) noexcept
    -> std::optional<std::size_t> {
    if (lhs != 0 && rhs > std::numeric_limits<std::size_t>::max() / lhs) {
        return std::nullopt;
    }
    return lhs * rhs;
}

[[nodiscard]] auto CheckedRgbaByteCount(int width, int height) -> Result<std::size_t> {
    if (width <= 0 || height <= 0) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "Decoded image has invalid dimensions");
    }

    const auto pixelCount =
        CheckedMul(static_cast<std::size_t>(width), static_cast<std::size_t>(height));
    if (!pixelCount.has_value()) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "Decoded image dimensions overflow");
    }
    const auto byteCount = CheckedMul(*pixelCount, 4);
    if (!byteCount.has_value()) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "Decoded image byte size overflow");
    }
    if (*byteCount > kMaxDecodedTextureBytes) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "Decoded image exceeds maximum supported size");
    }

    return Result<std::size_t>::Ok(*byteCount);
}

} // namespace

auto DecodeImageFileToRgba8(const std::filesystem::path& path) -> Result<DecodedTexture> {
    int w = 0;
    int h = 0;
    int comp = 0;

    const auto pathString = path.string();
    int infoW = 0;
    int infoH = 0;
    int infoComp = 0;
    (void)infoComp;
    if (stbi_info(pathString.c_str(), &infoW, &infoH, &infoComp) != 0) {
        auto preflightResult = CheckedRgbaByteCount(infoW, infoH);
        if (preflightResult.IsErr()) {
            return Result<DecodedTexture>::Err(preflightResult.GetError(),
                                               std::string(preflightResult.GetMessage()));
        }
    }

    unsigned char* data = stbi_load(pathString.c_str(), &w, &h, &comp, 4); // 4 = force RGBA
    if (!data) {
        const char* reason = stbi_failure_reason();
        return Result<DecodedTexture>::Err(
            ErrorCode::InvalidData,
            std::string("Failed to decode image: ") + (reason ? reason : "unknown error"));
    }

    auto byteCountResult = CheckedRgbaByteCount(w, h);
    if (byteCountResult.IsErr()) {
        stbi_image_free(data);
        return Result<DecodedTexture>::Err(byteCountResult.GetError(),
                                            std::string(byteCountResult.GetMessage()));
    }
    const auto byteCount = std::move(byteCountResult).Unwrap();

    DecodedTexture decoded;
    decoded.width = static_cast<std::uint32_t>(w);
    decoded.height = static_cast<std::uint32_t>(h);
    decoded.pixels.resize(byteCount);
    std::memcpy(decoded.pixels.data(), data, byteCount);

    stbi_image_free(data);

    return Result<DecodedTexture>::Ok(std::move(decoded));
}

} // namespace duct::asset_importer
