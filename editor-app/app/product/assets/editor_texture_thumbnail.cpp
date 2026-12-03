#include "editor-app/app/product/editor_texture_thumbnail.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "engine/core/profiler/profiler.h"
#include "engine/resource/resource_types/environment_resource.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/log/log.h"
#include "engine/core/math/packing.h"
#include "tools/texture_codec/texture_codec.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace duct::editor {
namespace {

auto ReadTexture(const std::filesystem::path& path) -> Result<resource::TextureFileMip> {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) {
        return Result<resource::TextureFileMip>::Err(
            ErrorCode::FileNotFound, "Thumbnail texture is unavailable", ErrorSubsystem::Editor);
    }
    const auto length = stream.tellg();
    if (length < 0 || length > 1024LL * 1024 * 1024) {
        return Result<resource::TextureFileMip>::Err(
            ErrorCode::InvalidData, "Thumbnail texture size is invalid", ErrorSubsystem::Editor);
    }
    stream.seekg(0);
    return resource::ReadTextureMipForExtent(stream, static_cast<std::size_t>(length),
                                             kThumbnailExtent);
}

auto ReadEnvironmentFace(const std::filesystem::path& path) -> Result<resource::TextureFileMip> {
    DUCT_TRY_ASSIGN(const auto bytes, ReadBinaryFile(path, 1024ULL * 1024 * 1024));
    DUCT_TRY_ASSIGN(const auto environment,
                    resource::Traits<resource::EnvironmentResource>::LoadFromBytes(bytes));
    const auto format = environment.GetEnvCubemapFormat();
    const auto layout = resource::TextureFormatBlockLayout(format);
    const auto baseSize = environment.GetEnvCubemapSize();
    auto size = baseSize;
    auto data = environment.GetEnvCubemapData();
    // Use the +Z face, from the mip just large enough for the thumbnail.
    const auto faceSize = data.size() / 6;
    data = data.subspan(4 * faceSize, faceSize);
    for (std::uint32_t level = 1;
         size > kThumbnailExtent && level < environment.GetEnvCubemapMipLevels(); ++level) {
        data = data.subspan(static_cast<std::size_t>(layout.RowBytes(size) * layout.Rows(size)));
        size = std::max(1U, size / 2);
    }
    data = data.first(static_cast<std::size_t>(layout.RowBytes(size) * layout.Rows(size)));
    return Result<resource::TextureFileMip>::Ok(
        {.texture = resource::TextureResource(size, size, format, {data.begin(), data.end()}),
         .sourceWidth = size,
         .sourceHeight = size});
}

auto Linear(float value) -> float {
    return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
}
auto Srgb(float value) -> float {
    return value <= 0.0031308F ? value * 12.92F : 1.055F * std::pow(value, 1.0F / 2.4F) - 0.055F;
}

struct ThumbnailSize {
    std::uint32_t width;
    std::uint32_t height;
};

auto FitThumbnail(std::uint32_t width, std::uint32_t height) -> ThumbnailSize {
    const double scale =
        std::min(1.0, static_cast<double>(kThumbnailExtent) / std::max(width, height));
    return {std::max(1U, static_cast<std::uint32_t>(std::lround(width * scale))),
            std::max(1U, static_cast<std::uint32_t>(std::lround(height * scale)))};
}

auto EncodeChannel(float value, std::uint32_t channel) -> std::byte {
    if (channel < 3)
        value = Srgb(value);
    return static_cast<std::byte>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
}

