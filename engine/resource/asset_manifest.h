#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"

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
    BaseColorTexture,
    NormalTexture,
    MetallicRoughnessTexture,
    EmissiveTexture,
    BuiltinTexture,
    EnvironmentMap,
    OcclusionTexture,
};

enum class ManifestDependencyUsage : std::uint8_t {
    Unknown = 0,
    BaseColor,
    Normal,
    MetallicRoughness,
    Emissive,
    Occlusion,
};

[[nodiscard]] auto ParseManifestAssetKind(std::string_view kind) -> Result<ManifestAssetKind>;
[[nodiscard]] auto ManifestAssetKindName(ManifestAssetKind kind) noexcept -> std::string_view;
[[nodiscard]] auto ParseManifestDependencyUsage(std::string_view usage)
    -> Result<ManifestDependencyUsage>;
[[nodiscard]] auto ManifestDependencyUsageName(ManifestDependencyUsage usage) noexcept
    -> std::string_view;
[[nodiscard]] auto ResolveManifestAssetTypeHash(ManifestAssetKind kind, std::string_view typeName)
    -> Result<std::uint64_t>;

struct ManifestEntry {
    duct::core::AssetId assetId{};
    duct::core::ArtifactId artifactId{};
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
    ManifestAssetKind kind = ManifestAssetKind::Unknown;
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
[[nodiscard]] auto ValidateAssetManifest(const AssetManifest& manifest) -> Result<void>;

/// Register all assets from a manifest into an AssetRegistry.
/// Joins manifest-relative paths with virtualRoot, then registers paths and type hashes.
/// Does NOT load resources.
/// Returns the count of newly registered assets (skips already-registered with same data).
/// Idempotent: re-registering the same manifest is safe.
[[nodiscard]] auto RegisterManifestAssets(const AssetManifest& manifest, AssetRegistry& registry,
                                          std::string_view virtualRoot) -> Result<std::size_t>;

/// Mount a validated manifest into an AssetRegistry with full result details.
/// Validates the virtual root, calls ValidateAssetManifest(), resolves type hashes,
/// performs conflict detection against the existing registry state respecting allowIdempotent,
/// and registers new entries. Returns a ManifestMountResult with per-asset and per-dependency
/// summary data.
[[nodiscard]] auto MountAssetManifest(const AssetManifest& manifest, AssetRegistry& registry,
                                      const ManifestMountDesc& desc) -> Result<ManifestMountResult>;

} // namespace duct::resource
