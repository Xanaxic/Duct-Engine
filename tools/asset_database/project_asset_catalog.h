#pragma once

#include "tools/asset_database/asset_database.h"

#include <atomic>
#include <optional>

namespace duct::asset_database {

enum class AssetSourcePresence : std::uint8_t { Present, Missing, Unreadable, Trashed };
enum class AssetIdentityState : std::uint8_t { Untracked, Valid, Corrupt, Conflict };
enum class AssetArtifactState : std::uint8_t {
    Unknown,
    Unrecorded,
    Recorded,
    Missing,
    Unreadable,
    NotApplicable
};
enum class AssetInputState : std::uint8_t { Unknown, Current, Changed, Missing, Unreadable };

struct ProjectAssetRecord {
    std::string sourcePath{}; // Project-relative source locator; never a persistent identity.
    std::string subassetKey{};
    std::string objectName{}; // Material/texture object name on child rows; empty on parents.
    std::optional<core::AssetId> assetId{};
    AssetSourcePresence presence = AssetSourcePresence::Present;
    AssetIdentityState identity = AssetIdentityState::Untracked;
    bool nativeAuthoredSource = false;
    AssetArtifactState artifactState = AssetArtifactState::Unrecorded;
    AssetInputState inputState = AssetInputState::Unknown;
    std::optional<AssetDatabaseEntry> artifact{};
    std::optional<std::uintmax_t> sizeBytes{};
    std::optional<std::filesystem::file_time_type> modified{};
    std::string diagnostic{};
};

struct ProjectAssetCatalog {
    std::filesystem::path projectRoot{};
    std::filesystem::path contentRoot{};
    std::vector<std::string> folders{}; // Content-relative paths, including the root "".
    std::vector<ProjectAssetRecord> assets{};
    std::string indexDiagnostic{};
};

struct ProjectAssetQuery {
    std::filesystem::path projectRoot{};
    std::filesystem::path contentRoot{};
    std::size_t maxEntries = 100000;
};

// Reads source metadata and the existing schema without creating directories or allocating IDs.
// An incomplete traversal fails explicitly; a corrupt individual sidecar remains a catalog row.
[[nodiscard]] auto QueryProjectAssets(const ProjectAssetQuery& query,
                                      const std::atomic_bool& cancelled)
    -> Result<ProjectAssetCatalog>;

} // namespace duct::asset_database
