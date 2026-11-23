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
// Uses the Asset Browser's existing suffix and host-case collision rules.
[[nodiscard]] auto NextContentName(std::string_view preferred,
                                   std::span<const std::string_view> siblingLabels)
    -> Result<std::string>;

[[nodiscard]] auto ValidateContentName(std::string_view name) -> Result<void>;

/// True when two UTF-8 content names collide under the host filesystem's case rules.
[[nodiscard]] auto ContentNamesCollide(std::string_view left, std::string_view right) -> bool;

/// True when one UTF-8 path component (text before the first '.') names a Windows reserved device.
/// Lexical and host-independent, so content stays portable when a project is edited on POSIX.
[[nodiscard]] auto IsReservedWindowsDeviceName(std::string_view component) -> bool;

/// Compare two native path texts under the host filesystem's case rules: Windows compares generic
/// path text ordinally and case-insensitively; other platforms compare path elements byte-wise.
/// Negative, zero, or positive; the filesystem is not consulted.
[[nodiscard]] auto ComparePathTextHostCase(const std::filesystem::path& left,
                                           const std::filesystem::path& right) -> int;

inline constexpr std::string_view kIrradianceBakeProfile = "duct.irradiance_raster_octahedral:1";
inline constexpr std::string_view kReflectionBakeProfile =
    "duct.reflection-bake.v2.gpu-bc6h-quality";
inline constexpr std::string_view kSurfaceLightmapBakeProfile = "duct.surface_lightmap_bake";

inline constexpr std::uint32_t kAssetDatabaseSchemaVersion = 3;
inline constexpr std::uint32_t kSourceMetaVersion = 3;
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
    std::vector<std::string> attachedFiles{}; // Source-parent-relative owned package inputs.
};

struct AssetDatabaseEntry {
    duct::core::AssetId assetId{};
    std::string sourcePath{};
    duct::resource::AssetKindId kind{};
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
class IdentityIndex {
  public:
    [[nodiscard]] static auto Build(const std::filesystem::path& projectRoot)
        -> Result<IdentityIndex>;
    [[nodiscard]] auto Validate(const std::filesystem::path& sourcePath,
                                core::AssetId assetId) const -> Result<void>;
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

struct IdentityClaim {
    std::filesystem::path sourcePath{};
    core::AssetId assetId{};
};

class AssetDatabase {
  public:
    AssetDatabase() = default;

    /// Prepare identity and index changes in memory. A project write session publishes the
    /// metadata together with the artifact set. Output paths never participate in AssetId.
    [[nodiscard]] auto PrepareAsset(const std::filesystem::path& sourcePath,
                                    const duct::resource::AssetKindId& kind, std::uint32_t slot,
                                    std::string typeName,
                                    const std::filesystem::path& latestOutputPath,
                                    const SourceMeta* sourceMetadata = nullptr)
        -> Result<duct::core::AssetId>;

    /// Authored derived source root: identity is supplied by its author (or existing sidecar). No
    /// importer slot and no ID allocation. The product publishes its recipe, metadata and artifact
    /// once.
    [[nodiscard]] auto PrepareDerivedAsset(const std::filesystem::path& sourcePath,
                                           const resource::AssetKindId& kind, std::string typeName,
                                           const std::filesystem::path& latestOutputPath,
                                           const SourceMeta& sourceMetadata)
        -> Result<core::AssetId>;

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
                                          SourceImportRecord record,
                                          std::vector<std::string> attachedFiles = {})
        -> Result<void>;

    void SetEntries(std::vector<AssetDatabaseEntry> entries) { entries_ = std::move(entries); }
    [[nodiscard]] auto SetProjectRoot(std::filesystem::path projectRoot) -> Result<void>;

  private:
    [[nodiscard]] auto PrepareIdentity(const std::filesystem::path& sourcePath,
                                       const resource::AssetKindId& kind, std::uint32_t slot,
                                       std::string typeName,
                                       const std::filesystem::path& latestOutputPath,
                                       const SourceMeta* sourceMetadata, std::string subassetKey)
        -> Result<core::AssetId>;
    std::filesystem::path projectRoot_;
    std::vector<AssetDatabaseEntry> entries_;
    std::vector<PreparedSourceMetadata> sourceMetadataUpdates_;
    std::optional<IdentityIndex> identityIndex_;
};

[[nodiscard]] auto CreateDatabase(std::filesystem::path projectRoot) -> Result<AssetDatabase>;
[[nodiscard]] auto PathForProject(const std::filesystem::path& projectRoot)
    -> std::filesystem::path;
[[nodiscard]] auto LoadOrCreateDatabase(const std::filesystem::path& projectRoot)
    -> Result<AssetDatabase>;
[[nodiscard]] auto ParseDatabaseFromJson(std::span<const std::byte> bytes) -> Result<AssetDatabase>;
[[nodiscard]] auto WriteDatabaseToJson(const AssetDatabase& database)
    -> Result<std::vector<std::byte>>;

/// Builds one identity index and validates every claim against it.
[[nodiscard]] auto ValidateIdentities(const std::filesystem::path& projectRoot,
                                      std::span<const IdentityClaim> claims) -> Result<void>;
/// Builds a project identity index and validates one source or subasset identity.
[[nodiscard]] auto ValidateIdentity(const std::filesystem::path& projectRoot,
                                    const std::filesystem::path& sourcePath, core::AssetId assetId)
    -> Result<void>;
[[nodiscard]] auto ParseSourceMeta(std::span<const std::byte> bytes) -> Result<SourceMeta>;
[[nodiscard]] auto LoadSourceMeta(const std::filesystem::path& sourcePath) -> Result<SourceMeta>;
[[nodiscard]] auto SerializeSourceMeta(const SourceMeta& meta) -> Result<std::vector<std::byte>>;
[[nodiscard]] auto WriteSourceMeta(const std::filesystem::path& sourcePath, const SourceMeta& meta)
    -> Result<void>;
[[nodiscard]] auto SourceMetaPathFor(const std::filesystem::path& sourcePath)
    -> std::filesystem::path;

} // namespace duct::asset_database
