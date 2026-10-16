#pragma once

#include "mesh_import.h"

namespace duct::asset_importer {
[[nodiscard]] auto ImportMeshGltf(const std::filesystem::path& path,
                                  const MeshImportOptions& options) -> Result<MeshImportResult>;
} // namespace duct::asset_importer
