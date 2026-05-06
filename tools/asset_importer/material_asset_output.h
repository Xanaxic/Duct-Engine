#pragma once

#include "engine/core/asset_id.h"
#include "engine/core/error/result.h"
#include "mesh_import.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace duct::asset_importer {

enum class ImportedAssetOutputKind {
    Mesh,
    AlbedoTexture,
    Material,
};

struct ImportedAssetOutput {
    ImportedAssetOutputKind kind = ImportedAssetOutputKind::Mesh;
    std::uint32_t slot = 0;
    std::filesystem::path path;
    duct::core::AssetId assetId{};
    std::vector<std::byte> bytes;
};

struct ImportedAssetOutputSet {
    std::vector<ImportedAssetOutput> outputs;
    std::vector<MeshImportWarning> warnings;
};

[[nodiscard]] auto BuildImportedAssetOutputs(const MeshImportResult& importData,
                                             const std::filesystem::path& inputPath,
                                             const std::filesystem::path& meshOutputPath)
    -> duct::Result<ImportedAssetOutputSet>;

[[nodiscard]] auto ImportedAssetOutputKindName(ImportedAssetOutputKind kind) noexcept
    -> const char*;

} // namespace duct::asset_importer
