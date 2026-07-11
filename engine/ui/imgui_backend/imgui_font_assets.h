#pragma once

#include "engine/core/error/result.h"

#include <filesystem>
#include <string>
#include <vector>

namespace duct::io {
class VFS;
} // namespace duct::io

namespace duct::imgui_backend {

struct UiFontAssetDesc {
    std::string family;
    std::string style;
    std::filesystem::path path;
    float sizePx = 13.0F;
};

[[nodiscard]] auto BuildDuctGraphiteFontAssets(io::VFS& vfs, float dpiScale)
    -> Result<std::vector<UiFontAssetDesc>>;

} // namespace duct::imgui_backend
