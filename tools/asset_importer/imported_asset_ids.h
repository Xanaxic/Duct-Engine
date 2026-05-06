#pragma once

#include "engine/core/asset_id.h"

#include <cstdint>
#include <string_view>

namespace duct::asset_importer {

[[nodiscard]] auto MakeImportedAssetId(std::string_view meshOutputPath, std::string_view kind,
                                       std::uint32_t slot) noexcept -> duct::core::AssetId;

} // namespace duct::asset_importer
