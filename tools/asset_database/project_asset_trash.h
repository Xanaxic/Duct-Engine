#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace duct::asset_database {
struct TrashRecord {
    core::AssetId sourceId;
    std::string sourcePath;
    std::map<std::string, std::string> inputHashes;
    std::string metadataHash;
};
[[nodiscard]] auto SerializeTrashRecord(const TrashRecord& record)
    -> Result<std::vector<std::byte>>;
[[nodiscard]] auto ParseTrashRecord(std::span<const std::byte> bytes)
    -> Result<TrashRecord>;
[[nodiscard]] auto LoadTrashRecord(const std::filesystem::path& projectRoot,
                                        core::AssetId sourceId) -> Result<TrashRecord>;
[[nodiscard]] auto TrashRoot(const std::filesystem::path& projectRoot, core::AssetId sourceId)
    -> std::filesystem::path;
} // namespace duct::asset_database
