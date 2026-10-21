#include "tools/texture_codec/texture_codec.h"

#include "engine/core/error/result_macros.h"

#include <cstring>
#include <string>

// Keep platform/SAL macros after standard headers, including on DirectX-Headers Linux builds.
#ifdef _WIN32
#include <Windows.h>
#endif
#include <DirectXTex.h>

namespace duct::texture_codec {
namespace {

auto NativeFormat(resource::TextureFormat format) -> DXGI_FORMAT {
    using resource::TextureFormat;
    switch (format) {
    case TextureFormat::R8G8B8A8_UNorm:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case TextureFormat::R8G8B8A8_SRGB:
        return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case TextureFormat::R16G16B16A16_SFloat:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case TextureFormat::R16G16_SFloat:
        return DXGI_FORMAT_R16G16_FLOAT;
    case TextureFormat::BC1_UNorm:
        return DXGI_FORMAT_BC1_UNORM;
    case TextureFormat::BC1_SRGB:
        return DXGI_FORMAT_BC1_UNORM_SRGB;
    case TextureFormat::BC3_UNorm:
        return DXGI_FORMAT_BC3_UNORM;
    case TextureFormat::BC3_SRGB:
        return DXGI_FORMAT_BC3_UNORM_SRGB;
    case TextureFormat::BC5_UNorm:
        return DXGI_FORMAT_BC5_UNORM;
    case TextureFormat::BC7_UNorm:
        return DXGI_FORMAT_BC7_UNORM;
    case TextureFormat::BC7_SRGB:
        return DXGI_FORMAT_BC7_UNORM_SRGB;
    case TextureFormat::BC6H_UFloat:
        return DXGI_FORMAT_BC6H_UF16;
    default:
        return DXGI_FORMAT_UNKNOWN;
    }
}

auto NativeImage(ImageView source) -> Result<DirectX::Image> {
    const auto layout = resource::TextureFormatBlockLayout(source.format);
    if (source.width == 0 || source.height == 0 || layout.bytesPerBlock == 0 ||
        source.pixels.size() != layout.RowBytes(source.width) * layout.Rows(source.height)) {
        return Result<DirectX::Image>::Err(
            ErrorCode::InvalidData,
            "Texture codec image dimensions, format or byte count is invalid",
            ErrorSubsystem::Tooling);
    }
    return Result<DirectX::Image>::Ok(
        {source.width, source.height, NativeFormat(source.format), layout.RowBytes(source.width),
         source.pixels.size(),
         const_cast<std::uint8_t*>(reinterpret_cast<const std::uint8_t*>(source.pixels.data()))});
}

auto Compress(const DirectX::Image& source, resource::TextureFormat format)
    -> Result<std::vector<std::byte>> {
    if (!resource::TextureFormatBlockLayout(format).compressed ||
        DirectX::IsCompressed(source.format)) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData,
            "Texture encoding requires uncompressed input and a BC output format",
            ErrorSubsystem::Tooling);
    }
    DirectX::ScratchImage encoded;
    const auto flags = (format == resource::TextureFormat::BC7_UNorm ||
                        format == resource::TextureFormat::BC7_SRGB)
                           ? DirectX::TEX_COMPRESS_BC7_QUICK
                           : DirectX::TEX_COMPRESS_DEFAULT;
    const auto hr = DirectX::Compress(source, NativeFormat(format), flags, 0.5F, encoded);
    if (FAILED(hr)) {
        return Result<std::vector<std::byte>>::Err(
            Error{ErrorCode::BackendFailure, "DirectXTex CPU texture compression failed",
                  ErrorSubsystem::Tooling, NativeErrorCode{NativeErrorDomain::HResult, hr}});
    }
    const auto* begin = reinterpret_cast<const std::byte*>(encoded.GetPixels());
    return Result<std::vector<std::byte>>::Ok({begin, begin + encoded.GetPixelsSize()});
}

} // namespace

auto EncodeImage(ImageView source, resource::TextureFormat format)
    -> Result<std::vector<std::byte>> {
    DUCT_TRY_ASSIGN(auto image, NativeImage(source));
    return Compress(image, format);
}

auto EncodeImage(std::uint32_t width, std::uint32_t height,
                 std::span<const std::array<float, 4>> linearRgba, resource::TextureFormat format)
    -> Result<std::vector<std::byte>> {
    if (width == 0 || height == 0 || linearRgba.size() != std::size_t(width) * height) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData,
            "Texture codec float image dimensions or pixel count is invalid",
            ErrorSubsystem::Tooling);
    }
    const DirectX::Image image{
        width,
        height,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        std::size_t(width) * sizeof(linearRgba[0]),
        linearRgba.size_bytes(),
        const_cast<std::uint8_t*>(reinterpret_cast<const std::uint8_t*>(linearRgba.data()))};
    return Compress(image, format);
}

auto DecodeImage(ImageView source) -> Result<std::vector<std::array<float, 4>>> {
    DUCT_TRY_ASSIGN(auto image, NativeImage(source));
    if (!resource::TextureFormatBlockLayout(source.format).compressed) {
        return Result<std::vector<std::array<float, 4>>>::Err(
            ErrorCode::InvalidData, "Texture decoding requires a BC input format",
            ErrorSubsystem::Tooling);
    }
    DirectX::ScratchImage decoded;
    const auto hr = DirectX::Decompress(image, DXGI_FORMAT_R32G32B32A32_FLOAT, decoded);
    if (FAILED(hr)) {
        return Result<std::vector<std::array<float, 4>>>::Err(
            Error{ErrorCode::BackendFailure, "DirectXTex CPU texture decompression failed",
                  ErrorSubsystem::Tooling, NativeErrorCode{NativeErrorDomain::HResult, hr}});
    }
    std::vector<std::array<float, 4>> pixels(std::size_t(source.width) * source.height);
    const auto& output = *decoded.GetImage(0, 0, 0);
    for (std::uint32_t y = 0; y < source.height; ++y) {
        std::memcpy(pixels.data() + std::size_t(y) * source.width,
                    output.pixels + y * output.rowPitch, source.width * sizeof(pixels[0]));
    }
    return Result<std::vector<std::array<float, 4>>>::Ok(std::move(pixels));
}

} // namespace duct::texture_codec
