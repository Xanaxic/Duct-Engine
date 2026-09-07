#pragma once

#include "engine/core/error/result.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/resource/asset_manifest.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duct::asset_database {

/// Content names are portable UTF-8 components; filesystem collision checks are separate.
[[nodiscard]] auto ValidateContentName(std::string_view name) -> Result<void>;

/// True when two UTF-8 content names collide under the host filesystem's case rules.
[[nodiscard]] auto ContentNamesCollide(std::string_view left, std::string_view right) -> bool;

inline constexpr std::uint32_t kAssetDatabaseSchemaVersion = 3;
inline constexpr std::uint32_t kSourceMetaVersion = 2;
inline constexpr std::string_view kAssetDatabaseDirectoryName = ".duct";
inline constexpr std::string_view kAssetDatabaseFileName = "assets.json";

struct SourceImportRecord {
    std::string importerProfile;
    std::map<std::string, std::string> inputFingerprints;
    std::vector<std::string> materialSlots;
    bool operator==(const SourceImportRecord&) const = default;
};

struct SourceMeta {
    duct::core::AssetId assetId{};
    std::unordered_map<std::string, duct::core::AssetId> subassets{};
    std::optional<SourceImportRecord> imported{};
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

struct PreparedSourceMetadata {
    std::filesystem::path sourcePath;
    SourceMeta metadata;
};

/// One project-wide sidecar identity map. Build scans once; Validate is a lookup.
class ProjectAssetIdentityIndex {
  public:
    [[nodiscard]] static auto Build(const std::filesystem::path& projectRoot)
        -> Result<ProjectAssetIdentityIndex>;
    [[nodiscard]] auto Validate(const std::filesystem::path& sourcePath, core::AssetId assetId) const
        -> Result<void>;
    [[nodiscard]] auto VisitedEntryCount() const noexcept -> std::size_t {
        return visitedEntryCount_;
    }

  private:
    struct Owner {
        std::filesystem::path sidecar{};
        std::filesystem::path duplicate{};
    };
    std::unordered_map<core::AssetId, Owner, core::AssetIdHash> owners_{};
    std::size_t visitedEntryCount_ = 0;
};

struct ProjectAssetIdentityClaim {
    std::filesystem::path sourcePath{};
    core::AssetId assetId{};
};

class AssetDatabase {
  public:
    AssetDatabase() = default;

    /// Prepare identity and index changes in memory. A project write session publishes the
    /// metadata together with the artifact set. Output paths never participate in AssetId.
    [[nodiscard]] auto PrepareAsset(const std::filesystem::path& sourcePath,
                                    duct::resource::ManifestAssetKind kind, std::uint32_t slot,
                                    std::string typeName,
                                    const std::filesystem::path& latestOutputPath,
                                    const SourceMeta* sourceMetadata = nullptr)
        -> Result<duct::core::AssetId>;

    [[nodiscard]] auto
    RecordArtifact(duct::core::AssetId assetId, const duct::core::Sha256Digest& sourceContentHash,
                   std::string importerProfile, std::string platform, std::string format,
                   const std::filesystem::path& latestOutputPath) -> Result<duct::core::ArtifactId>;

    [[nodiscard]] auto GetEntries() const noexcept -> const std::vector<AssetDatabaseEntry>& {
        return entries_;
    }

    [[nodiscard]] auto SourceMetadataUpdates() const noexcept
        -> const std::vector<PreparedSourceMetadata>& {
        return sourceMetadataUpdates_;
    }
    void ClearSourceMetadataUpdates() { sourceMetadataUpdates_.clear(); }
    [[nodiscard]] auto RecordSourceImport(const std::filesystem::path& sourcePath,
                                          SourceImportRecord record) -> Result<void>;

    void SetEntries(std::vector<AssetDatabaseEntry> entries) { entries_ = std::move(entries); }
    [[nodiscard]] auto SetProjectRoot(std::filesystem::path projectRoot) -> Result<void>;

  private:
    std::filesystem::path projectRoot_;
    std::vector<AssetDatabaseEntry> entries_;
    std::vector<PreparedSourceMetadata> sourceMetadataUpdates_;
    std::optional<ProjectAssetIdentityIndex> identityIndex_;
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

/// Builds one identity index and validates every claim against it.
[[nodiscard]] auto ValidateProjectAssetIdentities(const std::filesystem::path& projectRoot,
                                                  std::span<const ProjectAssetIdentityClaim> claims)
    -> Result<void>;
/// Builds a project identity index and validates one source or subasset identity.
[[nodiscard]] auto ValidateProjectAssetIdentity(const std::filesystem::path& projectRoot,
                                                const std::filesystem::path& sourcePath,
                                                core::AssetId assetId) -> Result<void>;
[[nodiscard]] auto ParseSourceMeta(std::span<const std::byte> bytes) -> Result<SourceMeta>;
[[nodiscard]] auto LoadSourceMeta(const std::filesystem::path& sourcePath) -> Result<SourceMeta>;
[[nodiscard]] auto SerializeSourceMeta(const SourceMeta& meta) -> Result<std::vector<std::byte>>;
[[nodiscard]] auto WriteSourceMeta(const std::filesystem::path& sourcePath, const SourceMeta& meta)
    -> Result<void>;
[[nodiscard]] auto SourceMetaPathFor(const std::filesystem::path& sourcePath)
    -> std::filesystem::path;

} // namespace duct::asset_database
