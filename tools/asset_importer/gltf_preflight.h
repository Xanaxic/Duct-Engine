#pragma once

#include "engine/core/error/result.h"

#include <filesystem>
#include <string>

namespace duct::asset_importer {

enum class GltfDracoUsage {
    None,
    UsedOnly,
    Required,
    Primitive,
};

struct GltfPreflightReport {
    GltfDracoUsage dracoUsage = GltfDracoUsage::None;
    bool malformedContainer = false;
    std::string message;
    std::string assetVersion;
    std::string assetGenerator;
};

[[nodiscard]] auto RunGltfPreflight(const std::filesystem::path& path)
    -> duct::Result<GltfPreflightReport>;

namespace detail {
// Container-only read; GLB binary and external files are not read here.
[[nodiscard]] auto ReadGltfJson(const std::filesystem::path& path) -> Result<std::string>;
} // namespace detail

} // namespace duct::asset_importer
