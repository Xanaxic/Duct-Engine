#pragma once

#include "engine/core/asset_id.h"
#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace duct::resource {

enum class ManifestAssetKind : std::uint8_t {
    Unknown = 0,
    Mesh,
    Material,
    AlbedoTexture,
};

enum class ManifestDependencyUsage : std::uint8_t {
    Unknown = 0,
    Albedo,
};

[[nodiscard]] auto ParseManifestAssetKind(std::string_view kind)
    -> Result<ManifestAssetKind>;
[[nodiscard]] auto ManifestAssetKindName(ManifestAssetKind kind) noexcept -> std::string_view;
[[nodiscard]] auto ParseManifestDependencyUsage(std::string_view usage)
    -> Result<ManifestDependencyUsage>;
[[nodiscard]] auto ManifestDependencyUsageName(ManifestDependencyUsage usage) noexcept
    -> std::string_view;

struct ManifestEntry {
    duct::core::AssetId assetId{};
    std::string typeName{};
    std::string path{};
    ManifestAssetKind kind = ManifestAssetKind::Unknown;
    std::uint32_t slot = 0;
};

struct ManifestDependency {
    duct::core::AssetId fromAssetId{};
    duct::core::AssetId toAssetId{};
    ManifestDependencyUsage usage = ManifestDependencyUsage::Unknown;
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
