#pragma once

#include "engine/rendering/rhi/rhi_types.h"

#include <dxgiformat.h>

namespace duct::rhi::d3d12 {

[[nodiscard]] inline constexpr auto ToDxgiFormat(Format format) noexcept -> DXGI_FORMAT {
    switch (format) {
    case Format::B8G8R8A8_UNorm:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case Format::R8G8B8A8_UNorm:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case Format::B8G8R8A8_SRGB:
        return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    case Format::R8G8B8A8_SRGB:
        return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case Format::R32G32B32A32_SFloat:
        return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case Format::R32G32_SFloat:
        return DXGI_FORMAT_R32G32_FLOAT;
    case Format::R16G16B16A16_SFloat:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case Format::R16G16_SFloat:
        return DXGI_FORMAT_R16G16_FLOAT;
    case Format::R16_SFloat:
        return DXGI_FORMAT_R16_FLOAT;
    case Format::R32_SFloat:
        return DXGI_FORMAT_R32_FLOAT;
    case Format::R8_UNorm:
        return DXGI_FORMAT_R8_UNORM;
    case Format::R8_UInt:
        return DXGI_FORMAT_R8_UINT;
    case Format::R32_UInt:
        return DXGI_FORMAT_R32_UINT;
    case Format::D32_SFloat:
        return DXGI_FORMAT_D32_FLOAT;
    case Format::D16_UNorm:
        return DXGI_FORMAT_D16_UNORM;
    case Format::BC1_UNorm:
        return DXGI_FORMAT_BC1_UNORM;
    case Format::BC1_SRGB:
        return DXGI_FORMAT_BC1_UNORM_SRGB;
    case Format::BC3_UNorm:
        return DXGI_FORMAT_BC3_UNORM;
    case Format::BC3_SRGB:
        return DXGI_FORMAT_BC3_UNORM_SRGB;
    case Format::BC5_UNorm:
        return DXGI_FORMAT_BC5_UNORM;
    case Format::BC7_UNorm:
        return DXGI_FORMAT_BC7_UNORM;
    case Format::BC7_SRGB:
        return DXGI_FORMAT_BC7_UNORM_SRGB;
    case Format::BC6H_UFloat:
        return DXGI_FORMAT_BC6H_UF16;
    case Format::Undefined:
        break;
    }
    return DXGI_FORMAT_UNKNOWN;
}

} // namespace duct::rhi::d3d12
