#if defined(_WIN32)
#define STBI_WINDOWS_UTF8
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include "tools/asset_importer/texture_decode.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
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
                                        "Decoded image has invalid dimensions",
                                        duct::ErrorSubsystem::Tooling);
    }

    const auto pixelCount =
        CheckedMul(static_cast<std::size_t>(width), static_cast<std::size_t>(height));
    if (!pixelCount.has_value()) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData, "Decoded image dimensions overflow",
                                        duct::ErrorSubsystem::Tooling);
    }
    const auto byteCount = CheckedMul(*pixelCount, 4);
    if (!byteCount.has_value()) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData, "Decoded image byte size overflow",
                                        duct::ErrorSubsystem::Tooling);
    }
    if (*byteCount > kMaxDecodedTextureBytes) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "Decoded image exceeds maximum supported size",
                                        duct::ErrorSubsystem::Tooling);
    }

    return Result<std::size_t>::Ok(*byteCount);
}

[[nodiscard]] auto CheckedRgbaByteCount(std::uint32_t width, std::uint32_t height)
    -> Result<std::size_t> {
    if (width == 0 || height == 0) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "Decoded image has invalid dimensions",
                                        duct::ErrorSubsystem::Tooling);
    }

    const auto pixelCount =
        CheckedMul(static_cast<std::size_t>(width), static_cast<std::size_t>(height));
    if (!pixelCount.has_value()) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData, "Decoded image dimensions overflow",
                                        duct::ErrorSubsystem::Tooling);
    }
    const auto byteCount = CheckedMul(*pixelCount, 4);
    if (!byteCount.has_value()) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData, "Decoded image byte size overflow",
                                        duct::ErrorSubsystem::Tooling);
    }
    if (*byteCount > kMaxDecodedTextureBytes) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "Decoded image exceeds maximum supported size",
                                        duct::ErrorSubsystem::Tooling);
    }

    return Result<std::size_t>::Ok(*byteCount);
}

[[nodiscard]] auto ReadFileBytes(const std::filesystem::path& path)
    -> Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileNotFound,
                                                   "Texture file not found: " + path.string(),
                                                   duct::ErrorSubsystem::Tooling);
    }

    const auto size = file.tellg();
    if (size <= 0) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Texture file is empty: " + path.string(),
                                                   duct::ErrorSubsystem::Tooling);
    }
    if (static_cast<std::uint64_t>(size) >
        static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Texture file exceeds stb input size limit: " + path.string(),
            duct::ErrorSubsystem::Tooling);
    }

    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!file.good() && !file.eof()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Failed to read texture file: " + path.string(),
                                                   duct::ErrorSubsystem::Tooling);
    }
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

[[nodiscard]] auto DecodeStbiMemoryToRgba8(std::span<const std::byte> bytes, std::string_view label)
    -> Result<DecodedTexture> {
    if (bytes.empty()) {
        return Result<DecodedTexture>::Err(ErrorCode::InvalidData,
                                           "Encoded image is empty: " + std::string(label),
                                           duct::ErrorSubsystem::Tooling);
    }
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return Result<DecodedTexture>::Err(ErrorCode::InvalidData,
                                           "Encoded image exceeds stb input size limit: " +
                                               std::string(label),
                                           duct::ErrorSubsystem::Tooling);
    }

    const auto* data = reinterpret_cast<const stbi_uc*>(bytes.data());
    const int byteCount = static_cast<int>(bytes.size());
    int infoW = 0;
    int infoH = 0;
    int infoComp = 0;
    (void)infoComp;
    if (stbi_info_from_memory(data, byteCount, &infoW, &infoH, &infoComp) != 0) {
        auto preflightResult = CheckedRgbaByteCount(infoW, infoH);
        if (preflightResult.IsErr()) {
            return Result<DecodedTexture>::Err(std::move(preflightResult).TakeError());
        }
    }

    int w = 0;
    int h = 0;
    int comp = 0;
    unsigned char* decoded = stbi_load_from_memory(data, byteCount, &w, &h, &comp, 4);
    if (!decoded) {
        const char* reason = stbi_failure_reason();
        return Result<DecodedTexture>::Err(ErrorCode::InvalidData,
                                           "Failed to decode image '" + std::string(label) +
                                               "': " + (reason ? reason : "unknown error"),
                                           duct::ErrorSubsystem::Tooling);
    }

    auto byteCountResult = CheckedRgbaByteCount(w, h);
    if (byteCountResult.IsErr()) {
        stbi_image_free(decoded);
        return Result<DecodedTexture>::Err(std::move(byteCountResult).TakeError());
    }
    const auto rgbaByteCount = std::move(byteCountResult).Unwrap();

    DecodedTexture texture;
    texture.width = static_cast<std::uint32_t>(w);
    texture.height = static_cast<std::uint32_t>(h);
    texture.pixels.resize(rgbaByteCount);
    std::memcpy(texture.pixels.data(), decoded, rgbaByteCount);
    stbi_image_free(decoded);

    return Result<DecodedTexture>::Ok(std::move(texture));
}

} // namespace

