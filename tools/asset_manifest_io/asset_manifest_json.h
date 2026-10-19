#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/asset_manifest.h"

#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace duct::io {
class VFS;
} // namespace duct::io

namespace duct::resource {
class AssetRegistry;
} // namespace duct::resource

namespace duct::asset_manifest_io {

/// Parse a .ductmanifest v3 JSON byte buffer into an AssetManifest.
/// Performs JSON syntax/type validation, then calls duct::resource::ValidateAssetManifest().
[[nodiscard]] auto
ParseManifestFromJson(std::span<const std::byte> jsonData,
                      const resource::AssetKindRegistry& kinds = resource::DefaultAssetKinds())
    -> duct::Result<duct::resource::AssetManifest>;

/// Serialize an AssetManifest v3 to compact JSON bytes.
/// Calls duct::resource::ValidateAssetManifest() before writing.
[[nodiscard]] auto
WriteManifestToJson(const duct::resource::AssetManifest& manifest,
                    const resource::AssetKindRegistry& kinds = resource::DefaultAssetKinds())
    -> duct::Result<std::vector<std::byte>>;

/// Load a .ductmanifest JSON file from the VFS, parse it, and mount it into an AssetRegistry.
/// Derives virtualRoot from the manifest path unless overrideDesc provides one.
/// Returns a ManifestMountResult with registration details on success.
[[nodiscard]] auto
LoadAndMountManifest(duct::io::VFS& vfs, duct::resource::AssetRegistry& registry,
                     std::string_view manifestVfsPath,
                     const duct::resource::ManifestMountDesc* overrideDesc = nullptr,
                     const resource::AssetKindRegistry& kinds = resource::DefaultAssetKinds())
    -> duct::Result<duct::resource::ManifestMountResult>;

} // namespace duct::asset_manifest_io
