#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace duct::texture_codec {

// Part of artifact identity: BC7 QUICK, other formats DEFAULT; alpha threshold 0.5, no internal
// threads.
inline constexpr std::string_view kEncoderProfile =
    "directxtex.2026-05-07.cpu.bc7quick.threshold0.5.serial";
inline constexpr std::string_view kMaterialBc7Profile =
    "bc7enc.b9438627.material.modes5-6.uber1.linear.a2";

struct ImageView {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    resource::TextureFormat format = resource::TextureFormat::Unknown;
    std::span<const std::byte> pixels;
};

[[nodiscard]] auto EncodeMaterialBc7(ImageView rgba8) -> Result<std::vector<std::byte>>;

// One face/mip per call; callers retain scheduling and cancellation ownership.
[[nodiscard]] auto EncodeImage(ImageView source, resource::TextureFormat format)
    -> Result<std::vector<std::byte>>;
[[nodiscard]] auto EncodeImage(std::uint32_t width, std::uint32_t height,
                               std::span<const std::array<float, 4>> linearRgba,
                               resource::TextureFormat format) -> Result<std::vector<std::byte>>;

// Linear RGBA, including sRGB conversion. BC5's absent B is zero; no material interpretation.
[[nodiscard]] auto DecodeImage(ImageView source) -> Result<std::vector<std::array<float, 4>>>;

} // namespace duct::texture_codec
