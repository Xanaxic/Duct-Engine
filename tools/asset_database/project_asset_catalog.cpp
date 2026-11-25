#include "project_asset_catalog.h"
#include "project_asset_trash.h"
#include "project_asset_write_session.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/io/path_codec.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

namespace duct::asset_database {
namespace {

[[nodiscard]] auto MaterialNameFromFingerprint(std::string_view fingerprint) -> std::string {
    const auto first = fingerprint.find(':');
    if (first == std::string_view::npos) {
        return {};
    }
    const auto second = fingerprint.find(':', first + 1);
    if (second == std::string_view::npos || second <= first + 1) {
        return {};
    }
    std::size_t nameLen = 0;
    const auto lengthText = fingerprint.substr(first + 1, second - first - 1);
    const auto* const begin = lengthText.data();
    const auto* const end = begin + lengthText.size();
    const auto parsed = std::from_chars(begin, end, nameLen);
    if (parsed.ec != std::errc{} || parsed.ptr != end ||
        second + 1 + nameLen > fingerprint.size()) {
        return {};
    }
    return std::string(fingerprint.substr(second + 1, nameLen));
}

// Reconstructs CaptureSourcePackage's digest: empty locator for the root file, then remaining
// sidecar locators in map order. Query-only; does not recast recorded ArtifactId fields.
[[nodiscard]] auto
CurrentSourcePackageDigest(std::string_view sourceFileName,
                           const std::map<std::string, std::string>& fingerprints)
    -> std::optional<core::Sha256Digest> {
    const auto root = fingerprints.find(std::string(sourceFileName));
    if (root == fingerprints.end()) {
        return std::nullopt;
    }
    std::string fingerprint = "duct.gltf-source-package.v1\n";
    fingerprint += "0::" + root->second + "\n";
    for (const auto& [locator, hash] : fingerprints) {
        if (locator == sourceFileName) {
            continue;
        }
        fingerprint += std::to_string(locator.size()) + ":" + locator + ":" + hash + "\n";
    }
    return core::Sha256(std::as_bytes(std::span(fingerprint.data(), fingerprint.size())));
}

[[nodiscard]] auto ChildObjectName(std::string_view subassetKey,
                                   const std::optional<SourceImportRecord>& imported)
    -> std::string {
    const auto colon = subassetKey.find(':');
    if (colon == std::string_view::npos || !imported) {
        return {};
    }
    std::size_t slot = 0;
    const auto slotText = subassetKey.substr(colon + 1);
    const auto* const begin = slotText.data();
    const auto* const end = begin + slotText.size();
    const auto parsed = std::from_chars(begin, end, slot);
    if (parsed.ec != std::errc{} || parsed.ptr != end || slot >= imported->materialSlots.size()) {
        return {};
    }
    return MaterialNameFromFingerprint(imported->materialSlots[slot]);
}

auto CheckCancelled(const std::atomic_bool& cancelled) -> Result<void> {
    if (cancelled.load(std::memory_order_acquire)) {
        return Result<void>::Err(ErrorCode::OperationCancelled, "Asset query cancelled",
                                 ErrorSubsystem::Tooling);
    }
    return Result<void>::Ok();
}

auto PathExists(const std::filesystem::path& path) -> Result<bool> {
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    if (ec) {
        return Result<bool>::Err(ErrorCode::PermissionDenied, ec.message(),
                                 ErrorSubsystem::Tooling);
    }
    return Result<bool>::Ok(exists);
}

// Reject link traversal, including links in parents, before reading project-owned metadata.
auto ValidateContainedPath(const std::filesystem::path& root, const std::filesystem::path& path)
    -> Result<void> {
    if (!io::IsPathContained(root, path)) {
        return Result<void>::Err(ErrorCode::InvalidPath, "Asset path escapes project root",
                                 ErrorSubsystem::Tooling);
    }
    std::filesystem::path current = root;
    for (const auto& part : path.lexically_relative(root)) {
        current /= part;
        std::error_code ec;
        const auto status = std::filesystem::symlink_status(current, ec);
        if (ec == std::errc::no_such_file_or_directory) {
            break;
        }
        if (ec || std::filesystem::is_symlink(status)) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "Asset path is unreadable or traverses a symbolic link",
                                     ErrorSubsystem::Tooling);
        }
        const auto canonical = std::filesystem::weakly_canonical(current, ec);
        if (ec || !io::IsPathContained(root, canonical)) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "Asset path resolves outside project root",
                                     ErrorSubsystem::Tooling);
        }
    }
    return Result<void>::Ok();
}