template <class Read>
auto Resize(std::uint32_t width, std::uint32_t height, ThumbnailSize output, const Read& read)
    -> resource::TextureResource {
    const auto [outWidth, outHeight] = output;
    std::vector<std::byte> pixels(static_cast<std::size_t>(outWidth) * outHeight * 4);
    if (width == outWidth && height == outHeight) {
        for (std::uint32_t y = 0; y < height; ++y) {
            for (std::uint32_t x = 0; x < width; ++x) {
                for (std::uint32_t c = 0; c < 4; ++c) {
                    pixels[(static_cast<std::size_t>(y) * width + x) * 4 + c] =
                        EncodeChannel(read(x, y, c), c);
                }
            }
        }
        return resource::TextureResource(outWidth, outHeight,
                                         resource::TextureFormat::R8G8B8A8_SRGB, std::move(pixels));
    }
    for (std::uint32_t y = 0; y < outHeight; ++y) {
        const double top = static_cast<double>(y) * height / outHeight;
        const double bottom = static_cast<double>(y + 1) * height / outHeight;
        for (std::uint32_t x = 0; x < outWidth; ++x) {
            const double left = static_cast<double>(x) * width / outWidth;
            const double right = static_cast<double>(x + 1) * width / outWidth;
            std::array<double, 4> sum{};
            for (auto sy = static_cast<std::uint32_t>(top); sy < std::ceil(bottom) && sy < height;
                 ++sy) {
                for (auto sx = static_cast<std::uint32_t>(left);
                     sx < std::ceil(right) && sx < width; ++sx) {
                    const double weight = (std::min(bottom, sy + 1.0) - std::max(top, double(sy))) *
                                          (std::min(right, sx + 1.0) - std::max(left, double(sx)));
                    for (std::uint32_t c = 0; c < 4; ++c)
                        sum[c] += weight * read(sx, sy, c);
                }
            }
            for (std::uint32_t c = 0; c < 4; ++c) {
                auto value = static_cast<float>(sum[c] / ((right - left) * (bottom - top)));
                pixels[(static_cast<std::size_t>(y) * outWidth + x) * 4 + c] =
                    EncodeChannel(value, c);
            }
        }
    }
    return resource::TextureResource(outWidth, outHeight, resource::TextureFormat::R8G8B8A8_SRGB,
                                     std::move(pixels));
}

auto ResizeUncompressed(const resource::TextureResource& source, ThumbnailSize output)
    -> resource::TextureResource {
    const auto width = source.GetWidth();
    const auto height = source.GetHeight();
    const auto format = source.GetFormat();
    const bool srgb = format == resource::TextureFormat::R8G8B8A8_SRGB;
    const bool half = format == resource::TextureFormat::R16G16B16A16_SFloat ||
                      format == resource::TextureFormat::R16G16_SFloat;
    const auto channels = format == resource::TextureFormat::R16G16_SFloat ? 2U : 4U;
    const auto data = source.GetMipData(0);
    if (srgb && width == output.width && height == output.height)
        return resource::TextureResource(width, height, format, {data.begin(), data.end()});
    const auto read = [&](std::uint32_t x, std::uint32_t y, std::uint32_t c) {
        if (c >= channels)
            return c == 3 ? 1.0F : 0.0F;
        const auto pixel = (static_cast<std::size_t>(y) * width + x) * channels + c;
        float value;
        if (half) {
            std::uint16_t bits;
            std::memcpy(&bits, data.data() + pixel * 2, 2);
            value = math::HalfBitsToFloat(bits);
            value = std::isnan(value) ? 0.0F : std::clamp(value, 0.0F, 1.0F);
        } else {
            value = static_cast<float>(std::to_integer<unsigned char>(data[pixel])) / 255.0F;
        }
        return srgb && c < 3 ? Linear(value) : value;
    };
    return Resize(width, height, output, read);
}

} // namespace

auto ResizeTextureThumbnail(const resource::TextureResource& source) -> resource::TextureResource {
    return ResizeUncompressed(source, FitThumbnail(source.GetWidth(), source.GetHeight()));
}

auto ForwardThumbnailKey(core::AssetId asset, std::span<const core::ArtifactId> dependencies)
    -> std::string {
    std::string input = "duct.thumbnail.forward-preview.128.recipe1:" + core::FormatGuid(asset);
    for (const auto artifact : dependencies)
        input += ":" + core::FormatGuid(artifact);
    return core::FormatSha256Hex(
        core::Sha256(std::as_bytes(std::span(input.data(), input.size()))));
}

auto TextureThumbnailKey(core::AssetId asset, const core::Sha256Digest& content,
                         core::ArtifactId artifact) -> std::string {
    const std::string recipe =
        "duct.thumbnail.box-linear.srgb.128.recipe2:" + core::FormatGuid(asset) + ":" +
        core::FormatSha256Hex(content) + ":" + core::FormatGuid(artifact);
    return core::FormatSha256Hex(
        core::Sha256(std::as_bytes(std::span{recipe.data(), recipe.size()})));
}

