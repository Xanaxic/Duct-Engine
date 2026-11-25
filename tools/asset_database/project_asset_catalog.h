#pragma once

#include "tools/asset_database/asset_database.h"

#include <atomic>
#include <cstdint>
#include <optional>
#include <span>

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
// Query-only. Current requires verified sidecar fingerprints and, when a build is recorded,
// a source package digest that still matches the recorded sourceContentHash/artifactId.
enum class AssetInputState : std::uint8_t { Unknown, Current, Changed, Missing, Unreadable };

inline constexpr std::uintmax_t kAssetQueryMaxFingerprintBytes = 1024ULL * 1024 * 1024;

struct CatalogRecord {
    std::string sourcePath{}; // Current or historical locator; never a persistent identity.
    std::string subassetKey{};
    std::string objectName{}; // Material/texture object name on child rows; empty on parents.
    std::optional<core::AssetId> assetId{};       // Catalogue key for identified assets.
    std::optional<core::AssetId> sourceAssetId{}; // Owning source identity for subassets.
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

struct Catalog {
    std::filesystem::path projectRoot{};
    std::filesystem::path contentRoot{};
    std::vector<std::string> folders{}; // Content-relative paths, including the root "".
    std::vector<CatalogRecord> assets{};
    std::string indexDiagnostic{};
};

struct CatalogQuery {
    std::filesystem::path projectRoot{};
    std::filesystem::path contentRoot{};
    std::size_t maxEntries = 100000;
    std::uintmax_t maxFingerprintBytes = kAssetQueryMaxFingerprintBytes;
};

// Reads source metadata and the existing schema without creating directories or allocating IDs.
// Identified rows keep their sidecar AssetIds; the same locator may hold multiple identities.
// An incomplete traversal fails explicitly; a corrupt individual sidecar remains a catalog row.
// Import input fingerprint verification is staged to maxFingerprintBytes; remaining inputs stay
// Unknown with a diagnostic instead of failing the catalog.
[[nodiscard]] auto QueryAssets(const CatalogQuery& query, const std::atomic_bool& cancelled)
    -> Result<Catalog>;

// Validate the selected mesh and its manifest rows against their live source and publication.
// The caller holds a ReadSession across this check and payload loading. Rows must be identified,
// recorded members of the supplied snapshot and source group.
[[nodiscard]] auto ValidatePlacementAssetGroup(const Catalog& catalog, const CatalogRecord& source,
                                               std::span<const CatalogRecord* const> records)
    -> Result<void>;

} // namespace duct::asset_database