auto ReadIndex(const std::filesystem::path& root) -> Result<AssetDatabase> {
    const auto path = PathForProject(root);
    DUCT_TRY(ValidateContainedPath(root, path));
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    if (ec) {
        return Result<AssetDatabase>::Err(ErrorCode::PermissionDenied, ec.message(),
                                          ErrorSubsystem::Tooling);
    }
    if (!exists) {
        return CreateDatabase(root);
    }
    constexpr std::uintmax_t kMaxIndexBytes = 64 * 1024 * 1024;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > kMaxIndexBytes) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                          "Asset index is unreadable or exceeds query byte limit",
                                          ErrorSubsystem::Tooling);
    }
    std::ifstream stream(path, std::ios::binary);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    if (!stream || !stream.read(reinterpret_cast<char*>(bytes.data()),
                                static_cast<std::streamsize>(bytes.size()))) {
        return Result<AssetDatabase>::Err(ErrorCode::FileCorrupted, "Cannot read asset index",
                                          ErrorSubsystem::Tooling);
    }
    return ParseDatabaseFromJson(bytes);
}

[[nodiscard]] auto IsNativeAuthoredSource(const std::filesystem::path& path) -> bool {
    auto extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    return extension == ".ductscene";
}

void InspectSource(CatalogRecord& record, const std::filesystem::path& path) {
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    if (!exists || ec) {
        record.presence = ec ? AssetSourcePresence::Unreadable : AssetSourcePresence::Missing;
        if (ec) {
            record.diagnostic = ec.message();
        }
        return;
    }
    const auto size = std::filesystem::file_size(path, ec);
    if (!ec) {
        record.sizeBytes = size;
        const auto modified = std::filesystem::last_write_time(path, ec);
        if (!ec) {
            record.modified = modified;
        }
    }
    if (ec) {
        record.presence = AssetSourcePresence::Unreadable;
        record.diagnostic = ec.message();
    }
}

constexpr std::string_view kFingerprintBudgetDiagnostic =
    "verification deferred / exceeds query byte budget";

