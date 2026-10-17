#pragma once

// Assimp backend — this header must remain Assimp-free.
// Assimp headers are included only in assimp_mesh_import.cpp.

#include "mesh_import.h"

#include <filesystem>

namespace duct::asset_importer {

// Direct tooling API for non-glTF sources; OBJ is covered by repository regression tests.
// glTF/GLB must use ImportMesh. Editor/project import does not route to this API.
[[nodiscard]] auto ImportMeshAssimp(const std::filesystem::path& path,
                                    const MeshImportOptions& options)
    -> duct::Result<MeshImportResult>;

} // namespace duct::asset_importer