auto DecodeImageFileToRgba8(const std::filesystem::path& path) -> Result<DecodedTexture> {
    return ReadFileBytes(path).AndThen(
        [&](auto bytes) { return DecodeStbiMemoryToRgba8(bytes, path.string()); });
}

auto DecodeImageMemoryToRgba8(std::span<const std::byte> bytes, std::string_view label)
    -> Result<DecodedTexture> {
    return DecodeStbiMemoryToRgba8(bytes, label);
}

auto DecodeBgra8ToRgba8(std::uint32_t width, std::uint32_t height,
                        std::span<const std::byte> bgraPixels) -> Result<DecodedTexture> {
    auto byteCountResult = CheckedRgbaByteCount(width, height);
    if (byteCountResult.IsErr()) {
        return Result<DecodedTexture>::Err(std::move(byteCountResult).TakeError());
    }
    const auto byteCount = std::move(byteCountResult).Unwrap();
    if (bgraPixels.size() != byteCount) {
        return Result<DecodedTexture>::Err(ErrorCode::InvalidData,
                                           "Embedded BGRA texture byte size mismatch: have " +
                                               std::to_string(bgraPixels.size()) + ", expected " +
                                               std::to_string(byteCount),
                                           duct::ErrorSubsystem::Tooling);
    }

    DecodedTexture decoded;
    decoded.width = width;
    decoded.height = height;
    decoded.pixels.resize(byteCount);
    for (std::size_t i = 0; i < byteCount; i += 4) {
        decoded.pixels[i + 0] = bgraPixels[i + 2];
        decoded.pixels[i + 1] = bgraPixels[i + 1];
        decoded.pixels[i + 2] = bgraPixels[i + 0];
        decoded.pixels[i + 3] = bgraPixels[i + 3];
    }

    return Result<DecodedTexture>::Ok(std::move(decoded));
}

auto DecodeHdrFile(const std::filesystem::path& path)
    -> Result<render_assets::EquirectangularRadiance> {
    DUCT_TRY_ASSIGN(auto filename, io::PathToUtf8(path));
    if (path.extension() != ".hdr" || !stbi_is_hdr(filename.c_str()))
        return Result<render_assets::EquirectangularRadiance>::Err(
            ErrorCode::InvalidData, "Environment input must be a Radiance .hdr file",
            ErrorSubsystem::Tooling);
    int width = 0, height = 0, channels = 0;
    std::unique_ptr<float, void (*)(void*)> data(
        stbi_loadf(filename.c_str(), &width, &height, &channels, 4), stbi_image_free);
    if (!data)
        return Result<render_assets::EquirectangularRadiance>::Err(
            ErrorCode::InvalidData, "HDR decode failed: " + std::string(stbi_failure_reason()),
            ErrorSubsystem::Tooling);
    if (width <= 0 || height <= 0 ||
        static_cast<std::uint64_t>(width) * height > kMaxDecodedTextureBytes / sizeof(math::float4))
        return Result<render_assets::EquirectangularRadiance>::Err(
            ErrorCode::InvalidData, "HDR exceeds the decoded image byte budget",
            ErrorSubsystem::Tooling);
    render_assets::EquirectangularRadiance image{.width = static_cast<std::uint32_t>(width),
                                                 .height = static_cast<std::uint32_t>(height),
                                                 .pixels = {}};
    image.pixels.resize(static_cast<std::size_t>(width) * height);
    for (std::size_t pixel = 0; pixel < image.pixels.size(); ++pixel) {
        const auto* rgba = data.get() + pixel * 4;
        image.pixels[pixel] = {rgba[0], rgba[1], rgba[2], rgba[3]};
    }
    return Result<render_assets::EquirectangularRadiance>::Ok(std::move(image));
}

} // namespace duct::asset_importer
