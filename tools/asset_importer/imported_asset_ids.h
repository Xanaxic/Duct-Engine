#pragma once

#include "engine/core/asset_id.h"

#include <cstdint>
#include <string_view>

namespace duct::asset_importer {

/// Deterministic imported AssetId from output path, resource kind, and slot index.
/// Uses FNV-1a 64-bit with path text + kind + slot to produce hi/lo.
/// Guarantees non-null (if computed pair is {0,0}, forces lo = 1).
[[nodiscard]] auto MakeImportedAssetId(std::string_view meshOutputPath, std::string_view kind,
                                       std::uint32_t slot) noexcept -> duct::core::AssetId;

} // namespace duct::asset_importer
