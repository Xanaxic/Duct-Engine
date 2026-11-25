#pragma once

#include "mesh_import.h"

namespace duct::asset_importer {

namespace detail {
[[nodiscard]] constexpr auto CanRefineLightmapAtlas(std::uint32_t edge, std::uint32_t chartCount)
    -> bool {
    return edge <= 8192 && chartCount <= 250'000;
}
} // namespace detail
[[nodiscard]] auto ImportMeshGltf(const std::filesystem::path& path,
                                  const MeshImportOptions& options) -> Result<MeshImportResult>;
} // namespace duct::asset_importer
