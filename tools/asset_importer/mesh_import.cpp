#include "mesh_import.h"
#include "assimp_mesh_import.h"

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
                                                       "\". Batch 8 supports only .gltf and .glb.");
    }

    // Check file exists
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::FileNotFound,
                                                   "Input file not found: " + path.string());
    }

    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        return duct::Result<MeshImportResult>::Err(
            duct::ErrorCode::InvalidPath, "Input path is not a regular file: " + path.string());
    }

    // Dispatch to backend
    auto importResult = [&]() -> duct::Result<MeshImportResult> {
        switch (options.backend) {
        case MeshImportBackend::Assimp:
            return ImportMeshAssimp(path);
        }
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::InvalidData,
                                                   "Unknown import backend");
    }();

    return importResult;
}

} // namespace duct::asset_importer
