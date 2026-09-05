#pragma once
#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include <atomic>
#include <filesystem>
#include <span>
#include <vector>
namespace duct::editor {
[[nodiscard]] auto InspectSceneAssetReferences(std::span<const std::byte> bytes)
    -> Result<std::vector<core::AssetId>>;
[[nodiscard]] auto ValidateProjectAssetRemoval(const std::filesystem::path& projectRoot,
                                               const std::filesystem::path& contentRoot,
                                               const std::filesystem::path& sourcePath,
                                               std::span<const core::AssetId> identities,
                                               std::span<const std::byte> activeScene,
                                               const std::atomic_bool& cancelled) -> Result<void>;
} // namespace duct::editor
