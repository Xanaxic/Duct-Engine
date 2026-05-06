#pragma once

#include "engine/core/asset_id.h"
#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::resource {

struct ManifestEntry {
    duct::core::AssetId assetId{};
    std::string typeName{}; // "duct.resource.MeshResource"
    std::string path{};     // "model.ductmesh" (relative, forward-slash)
    std::string kind{};     // "mesh", "material", "albedo_texture"
    std::uint32_t slot = 0; // kind-specific output slot
};

struct ManifestDependency {
    duct::core::AssetId fromAssetId{};
    duct::core::AssetId toAssetId{};
    std::string usage{}; // "albedo"
};

struct AssetManifest {
    std::uint32_t manifestVersion = 1;
    duct::core::AssetId rootMeshAssetId{}; // null = no root mesh
    std::vector<ManifestEntry> assets;
    std::vector<ManifestDependency> dependencies;
};

class AssetRegistry;

/// Validate manifest structure, v0 kind/typeName pairs, paths, root mesh, and dependency shape.
/// Does not parse JSON and does not read binary resource files.
[[nodiscard]] auto ValidateAssetManifest(const AssetManifest& manifest) -> Result<void>;

/// Register all assets from a manifest into an AssetRegistry.
/// Joins manifest-relative paths with virtualRoot, then registers paths and type hashes.
/// Does NOT load resources.
/// Returns the count of newly registered assets (skips already-registered with same data).
/// Idempotent: re-registering the same manifest is safe.
[[nodiscard]] auto RegisterManifestAssets(const AssetManifest& manifest,
                                          AssetRegistry& registry,
                                          std::string_view virtualRoot) -> Result<std::size_t>;

} // namespace duct::resource
