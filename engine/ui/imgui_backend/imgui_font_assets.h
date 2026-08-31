#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace duct::io {
class VFS;
} // namespace duct::io

namespace duct::imgui_backend {

enum class UiFontGlyphCoverage : std::uint8_t {
    DefaultLatin,
    SimplifiedChineseCommon,
};

struct UiFontAssetDesc {
    std::string family;
    std::string style;
    std::filesystem::path path;
    float sizePx = 13.0F;
    float rasterizerDensity = 1.0F;
    UiFontGlyphCoverage glyphCoverage = UiFontGlyphCoverage::DefaultLatin;
};

[[nodiscard]] auto BuildDuctGraphiteFontAssets(io::VFS& vfs, float userScale,
                                               float framebufferScale)
    -> Result<std::vector<UiFontAssetDesc>>;

} // namespace duct::imgui_backend
