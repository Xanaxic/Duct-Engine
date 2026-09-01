#pragma once

#include "engine/core/error/result.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/resource/asset_manifest.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duct::asset_database {

inline constexpr std::uint32_t kAssetDatabaseSchemaVersion = 3;
inline constexpr std::uint32_t kSourceMetaVersion = 1;
inline constexpr std::string_view kAssetDatabaseDirectoryName = ".duct";
inline constexpr std::string_view kAssetDatabaseFileName = "assets.json";

struct SourceMeta {
    duct::core::AssetId assetId{};
    std::unordered_map<std::string, duct::core::AssetId> subassets;
};

struct AssetDatabaseEntry {
    duct::core::AssetId assetId{};
    std::string sourcePath{};
    duct::resource::ManifestAssetKind kind = duct::resource::ManifestAssetKind::Unknown;
    std::uint32_t slot = 0;
    std::string subassetKey{};
    std::string typeName{};
    std::string latestOutputPath{};
    duct::core::ArtifactId artifactId{};
    duct::core::Sha256Digest sourceContentHash{};
    std::string importerProfile{};
    std::string platform{};
    std::string format{};
};

class AssetDatabase {
  public:
    AssetDatabase() = default;

    /// Resolve a project-stable AssetId from <source>.ductmeta and record this DB as a rebuildable
    /// index. latestOutputPath is mutable metadata and never participates in identity.
    [[nodiscard]] auto FindOrCreateAsset(const std::filesystem::path& sourcePath,
                                         duct::resource::ManifestAssetKind kind, std::uint32_t slot,
                                         std::string typeName,
                                         const std::filesystem::path& latestOutputPath)
        -> Result<duct::core::AssetId>;

    [[nodiscard]] auto
    RecordArtifact(duct::core::AssetId assetId, const duct::core::Sha256Digest& sourceContentHash,
                   std::string importerProfile, std::string platform, std::string format,
                   const std::filesystem::path& latestOutputPath) -> Result<duct::core::ArtifactId>;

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
[[nodiscard]] auto AssetDatabasePathForProject(const std::filesystem::path& projectRoot)
    -> std::filesystem::path;
[[nodiscard]] auto LoadOrCreateProjectAssetDatabase(const std::filesystem::path& projectRoot)
    -> Result<AssetDatabase>;
[[nodiscard]] auto ParseAssetDatabaseFromJson(std::span<const std::byte> bytes)
    -> Result<AssetDatabase>;
[[nodiscard]] auto WriteAssetDatabaseToJson(const AssetDatabase& database)
    -> Result<std::vector<std::byte>>;

[[nodiscard]] auto LoadSourceMeta(const std::filesystem::path& sourcePath) -> Result<SourceMeta>;
[[nodiscard]] auto WriteSourceMeta(const std::filesystem::path& sourcePath, const SourceMeta& meta)
    -> Result<void>;
[[nodiscard]] auto LoadOrCreateSourceMeta(const std::filesystem::path& sourcePath)
    -> Result<SourceMeta>;
[[nodiscard]] auto SourceMetaPathFor(const std::filesystem::path& sourcePath)
    -> std::filesystem::path;

} // namespace duct::asset_database
