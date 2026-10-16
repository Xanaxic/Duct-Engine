#pragma once

#include "engine/core/error/result.h"

#include <filesystem>
#include <string>
#include <vector>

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
    std::vector<std::string> materialWarnings;
};

[[nodiscard]] auto RunGltfPreflight(const std::filesystem::path& path)
    -> duct::Result<GltfPreflightReport>;

} // namespace duct::asset_importer
