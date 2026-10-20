#pragma once

#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/resource/asset_kind_registry.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::resource {

enum class ManifestDependencyUsage : std::uint8_t {
    Unknown = 0,
    BaseColor,
    Normal,
    MetallicRoughness,
    Emissive,
    Occlusion,
};

[[nodiscard]] auto ParseManifestDependencyUsage(std::string_view usage)
    -> Result<ManifestDependencyUsage>;
[[nodiscard]] auto ManifestDependencyUsageName(ManifestDependencyUsage usage) noexcept
    -> std::string_view;

struct ManifestEntry {
    duct::core::AssetId assetId{};
    duct::core::ArtifactId artifactId{};
    std::string typeName{};
    std::string path{};
    AssetKindId kind{};
    std::uint32_t slot = 0;
};

struct ManifestDependency {
    duct::core::AssetId fromAssetId{};
    duct::core::AssetId toAssetId{};
    ManifestDependencyUsage usage = ManifestDependencyUsage::Unknown;
};

struct AssetManifest {
    std::uint32_t manifestVersion = 3;
    duct::core::AssetId rootMeshAssetId{}; // null = no root mesh
    std::vector<ManifestEntry> assets;
    std::vector<ManifestDependency> dependencies;
};

enum class ManifestMountAction : std::uint8_t {
    Registered,
    AlreadyPresent,
    Rebound,
};

struct ManifestMountDesc {
    std::string virtualRoot{};
    bool allowIdempotent = true;
    bool rebindChangedPaths = false;
};

struct ManifestMountedAsset {
    duct::core::AssetId assetId{};
    AssetKindId kind{};
    std::uint32_t slot = 0;
    std::uint64_t typeHash = 0;
    std::string vfsPath{};
    ManifestMountAction action = ManifestMountAction::AlreadyPresent;
};

struct ManifestMountedDependency {
    duct::core::AssetId fromAssetId{};
    duct::core::AssetId toAssetId{};
    ManifestDependencyUsage usage = ManifestDependencyUsage::Unknown;
};

struct ManifestMountResult {
    std::size_t registeredCount = 0;
    std::size_t alreadyPresentCount = 0;
    std::size_t reboundCount = 0;
    duct::core::AssetId rootMeshAssetId{};
    std::vector<ManifestMountedAsset> assets;
    std::vector<ManifestMountedDependency> dependencies;
};

class AssetRegistry;

/// Validate manifest v3 structure, artifact IDs, kind/typeName pairs, paths, root mesh, and
/// dependency shape.
/// Does not parse JSON and does not read binary resource files.
[[nodiscard]] auto ValidateAssetManifest(const AssetManifest& manifest,
                                         const AssetKindRegistry& kinds = DefaultAssetKinds())
    -> Result<void>;

/// Register all assets from a manifest into an AssetRegistry.
/// Joins manifest-relative paths with virtualRoot, then registers paths and type hashes.
/// Does NOT load resources.
/// Returns the count of newly registered assets (skips already-registered with same data).
/// Idempotent: re-registering the same manifest is safe.
[[nodiscard]] auto RegisterManifestAssets(const AssetManifest& manifest, AssetRegistry& registry,
                                          std::string_view virtualRoot,
                                          const AssetKindRegistry& kinds = DefaultAssetKinds())
    -> Result<std::size_t>;

/// Mount a validated manifest into an AssetRegistry with full result details.
/// Validates the virtual root, calls ValidateAssetManifest(), resolves type hashes,
/// performs conflict detection against the existing registry state respecting allowIdempotent,
/// and registers new entries. Returns a ManifestMountResult with per-asset and per-dependency
/// summary data.
[[nodiscard]] auto MountAssetManifest(const AssetManifest& manifest, AssetRegistry& registry,
                                      const ManifestMountDesc& desc,
                                      const AssetKindRegistry& kinds = DefaultAssetKinds())
    -> Result<ManifestMountResult>;

/// Adopt independent source manifests after preflighting the whole set. Kind/slot identities
/// remain local to each source; AssetIds and output paths must be distinct across the set.
/// rootMeshAssetId is populated only for a single-manifest request.
[[nodiscard]] auto MountAssetManifests(std::span<const AssetManifest> manifests,
                                       AssetRegistry& registry, const ManifestMountDesc& desc,
                                       const AssetKindRegistry& kinds = DefaultAssetKinds())
    -> Result<ManifestMountResult>;

} // namespace duct::resource
