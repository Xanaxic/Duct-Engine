#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace duct::asset_database {
struct ProjectAssetTrashRecord {
    core::AssetId sourceId;
    std::string sourcePath;
    std::map<std::string, std::string> inputHashes;
    std::string metadataHash;
};
[[nodiscard]] auto SerializeAssetTrashRecord(const ProjectAssetTrashRecord& record)
    -> Result<std::vector<std::byte>>;
[[nodiscard]] auto ParseAssetTrashRecord(std::span<const std::byte> bytes)
    -> Result<ProjectAssetTrashRecord>;
[[nodiscard]] auto LoadAssetTrashRecord(const std::filesystem::path& projectRoot,
                                        core::AssetId sourceId) -> Result<ProjectAssetTrashRecord>;
[[nodiscard]] auto AssetTrashRoot(const std::filesystem::path& projectRoot, core::AssetId sourceId)
    -> std::filesystem::path;
} // namespace duct::asset_database
