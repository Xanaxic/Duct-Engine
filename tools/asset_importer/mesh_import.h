#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <cstdint>
#include <filesystem>

namespace duct::asset_importer {

enum class MeshImportBackend {
    Assimp,
};

struct MeshImportOptions {
    MeshImportBackend backend = MeshImportBackend::Assimp;
};

struct MeshImportResult {
    duct::resource::MeshResource mesh;
    std::uint32_t sourceMeshCount = 0;
    std::uint32_t subMeshCount = 0;
    std::uint32_t materialSlotCount = 0;
    std::uint32_t warningCount = 0;
};

[[nodiscard]] auto ImportMesh(const std::filesystem::path& path,
                              const MeshImportOptions& options = {})
    -> duct::Result<MeshImportResult>;

} // namespace duct::asset_importer