auto InspectPackageInputs(const std::filesystem::path& root, const std::filesystem::path& source,
                          const SourceImportRecord& imported, std::uintmax_t limit,
                          std::uintmax_t& fingerprintBytes, bool& budgetExhausted,
                          const std::atomic_bool& cancelled, CatalogRecord& record)
    -> Result<void> {
    if (budgetExhausted) {
        record.inputState = AssetInputState::Unknown;
        record.diagnostic = kFingerprintBudgetDiagnostic;
        return Result<void>::Ok();
    }
    record.inputState = AssetInputState::Current;
    std::vector<std::byte> buffer(512 * 1024);
    for (const auto& [locator, expected] : imported.inputFingerprints) {
        DUCT_TRY(CheckCancelled(cancelled));
        DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(locator));
        const auto dependency = source.parent_path() / relative;
        auto contained = ValidateContainedPath(root, dependency);
        if (contained.IsErr()) {
            record.inputState = AssetInputState::Unreadable;
            record.diagnostic = contained.GetError().Message();
            break;
        }
        std::error_code ec;
        const bool exists = std::filesystem::exists(dependency, ec);
        if (ec || !exists) {
            record.inputState = ec ? AssetInputState::Unreadable : AssetInputState::Missing;
            record.diagnostic = "Import input is unavailable: " + locator;
            break;
        }
        std::ifstream stream(dependency, std::ios::binary | std::ios::ate);
        const auto count = stream.tellg();
        if (!stream || count < 0 || static_cast<std::uintmax_t>(count) > kMaxFileBytes) {
            record.inputState = AssetInputState::Unreadable;
            record.diagnostic = "Import input exceeds the read limit or is unreadable: " + locator;
            break;
        }
        const auto inputBytes = static_cast<std::uintmax_t>(count);
        if (inputBytes > limit - fingerprintBytes) {
            budgetExhausted = true;
            record.inputState = AssetInputState::Unknown;
            record.diagnostic = kFingerprintBudgetDiagnostic;
            break;
        }
        fingerprintBytes += inputBytes;
        auto remaining = inputBytes;
        core::Sha256Hasher digest;
        stream.seekg(0);
        while (remaining != 0) {
            DUCT_TRY(CheckCancelled(cancelled));
            const auto length =
                static_cast<std::size_t>(std::min<std::uintmax_t>(remaining, buffer.size()));
            if (!stream.read(reinterpret_cast<char*>(buffer.data()), length))
                break;
            digest.Update(std::span(buffer).first(length));
            remaining -= length;
        }
        if (!stream || remaining != 0 || stream.peek() != std::char_traits<char>::eof() ||
            stream.bad()) {
            record.inputState = AssetInputState::Unreadable;
            record.diagnostic = "Import input could not be read consistently: " + locator;
            break;
        }
        if (core::FormatSha256Hex(digest.Digest()) != expected) {
            record.inputState = AssetInputState::Changed;
            record.diagnostic = "Import input changed: " + locator;
            break;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto MatchesPackage(const AssetDatabaseEntry& entry,
                                  const std::optional<core::Sha256Digest>& digest) -> bool {
    return digest && *digest == entry.sourceContentHash &&
           core::DeriveArtifactId({.assetId = entry.assetId,
                                   .sourceContentHash = *digest,
                                   .importerProfile = entry.importerProfile,
                                   .subassetKey = entry.subassetKey,
                                   .platform = entry.platform,
                                   .format = entry.format}) == entry.artifactId;
}

} // namespace

auto QueryAssets(const CatalogQuery& query, const std::atomic_bool& cancelled) -> Result<Catalog> {
    DUCT_TRY(CheckCancelled(cancelled));
    if (query.projectRoot.empty() || query.contentRoot.empty() || query.maxEntries == 0) {
        return Result<Catalog>::Err(ErrorCode::InvalidPath,
                                    "Asset query requires project and content roots",
                                    ErrorSubsystem::Tooling);
    }
    std::error_code ec;
    Catalog catalog;
    catalog.projectRoot = std::filesystem::canonical(query.projectRoot, ec);
    if (ec) {
        return Result<Catalog>::Err(ErrorCode::InvalidPath, ec.message(), ErrorSubsystem::Tooling);
    }
    catalog.contentRoot = std::filesystem::canonical(query.contentRoot, ec);
    if (ec || !io::IsPathContained(catalog.projectRoot, catalog.contentRoot)) {
        return Result<Catalog>::Err(ErrorCode::InvalidPath,
                                    "Content directory must be inside the project",
                                    ErrorSubsystem::Tooling);
    }
    DUCT_TRY(ValidateContainedPath(catalog.projectRoot, catalog.contentRoot));
    DUCT_TRY_ASSIGN(auto readSession, ReadSession::Begin(catalog.projectRoot));
    std::set<std::filesystem::path> sources;
    catalog.folders.push_back("");
    std::filesystem::recursive_directory_iterator it(catalog.projectRoot, ec), end;
    if (ec) {
        return Result<Catalog>::Err(ErrorCode::PermissionDenied, ec.message(),
                                    ErrorSubsystem::Tooling);
    }
    std::size_t visited = 0;
    while (it != end) {
        DUCT_TRY(CheckCancelled(cancelled));
        if (++visited > query.maxEntries) {
            return Result<Catalog>::Err(ErrorCode::PoolExhausted, "Asset query exceeds entry limit",
                                        ErrorSubsystem::Tooling);
        }
        const auto path = it->path();
        DUCT_TRY(ValidateContainedPath(catalog.projectRoot, path));
        const auto status = it->symlink_status(ec);
        if (ec) {
            return Result<Catalog>::Err(ErrorCode::PermissionDenied, ec.message(),
                                        ErrorSubsystem::Tooling);
        }
        const bool inContent =
            io::IsPathContained(catalog.contentRoot, path) && path != catalog.contentRoot;
        if (std::filesystem::is_directory(status)) {
            if (path == catalog.projectRoot / ".git" || path == catalog.projectRoot / ".duct") {
                it.disable_recursion_pending();
            } else if (inContent) {
                DUCT_TRY_ASSIGN(auto relative, io::PathToGenericUtf8(
                                                   path.lexically_relative(catalog.contentRoot)));
                catalog.folders.push_back(std::move(relative));
            }
        } else if (std::filesystem::is_regular_file(status) &&
                   (inContent || path.extension() == ".ductmeta")) {
            auto source = path;
            if (source.extension() == ".ductmeta") {
                source.replace_extension();
            }
            sources.insert(std::move(source));
        }
        it.increment(ec);
        if (ec) {
            return Result<Catalog>::Err(ErrorCode::PermissionDenied, ec.message(),
                                        ErrorSubsystem::Tooling);
        }
    }
    struct TrashSource {
        std::filesystem::path path;
        std::filesystem::path original;
        core::AssetId id;
        std::string metadataHash;
    };
    std::vector<TrashSource> trashSources;
    const auto trashRoot = catalog.projectRoot / ".duct/trash";
    DUCT_TRY(ValidateContainedPath(catalog.projectRoot, trashRoot));
    const bool hasTrash = std::filesystem::exists(trashRoot, ec);
    if (ec)
        return Result<Catalog>::Err(ErrorCode::InvalidPath, ec.message(), ErrorSubsystem::Tooling);
    if (hasTrash) {
        std::filesystem::directory_iterator trashIt(trashRoot, ec), trashEnd;
        if (ec)
            return Result<Catalog>::Err(ErrorCode::InvalidPath, ec.message(),
                                        ErrorSubsystem::Tooling);
        while (trashIt != trashEnd) {
            DUCT_TRY(CheckCancelled(cancelled));
            if (++visited > query.maxEntries)
                return Result<Catalog>::Err(ErrorCode::PoolExhausted, "Trash exceeds catalog limit",
                                            ErrorSubsystem::Tooling);
            const auto recordPath = trashIt->path() / "record.json";
            DUCT_TRY(ValidateContainedPath(catalog.projectRoot, recordPath));
            const bool exists = std::filesystem::exists(recordPath, ec);
            if (ec)
                return Result<Catalog>::Err(ErrorCode::InvalidPath, ec.message(),
                                            ErrorSubsystem::Tooling);
            if (exists) {
                DUCT_TRY_ASSIGN(auto id, core::ParseAssetId(trashIt->path().filename().string()));
                DUCT_TRY_ASSIGN(auto record, LoadTrashRecord(catalog.projectRoot, id));
                DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(record.sourcePath));
                const auto original = catalog.projectRoot / relative;
                DUCT_TRY(ValidateContainedPath(catalog.contentRoot, original));
                const auto archived = trashIt->path() / "package" / relative.filename();
                DUCT_TRY(ValidateContainedPath(catalog.projectRoot, SourceMetaPathFor(archived)));
                trashSources.push_back({archived, original, record.sourceId, record.metadataHash});
            }
            trashIt.increment(ec);
            if (ec)
                return Result<Catalog>::Err(ErrorCode::InvalidPath, ec.message(),
                                            ErrorSubsystem::Tooling);
        }
    }
    std::ranges::sort(catalog.folders);
    std::vector<AssetDatabaseEntry> entries;
    auto database = ReadIndex(catalog.projectRoot);
    if (database.IsErr()) {
        catalog.indexDiagnostic = std::string(database.GetError().Message());
    } else {
        entries = database.Unwrap().GetEntries();
        if (entries.size() > query.maxEntries) {
            return Result<Catalog>::Err(ErrorCode::PoolExhausted, "Asset index exceeds entry limit",
                                        ErrorSubsystem::Tooling);
        }
        for (const auto& entry : entries) {
            DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(entry.sourcePath));
            const auto path = (catalog.projectRoot / relative).lexically_normal();
            DUCT_TRY(ValidateContainedPath(catalog.projectRoot, path));
            sources.insert(path);
        }
    }
    for (const auto& entry : entries) {
        DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(entry.latestOutputPath));
        const auto output = (catalog.projectRoot / relative).lexically_normal();
        DUCT_TRY(ValidateContainedPath(catalog.projectRoot, output));
        const bool ownsIdentity = std::filesystem::exists(SourceMetaPathFor(output), ec);
        if (ec) {
            return Result<Catalog>::Err(ErrorCode::PermissionDenied, ec.message(),
                                        ErrorSubsystem::Tooling);
        }
        if (!ownsIdentity) {
            sources.erase(output);
        }
    }
    struct SourceObservation {
        std::filesystem::path source;
        const TrashSource* trash = nullptr;
    };
    std::vector<SourceObservation> observations;
    for (const auto& source : sources) {
        const bool archived = std::ranges::any_of(
            trashSources, [&](const auto& trash) { return trash.original == source; });
        if (archived) {
            DUCT_TRY_ASSIGN(auto sourceExists, PathExists(source));
            DUCT_TRY_ASSIGN(auto metadataExists, PathExists(SourceMetaPathFor(source)));
            if (!sourceExists && !metadataExists) {
                continue;
            }
        }
        observations.push_back({source});
    }
    for (const auto& trash : trashSources)
        observations.push_back({trash.original, &trash});
    std::unordered_map<core::AssetId, std::vector<std::size_t>, core::AssetIdHash> identities;
    std::set<std::string> attachedSources;
    std::unordered_map<std::string, std::optional<core::Sha256Digest>> currentPackageDigests;
    std::uintmax_t fingerprintBytes = 0;
    bool fingerprintBudgetExhausted = false;
    for (const auto& observation : observations) {
        const auto& source = observation.source;
        DUCT_TRY(CheckCancelled(cancelled));
        if (catalog.assets.size() >= query.maxEntries) {
            return Result<Catalog>::Err(ErrorCode::PoolExhausted,
                                        "Asset catalog exceeds entry limit",
                                        ErrorSubsystem::Tooling);
        }
        CatalogRecord record;
        record.nativeAuthoredSource = IsNativeAuthoredSource(source);
        if (record.nativeAuthoredSource) {
            record.artifactState = AssetArtifactState::NotApplicable;
        } else if (!catalog.indexDiagnostic.empty()) {
            record.artifactState = AssetArtifactState::Unknown;
        }
        DUCT_TRY_ASSIGN(record.sourcePath,
                        io::PathToGenericUtf8(source.lexically_relative(catalog.projectRoot)));
        const auto* archived = observation.trash;
        const bool trashed = archived != nullptr;
        const auto identitySource = trashed ? archived->path : source;
        InspectSource(record, identitySource);
        if (trashed) {
            DUCT_TRY_ASSIGN(auto sourceExists, PathExists(source));
            DUCT_TRY_ASSIGN(auto metadataExists, PathExists(SourceMetaPathFor(source)));
            record.diagnostic =
                (!sourceExists && !metadataExists)
                    ? "Asset is in Trash."
                    : "Asset is in Trash; its original path has a restore conflict.";
            record.presence = AssetSourcePresence::Trashed;
        }
        const auto metaPath = SourceMetaPathFor(identitySource);
        DUCT_TRY(ValidateContainedPath(catalog.projectRoot, metaPath));
        const bool hasMeta = std::filesystem::exists(metaPath, ec);
        if (ec) {
            record.identity = AssetIdentityState::Corrupt;
            record.diagnostic = ec.message();
        } else if (hasMeta) {
            constexpr std::uintmax_t kMaxSidecarBytes = 1024 * 1024;
            const auto metaBytes = std::filesystem::file_size(metaPath, ec);
            if (ec || metaBytes > kMaxSidecarBytes) {
                record.identity = AssetIdentityState::Corrupt;
                record.diagnostic = "Source metadata is unreadable or exceeds query byte limit";
                catalog.assets.push_back(std::move(record));
                continue;
            }
            auto meta = LoadSourceMeta(identitySource);
            if (meta.IsErr()) {
                record.identity = AssetIdentityState::Corrupt;
                record.diagnostic = std::string(meta.GetError().Message());
            } else {
                if (trashed) {
                    std::ifstream stream(metaPath, std::ios::binary);
                    std::vector<std::byte> bytes(static_cast<std::size_t>(metaBytes));
                    stream.read(reinterpret_cast<char*>(bytes.data()),
                                static_cast<std::streamsize>(bytes.size()));
                    if (!stream || stream.peek() != std::char_traits<char>::eof()) {
                        return Result<Catalog>::Err(ErrorCode::InvalidData,
                                                    "Trash identity metadata changed while reading",
                                                    ErrorSubsystem::Tooling);
                    }
                    if (meta.Unwrap().assetId != archived->id ||
                        core::FormatSha256Hex(core::Sha256(bytes)) != archived->metadataHash)
                        return Result<Catalog>::Err(
                            ErrorCode::InvalidData,
                            "Trash identity metadata does not match its record",
                            ErrorSubsystem::Tooling);
                }
                record.assetId = meta.Unwrap().assetId;
                record.sourceAssetId = meta.Unwrap().assetId;
                record.identity = AssetIdentityState::Valid;
                if (!trashed) {
                    for (const auto& locator : meta.Unwrap().attachedFiles) {
                        DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(locator));
                        const auto attached = (source.parent_path() / relative).lexically_normal();
                        DUCT_TRY(ValidateContainedPath(catalog.projectRoot, attached));
                        DUCT_TRY_ASSIGN(auto path,
                                        io::PathToGenericUtf8(
                                            attached.lexically_relative(catalog.projectRoot)));
                        attachedSources.insert(std::move(path));
                    }
                }
                if (meta.Unwrap().imported && !trashed) {
                    DUCT_TRY(InspectPackageInputs(catalog.projectRoot, source,
                                                  *meta.Unwrap().imported,
                                                  query.maxFingerprintBytes, fingerprintBytes,
                                                  fingerprintBudgetExhausted, cancelled, record));
                    if (record.inputState == AssetInputState::Current) {
                        DUCT_TRY_ASSIGN(auto sourceName,
                                        io::PathToGenericUtf8(identitySource.filename()));
                        const auto& inputs = *meta.Unwrap().imported;
                        if (inputs.importerProfile == kReflectionBakeProfile ||
                            inputs.importerProfile == kIrradianceBakeProfile ||
                            inputs.importerProfile == kSurfaceLightmapBakeProfile) {
                            const auto root = inputs.inputFingerprints.find(sourceName);
                            if (root != inputs.inputFingerprints.end()) {
                                DUCT_TRY_ASSIGN(auto digest, core::ParseSha256Hex(root->second));
                                currentPackageDigests[record.sourcePath] = digest;
                            }
                        } else {
                            currentPackageDigests[record.sourcePath] =
                                CurrentSourcePackageDigest(sourceName, inputs.inputFingerprints);
                        }
                    }
                }
                std::map<std::string, core::AssetId> subassets(meta.Unwrap().subassets.begin(),
                                                               meta.Unwrap().subassets.end());
                if (subassets.size() >=
                    query.maxEntries - std::min(query.maxEntries, catalog.assets.size())) {
                    return Result<Catalog>::Err(ErrorCode::PoolExhausted,
                                                "Asset catalog exceeds entry limit",
                                                ErrorSubsystem::Tooling);
                }
                for (const auto& [key, id] : subassets) {
                    auto child = record;
                    child.assetId = id;
                    child.subassetKey = key;
                    child.objectName = ChildObjectName(key, meta.Unwrap().imported);
                    identities[id].push_back(catalog.assets.size());
                    catalog.assets.push_back(std::move(child));
                }
            }
        }
        if (record.assetId) {
            identities[*record.assetId].push_back(catalog.assets.size());
        }
        catalog.assets.push_back(std::move(record));
        if (catalog.assets.size() > query.maxEntries) {
            return Result<Catalog>::Err(ErrorCode::PoolExhausted,
                                        "Asset catalog exceeds entry limit",
                                        ErrorSubsystem::Tooling);
        }
    }
    for (const auto& [id, indices] : identities) {
        if (indices.size() > 1) {
            for (const auto index : indices) {
                catalog.assets[index].identity = AssetIdentityState::Conflict;
                catalog.assets[index].diagnostic =
                    "The same AssetId is owned by multiple authoritative sidecars";
            }
        }
    }
    std::unordered_map<core::AssetId, const AssetDatabaseEntry*, core::AssetIdHash> artifacts;
    for (const auto& entry : entries) {
        artifacts.emplace(entry.assetId, &entry);
    }
    for (auto& record : catalog.assets) {
        DUCT_TRY(CheckCancelled(cancelled));
        if (record.nativeAuthoredSource) {
            record.artifactState = AssetArtifactState::NotApplicable;
            continue;
        }
        if (!record.assetId || record.identity != AssetIdentityState::Valid) {
            continue;
        }
        const auto found = artifacts.find(*record.assetId);
        if (found == artifacts.end()) {
            continue;
        }
        const auto& entry = *found->second;
        if (entry.subassetKey != record.subassetKey) {
            record.identity = AssetIdentityState::Conflict;
            record.diagnostic = "Index subasset does not match source identity";
            continue;
        }
        record.artifact = entry;
        DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(entry.latestOutputPath));
        const auto output = (catalog.projectRoot / relative).lexically_normal();
        auto contained = ValidateContainedPath(catalog.projectRoot, output);
        if (contained.IsErr()) {
            record.artifactState = AssetArtifactState::Unreadable;
            record.diagnostic = std::string(contained.GetError().Message());
            continue;
        }
        const bool exists = std::filesystem::is_regular_file(output, ec);
        record.artifactState = ec && ec != std::errc::no_such_file_or_directory
                                   ? AssetArtifactState::Unreadable
                               : exists ? AssetArtifactState::Recorded
                                        : AssetArtifactState::Missing;
        if (record.artifactState == AssetArtifactState::Unreadable) {
            record.diagnostic = ec.message();
        }
        if (record.artifactState != AssetArtifactState::Recorded ||
            record.inputState != AssetInputState::Current) {
            continue;
        }
        const auto digest = currentPackageDigests.find(record.sourcePath);
        if (digest == currentPackageDigests.end() || !MatchesPackage(entry, digest->second)) {
            record.inputState = AssetInputState::Changed;
            record.diagnostic = "Recorded artifact does not match the current source package";
        }
    }
    std::erase_if(catalog.assets, [&](const auto& record) {
        return record.presence != AssetSourcePresence::Trashed &&
               attachedSources.contains(record.sourcePath);
    });
    DUCT_TRY(CheckCancelled(cancelled));
    DUCT_TRY(readSession->ValidatePublication());
    return Result<Catalog>::Ok(std::move(catalog));
}

