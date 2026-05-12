#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/resource/asset_manifest.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::asset_database {

inline constexpr std::uint32_t kAssetDatabaseSchemaVersion = 1;

struct AssetDatabaseEntry {
    duct::core::AssetId assetId{};
    std::string sourcePath{};
    duct::resource::ManifestAssetKind kind = duct::resource::ManifestAssetKind::Unknown;
    std::uint32_t slot = 0;
    std::string typeName{};
    std::string latestOutputPath{};
};

class AssetDatabase {
  public:
    AssetDatabase() = default;

    [[nodiscard]] auto FindOrCreateAsset(const std::filesystem::path& sourcePath,
                                         duct::resource::ManifestAssetKind kind, std::uint32_t slot,
                                         std::string typeName,
                                         const std::filesystem::path& latestOutputPath)
        -> Result<duct::core::AssetId>;

    [[nodiscard]] auto GetEntries() const noexcept -> const std::vector<AssetDatabaseEntry>& {
        return entries_;
    }

    void SetEntries(std::vector<AssetDatabaseEntry> entries) { entries_ = std::move(entries); }
    [[nodiscard]] auto SetProjectRoot(std::filesystem::path projectRoot) -> Result<void>;

  private:
    std::filesystem::path projectRoot_;
    std::vector<AssetDatabaseEntry> entries_;
};

[[nodiscard]] auto CreateAssetDatabase(std::filesystem::path projectRoot) -> Result<AssetDatabase>;
[[nodiscard]] auto LoadOrCreateAssetDatabase(const std::filesystem::path& path)
    -> Result<AssetDatabase>;
[[nodiscard]] auto ParseAssetDatabaseFromJson(std::span<const std::byte> bytes)
    -> Result<AssetDatabase>;
[[nodiscard]] auto WriteAssetDatabaseToJson(const AssetDatabase& database)
    -> Result<std::vector<std::byte>>;

} // namespace duct::asset_database
