#pragma once

#include "engine/core/error/result.h"
#include "tools/asset_importer/material_asset_output.h"

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace duct::asset_importer {

struct ProjectAssetImportRequest {
    std::filesystem::path projectRoot{};
    std::filesystem::path inputPath{};
    std::filesystem::path outputPath{};
    std::string importerProfile{kDefaultImporterProfile};
    bool useArtifactCache = false;
    /// When set, copy the captured package into this project-relative source location.
    std::filesystem::path destinationSourcePath{};
    std::optional<core::AssetId> expectedSourceId{};
    bool generateLightmapUvs = true;

    ProjectAssetImportRequest() = default;
    ProjectAssetImportRequest(std::filesystem::path projectRoot, std::filesystem::path inputPath,
                              std::filesystem::path outputPath,
                              std::string importerProfile = std::string(kDefaultImporterProfile),
                              bool useArtifactCache = false,
                              std::filesystem::path destinationSourcePath = {},
                              std::optional<core::AssetId> expectedSourceId = {},
                              bool generateLightmapUvs = true)
        : projectRoot(std::move(projectRoot)), inputPath(std::move(inputPath)),
          outputPath(std::move(outputPath)), importerProfile(std::move(importerProfile)),
          useArtifactCache(useArtifactCache),
          destinationSourcePath(std::move(destinationSourcePath)),
          expectedSourceId(std::move(expectedSourceId)), generateLightmapUvs(generateLightmapUvs) {}
};

struct ProjectAssetImportTimings {
    double sourceCaptureSeconds = 0;
    double sourceValidationSeconds = 0;
    double geometrySeconds = 0;
    TexturePipelineTimings textures;
    double writeSeconds = 0;
    double totalSeconds = 0;
};

struct ProjectAssetImportOutcome {
    MeshImportResult imported;
    std::filesystem::path outputPath;
    std::filesystem::path manifestPath;
    std::vector<ProducedAssetInfo> assets;
    std::vector<std::string> warnings;
    std::string cleanupDiagnostic;
    ProjectAssetImportTimings timings;
};

/// Captures the source package, prepares identity and artifacts, then publishes one project
/// transaction. Does not access a live resource registry, scene, or GPU device.
[[nodiscard]] auto ImportProjectAsset(const ProjectAssetImportRequest& request,
                                      const std::atomic_bool& cancelled,
                                      jobs::JobSystem* jobs = nullptr)
    -> Result<ProjectAssetImportOutcome>;

/// Imports one HDRI as a project-owned EnvironmentResource using the same write admission.
[[nodiscard]] auto ImportProjectEnvironment(const ProjectAssetImportRequest& request,
                                            const std::atomic_bool& cancelled,
                                            jobs::JobSystem& jobs) -> Result<std::string>;

/// Optional live bindings. Last-good index locators are always protected, even when this is empty.
struct PurgeProjectCacheRequest {
    std::vector<core::ArtifactId> inUseArtifactIds{};
    std::vector<std::filesystem::path> inUsePaths{};
};

struct PurgeProjectCacheOutcome {
    std::size_t removedDirectoryCount = 0;
};

/// Removes unreferenced directories under rebuildable artifact and thumbnail cache regions.
/// Keeps last-good index locators, recovery-journal paths, Trash, transactions, sources, and
/// `.ductmeta`. Does not rewrite or delete `assets.json`.
[[nodiscard]] auto PurgeRebuildableProjectCache(const std::filesystem::path& projectRoot,
                                                const PurgeProjectCacheRequest& request = {})
    -> Result<PurgeProjectCacheOutcome>;

} // namespace duct::asset_importer
