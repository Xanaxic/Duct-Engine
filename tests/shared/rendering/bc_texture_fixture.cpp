#include "tests/shared/rendering/bc_texture_fixture.h"
#include <cstring>
#include <string>
#ifdef _WIN32
#include <Windows.h>
#endif
#include <DirectXTex.h>
namespace duct::tests::rendering {
auto EncodeBcTextureFixture(rhi::Format format, std::uint32_t size, std::uint32_t seed)
    -> Result<BcTextureFixture> {
    DXGI_FORMAT native = DXGI_FORMAT_UNKNOWN;
    switch (format) {
    case rhi::Format::BC1_UNorm:
        native = DXGI_FORMAT_BC1_UNORM;
        break;
    case rhi::Format::BC1_SRGB:
        native = DXGI_FORMAT_BC1_UNORM_SRGB;
        break;
    case rhi::Format::BC3_UNorm:
        native = DXGI_FORMAT_BC3_UNORM;
        break;
    case rhi::Format::BC3_SRGB:
        native = DXGI_FORMAT_BC3_UNORM_SRGB;
        break;
    case rhi::Format::BC5_UNorm:
        native = DXGI_FORMAT_BC5_UNORM;
        break;
    case rhi::Format::BC7_UNorm:
        native = DXGI_FORMAT_BC7_UNORM;
        break;
    case rhi::Format::BC7_SRGB:
        native = DXGI_FORMAT_BC7_UNORM_SRGB;
        break;
    case rhi::Format::BC6H_UFloat:
        native = DXGI_FORMAT_BC6H_UF16;
        break;
    default:
        break;
    }
    std::vector<std::array<float, 4>> input(std::size_t(size) * size);
    for (std::uint32_t y = 0; y < size; ++y)
        for (std::uint32_t x = 0; x < size; ++x) {
            input[y * size + x] = {0.1F + float((x + seed) % 7) / 8,
                                   0.1F + float((y + seed * 2) % 7) / 8, 0.2F + float(seed % 5) / 8,
                                   1.0F};
            if (format == rhi::Format::BC6H_UFloat) {
                for (std::size_t channel = 0; channel < 3; ++channel)
                    input[y * size + x][channel] *= 4;
            }
        }
    const DirectX::Image source{size,
                                size,
                                DXGI_FORMAT_R32G32B32A32_FLOAT,
                                size * sizeof(input[0]),
                                input.size() * sizeof(input[0]),
                                reinterpret_cast<std::uint8_t*>(input.data())};
    BcTextureFixture result;
    DirectX::ScratchImage encoded;
    for (int run = 0; run < 2; ++run) {
        const auto hr =
            DirectX::Compress(source, native, DirectX::TEX_COMPRESS_DEFAULT, 0.5F, encoded);
        if (FAILED(hr))
            return Result<BcTextureFixture>::Err(
                Error{ErrorCode::BackendFailure, "DirectXTex CPU fixture compression failed",
                      ErrorSubsystem::Tooling, NativeErrorCode{NativeErrorDomain::HResult, hr}});
        const auto* begin = reinterpret_cast<const std::byte*>(encoded.GetPixels());
        (run == 0 ? result.encoded : result.repeated)
            .assign(begin, begin + encoded.GetPixelsSize());
    }
    DirectX::ScratchImage decoded;
    const auto hr =
        DirectX::Decompress(*encoded.GetImage(0, 0, 0), DXGI_FORMAT_R32G32B32A32_FLOAT, decoded);
    if (FAILED(hr))
        return Result<BcTextureFixture>::Err(
            Error{ErrorCode::BackendFailure, "DirectXTex CPU fixture decompression failed",
                  ErrorSubsystem::Tooling, NativeErrorCode{NativeErrorDomain::HResult, hr}});
    result.decoded.resize(input.size());
    const auto& image = *decoded.GetImage(0, 0, 0);
    for (std::uint32_t y = 0; y < size; ++y)
        std::memcpy(result.decoded.data() + y * size, image.pixels + y * image.rowPitch,
                    size * sizeof(input[0]));
    return Result<BcTextureFixture>::Ok(std::move(result));
}
} // namespace duct::tests::rendering
