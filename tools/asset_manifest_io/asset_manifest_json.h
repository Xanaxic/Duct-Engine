#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/asset_manifest.h"

#include <cstddef>
#include <span>
#include <vector>

namespace duct::asset_manifest_io {

/// Parse a .ductmanifest JSON byte buffer into an AssetManifest.
/// Performs JSON syntax/type validation, then calls duct::resource::ValidateAssetManifest().
[[nodiscard]] auto ParseManifestFromJson(std::span<const std::byte> jsonData)
    -> duct::Result<duct::resource::AssetManifest>;

/// Serialize an AssetManifest to compact JSON bytes.
/// Calls duct::resource::ValidateAssetManifest() before writing.
[[nodiscard]] auto WriteManifestToJson(const duct::resource::AssetManifest& manifest)
    -> duct::Result<std::vector<std::byte>>;

} // namespace duct::asset_manifest_io
