#include "mesh_import.h"
#include "assimp_mesh_import.h"
#include "gltf_preflight.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace duct::asset_importer {

namespace {

auto GetLowercaseExtension(const std::filesystem::path& path) -> std::string {
    auto ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

auto IsSupportedSourceExtension(const std::string& ext) -> bool {
    return ext == ".gltf" || ext == ".glb";
}

} // namespace

auto ImportMesh(const std::filesystem::path& path, const MeshImportOptions& options)
    -> duct::Result<MeshImportResult> {

    // Validate extension
    auto ext = GetLowercaseExtension(path);
    if (!IsSupportedSourceExtension(ext)) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::InvalidPath,
                                                   "Unsupported source extension: \"" + ext +
                                                       "\". Supported extensions: .gltf, .glb.",
                                                   duct::ErrorSubsystem::Tooling);
    }

    // Check file exists
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::FileNotFound,
                                                   "Input file not found: " + path.string(),
                                                   duct::ErrorSubsystem::Tooling);
    }

    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        return duct::Result<MeshImportResult>::Err(
            duct::ErrorCode::InvalidPath, "Input path is not a regular file: " + path.string(),
            duct::ErrorSubsystem::Tooling);
    }

    // Validate caps
    if (options.maxVertices == 0 || options.maxIndices == 0 || options.maxWarnings == 0) {
        return duct::Result<MeshImportResult>::Err(
            duct::ErrorCode::InvalidData,
            "Import cap values must be non-zero (maxVertices=" +
                std::to_string(options.maxVertices) +
                ", maxIndices=" + std::to_string(options.maxIndices) +
                ", maxWarnings=" + std::to_string(options.maxWarnings) + ")",
            duct::ErrorSubsystem::Tooling);
    }

    // Run glTF preflight for Draco detection
    GltfPreflightReport preflightReport;
    if (ext == ".gltf" || ext == ".glb") {
        auto preflightResult = RunGltfPreflight(path);
        if (preflightResult.IsErr()) {
            // Malformed container
            return duct::Result<MeshImportResult>::Err(std::move(preflightResult).TakeError());
        }
        preflightReport = std::move(preflightResult).Unwrap();
        switch (preflightReport.dracoUsage) {
        case GltfDracoUsage::Required:
        case GltfDracoUsage::Primitive:
            return duct::Result<MeshImportResult>::Err(duct::ErrorCode::InvalidData,
                                                       preflightReport.message,
                                                       duct::ErrorSubsystem::Tooling);
        case GltfDracoUsage::UsedOnly:
            // Falls through to import with a warning added later.
            break;
        case GltfDracoUsage::None:
            break;
        }
    }

    // Dispatch to backend
    auto rawResult = [&]() -> duct::Result<MeshImportResult> {
        switch (options.backend) {
        case MeshImportBackend::Assimp:
            return ImportMeshAssimp(path, options);
        }
        return duct::Result<MeshImportResult>::Err(
            duct::ErrorCode::InvalidData, "Unknown import backend", duct::ErrorSubsystem::Tooling);
    }();

    if (rawResult.IsErr()) {
        return rawResult;
    }

    auto importResult = std::move(rawResult).Unwrap();

    // Source identifiers from the glTF asset metadata (best-effort).
    importResult.sourceGenerator = preflightReport.assetGenerator;
    importResult.sourceVersion = preflightReport.assetVersion;

    // Add UsedOnly Draco warning after successful import
    if ((ext == ".gltf" || ext == ".glb") &&
        preflightReport.dracoUsage == GltfDracoUsage::UsedOnly) {
        if (importResult.warnings.size() < options.maxWarnings) {
            if (importResult.warnings.size() == options.maxWarnings - 1) {
                importResult.warnings.push_back(
                    {MeshImportWarningSeverity::Warn, "additional import warnings suppressed"});
            } else {
                importResult.warnings.push_back(
                    {MeshImportWarningSeverity::Warn, preflightReport.message});
            }
            importResult.warningCount = static_cast<std::uint32_t>(importResult.warnings.size());
        }
    }

    return duct::Result<MeshImportResult>::Ok(std::move(importResult));
}

} // namespace duct::asset_importer