auto ValidatePlacementAssetGroup(const Catalog& catalog, const CatalogRecord& source,
                                 std::span<const CatalogRecord* const> records) -> Result<void> {
    const auto fail = [](std::string message) {
        return Result<void>::Err(ErrorCode::InvalidState, std::move(message),
                                 ErrorSubsystem::Tooling);
    };
    DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(source.sourcePath));
    const auto sourcePath = catalog.projectRoot / relative;
    const auto metaPath = SourceMetaPathFor(sourcePath);
    DUCT_TRY(ValidateContainedPath(catalog.projectRoot, sourcePath));
    DUCT_TRY(ValidateContainedPath(catalog.projectRoot, metaPath));
    std::error_code ec;
    if (!std::filesystem::is_regular_file(sourcePath, ec) || ec)
        return fail("Placed asset source is unavailable");
    if (std::filesystem::file_size(metaPath, ec) > 1024 * 1024 || ec)
        return fail("Placed asset metadata is unavailable or exceeds its byte limit");
    DUCT_TRY_ASSIGN(const auto meta, LoadSourceMeta(sourcePath));
    if (source.sourceAssetId != meta.assetId)
        return fail("Placed asset source identity changed; refresh the asset catalog");

    std::optional<core::Sha256Digest> digest;
    if (meta.imported) {
        std::uintmax_t bytes = 0;
        bool budgetExhausted = false;
        const std::atomic_bool cancelled = false;
        CatalogRecord observation;
        constexpr std::uintmax_t kMaxPlacementInputBytes = 8ULL * 1024 * 1024 * 1024;
        DUCT_TRY(InspectPackageInputs(catalog.projectRoot, sourcePath, *meta.imported,
                                      kMaxPlacementInputBytes, bytes, budgetExhausted, cancelled,
                                      observation));
        if (observation.inputState != AssetInputState::Current)
            return fail(std::move(observation.diagnostic));
        DUCT_TRY_ASSIGN(const auto sourceName, io::PathToGenericUtf8(sourcePath.filename()));
        digest = CurrentSourcePackageDigest(sourceName, meta.imported->inputFingerprints);
        if (!digest)
            return fail("Placed asset source fingerprint is missing");
    }

    DUCT_TRY_ASSIGN(const auto database, ReadIndex(catalog.projectRoot));
    std::unordered_map<core::AssetId, const AssetDatabaseEntry*, core::AssetIdHash> entries;
    for (const auto& entry : database.GetEntries())
        if (entry.sourcePath == source.sourcePath)
            entries.emplace(entry.assetId, &entry);
    for (const auto* row : records) {
        const auto& expected = *row->artifact;
        const auto entry = entries.find(expected.assetId);
        const auto child = meta.subassets.find(row->subassetKey);
        const bool validOwner = row->subassetKey.empty() ? expected.assetId == meta.assetId
                                                         : child != meta.subassets.end() &&
                                                               child->second == expected.assetId;
        if (!validOwner || entry == entries.end())
            return fail("Placed asset dependency identity changed; refresh the asset catalog");
        const auto& live = *entry->second;
        if (live.subassetKey != expected.subassetKey || live.artifactId != expected.artifactId ||
            live.latestOutputPath != expected.latestOutputPath || live.kind != expected.kind ||
            live.slot != expected.slot || live.typeName != expected.typeName ||
            (meta.imported && !MatchesPackage(live, digest)))
            return fail("Placed asset dependency publication does not match the catalog");
        DUCT_TRY_ASSIGN(auto locator, io::PathFromUtf8(live.latestOutputPath));
        const auto artifact = catalog.projectRoot / locator;
        DUCT_TRY(ValidateContainedPath(catalog.projectRoot, artifact));
        if (!std::filesystem::is_regular_file(artifact, ec) || ec)
            return fail("Placed asset artifact is unavailable: " + live.latestOutputPath);
    }
    return Result<void>::Ok();
}

} // namespace duct::asset_database
