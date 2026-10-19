#pragma once

#include "tools/asset_importer/material_asset_output.h"

#include <algorithm>
#include <span>
#include <vector>

namespace duct::tests::rendering {

// materialSlotCount describes slots addressed by mesh submeshes, not every material Assimp
// reports. Sidecars can include unused source materials; they must not grow the mesh slot table.
[[nodiscard]] inline auto
SelectMeshMaterials(std::uint32_t materialSlotCount,
                    std::span<const asset_importer::ProducedAssetInfo> assets)
    -> Result<std::vector<core::AssetId>> {
    std::vector<core::AssetId> materials;
    materials.reserve(materialSlotCount);
    for (std::uint32_t slot = 0; slot < materialSlotCount; ++slot) {
        const auto found = std::find_if(assets.begin(), assets.end(), [slot](const auto& asset) {
            return asset.kind == duct::resource::asset_kind_ids::kMaterial && asset.slot == slot;
        });
        if (found == assets.end()) {
            return Result<std::vector<core::AssetId>>::Err(
                ErrorCode::InvalidData, "Mesh references a material slot without a produced asset",
                ErrorSubsystem::Tooling);
        }
        materials.push_back(found->assetId);
    }
    return Result<std::vector<core::AssetId>>::Ok(std::move(materials));
}

} // namespace duct::tests::rendering
