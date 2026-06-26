#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_backend/imgui_font_registry.h"

#include <vector>

namespace duct::io {
class VFS;
} // namespace duct::io

namespace duct::imgui_backend {

[[nodiscard]] auto BuildDuctGraphiteFontAssets(io::VFS& vfs, float dpiScale)
    -> Result<std::vector<ImGuiFontAssetDesc>>;

} // namespace duct::imgui_backend
