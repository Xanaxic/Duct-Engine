#pragma once

#include "engine/core/error/result.h"
#include "tools/asset_importer/material_asset_output.h"

#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace duct::asset_importer {

struct ProjectAssetImportRequest {
    std::filesystem::path projectRoot;
    std::filesystem::path inputPath;
    std::filesystem::path outputPath;
    std::string importerProfile{kDefaultImporterProfile};
    bool useArtifactCache = false;
    /// When set, copy the captured package into this project-relative source location.
    std::filesystem::path destinationSourcePath;
    std::optional<core::AssetId> expectedSourceId;
};

struct ProjectAssetImportOutcome {
    MeshImportResult imported;
    std::filesystem::path outputPath;
    std::filesystem::path manifestPath;
    std::vector<ProducedAssetInfo> assets;
    std::vector<std::string> warnings;
    std::string cleanupDiagnostic;
};

/// Captures the source package, prepares identity and artifacts, then publishes one project
/// transaction. Does not access a live resource registry, scene, or GPU device.
[[nodiscard]] auto ImportProjectAsset(const ProjectAssetImportRequest& request,
                                      const std::atomic_bool& cancelled)
    -> Result<ProjectAssetImportOutcome>;

} // namespace duct::asset_importer