auto LoadTextureThumbnail(const std::filesystem::path& source, const std::filesystem::path& cache,
                          const std::atomic_bool& cancelled, bool environment)
    -> Result<TextureThumbnailLoad> {
    DUCT_PROFILE_SCOPE("Texture thumbnail", duct::profiler::Owner::Editor);
    if (cancelled.load()) {
        return Result<TextureThumbnailLoad>::Err(
            ErrorCode::OperationCancelled, "Thumbnail request cancelled", ErrorSubsystem::Editor);
    }
    auto cached = ReadTexture(cache);
    if (cached.IsOk() &&
        cached.Unwrap().texture.GetFormat() == resource::TextureFormat::R8G8B8A8_SRGB &&
        cached.Unwrap().sourceWidth <= kThumbnailExtent &&
        cached.Unwrap().sourceHeight <= kThumbnailExtent) {
        return Result<TextureThumbnailLoad>::Ok({std::move(cached).Unwrap().texture, true});
    }
    DUCT_TRY_ASSIGN(auto mip, environment ? ReadEnvironmentFace(source) : ReadTexture(source));
    const auto& texture = mip.texture;
    const auto output = FitThumbnail(mip.sourceWidth, mip.sourceHeight);
    auto resizedResult = [&]() -> Result<resource::TextureResource> {
        const auto format = texture.GetFormat();
        if (resource::TextureFormatBlockLayout(format).compressed) {
            DUCT_TRY_ASSIGN(auto decoded,
                            texture_codec::DecodeImage({.width = texture.GetWidth(),
                                                        .height = texture.GetHeight(),
                                                        .format = format,
                                                        .pixels = texture.GetMipData(0)}));
            return Result<resource::TextureResource>::Ok(Resize(
                texture.GetWidth(), texture.GetHeight(), output,
                [&](std::uint32_t x, std::uint32_t y, std::uint32_t channel) {
                    const auto& pixel = decoded[std::size_t(y) * texture.GetWidth() + x];
                    if (format == resource::TextureFormat::BC5_UNorm && channel == 2) {
                        const float nx = 2.F * pixel[0] - 1.F;
                        const float ny = 2.F * pixel[1] - 1.F;
                        return 0.5F + 0.5F * std::sqrt(std::max(0.F, 1.F - nx * nx - ny * ny));
                    }
                    const float value = pixel[channel];
                    return std::isnan(value) ? 0.F : std::clamp(value, 0.F, 1.F);
                }));
        }
        return Result<resource::TextureResource>::Ok(ResizeUncompressed(texture, output));
    }();
    DUCT_TRY_ASSIGN(auto resized, std::move(resizedResult));
    if (!cancelled.load()) {
        DUCT_TRY_ASSIGN(auto bytes, resource::WriteTextureToBytes(resized));
        std::error_code error;
        std::filesystem::create_directories(cache.parent_path(), error);
        if (!error) {
            // A rebuildable cache write failure does not hide the generated preview.
            auto saved = io::WriteBinaryFileAtomic(cache, bytes);
            if (saved.IsErr()) {
                log::WriteErrorAt(
                    log::Level::Warn, {"AssetThumbnails"}, __FILE__, __LINE__,
                    std::move(saved).TakeError().WithContext("Thumbnail cache write failed"));
            }
        } else {
            DUCT_LOG_WARN(log::Category{"AssetThumbnails"}, "Thumbnail cache directory failed: %s",
                          error.message().c_str());
        }
    }
    return Result<TextureThumbnailLoad>::Ok({std::move(resized), false});
}

void ThumbnailSlots::Reset(std::uint64_t epoch) {
    epoch_ = epoch;
    clock_ = 0;
    cells_ = {};
}
void ThumbnailSlots::SetVisible(std::span<const std::string> keys) {
    ++clock_;
    for (auto& cell : cells_) {
        cell.visible = std::find(keys.begin(), keys.end(), cell.key) != keys.end();
        if (cell.visible)
            cell.touched = clock_;
    }
}
auto ThumbnailSlots::Find(std::string_view key) const -> std::optional<std::size_t> {
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        if (cells_[i].ready && cells_[i].key == key)
            return i;
    }
    return std::nullopt;
}
auto ThumbnailSlots::Reserve(std::string_view key, std::uint64_t epoch)
    -> std::optional<std::size_t> {
    if (epoch != epoch_)
        return std::nullopt;
    std::optional<std::size_t> candidate;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        if (cells_[i].key.empty()) {
            candidate = i;
            break;
        }
        if (!cells_[i].visible && (!candidate || cells_[i].touched < cells_[*candidate].touched))
            candidate = i;
    }
    if (candidate)
        cells_[*candidate] = {std::string(key), ++clock_, true, false};
    return candidate;
}
void ThumbnailSlots::Confirm(std::size_t slot) {
    cells_[slot].ready = true;
}
void ThumbnailSlots::Discard(std::size_t slot) {
    cells_[slot] = {};
}
void ThumbnailSlots::Remove(std::string_view key) {
    for (auto& cell : cells_)
        if (cell.key == key)
            cell = {};
}

} // namespace duct::editor
