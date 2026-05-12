#include "tools/asset_database/asset_database.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/guid.h"
#include "engine/resource/asset_manifest_internal.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <string_view>
#include <unordered_set>
#include <utility>

#include <nlohmann/json.hpp>

namespace duct::asset_database {

namespace {

[[nodiscard]] auto NormalizeProjectRoot(const std::filesystem::path& path)
    -> Result<std::filesystem::path> {
    const auto candidate = path.empty() ? std::filesystem::path(".") : path;
    std::error_code ec;
    auto normalized = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        auto absolutePath = std::filesystem::absolute(candidate, ec);
        if (ec) {
            return Result<std::filesystem::path>::Err(
                ErrorCode::InvalidPath,
                "Failed to normalize asset database project root: " + ec.message());
        }
        normalized = absolutePath.lexically_normal();
    }
    return Result<std::filesystem::path>::Ok(std::move(normalized));
}

[[nodiscard]] auto IsRelativeProjectPath(const std::filesystem::path& path) -> bool {
    if (path.empty() || path.is_absolute() || path.has_root_name() || path.has_root_directory()) {
        return false;
    }
    for (const auto& part : path) {
        if (part == "." || part == "..") {
            return false;
        }
    }
    return true;
}

[[nodiscard]] auto NormalizePathForDatabase(const std::filesystem::path& projectRoot,
                                            const std::filesystem::path& path)
    -> Result<std::string> {
    if (projectRoot.empty()) {
        return Result<std::string>::Err(ErrorCode::InvalidPath,
                                        "Asset database project root is required");
    }
    if (path.empty()) {
        return Result<std::string>::Err(ErrorCode::InvalidPath, "Asset database path is empty");
    }

    const auto candidate = path.is_absolute() ? path : (projectRoot / path);
    std::error_code ec;
    auto normalized = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        auto absolutePath = std::filesystem::absolute(candidate, ec);
        if (ec) {
            return Result<std::string>::Err(
                ErrorCode::InvalidPath, "Failed to normalize asset database path: " + ec.message());
        }
        normalized = absolutePath.lexically_normal();
    }

    auto relative = normalized.lexically_relative(projectRoot);
    if (!IsRelativeProjectPath(relative)) {
        return Result<std::string>::Err(ErrorCode::InvalidPath,
                                        "Asset database paths must stay under the project root");
    }
    return Result<std::string>::Ok(relative.generic_string());
}

[[nodiscard]] auto ReadFileBytes(const std::filesystem::path& path)
    -> Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileNotFound,
                                                   "Asset database file not found");
    }

    const auto size = file.tellg();
    if (size < 0) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Failed to read asset database size");
    }

    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!file.good() && !file.eof()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Failed to read asset database bytes");
    }
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

[[nodiscard]] auto ParseAssetDatabaseKind(std::string_view kind)
    -> Result<duct::resource::ManifestAssetKind> {
    if (kind == "mesh") {
        return Result<duct::resource::ManifestAssetKind>::Ok(
            duct::resource::ManifestAssetKind::Mesh);
    }
    if (kind == "material") {
        return Result<duct::resource::ManifestAssetKind>::Ok(
            duct::resource::ManifestAssetKind::Material);
    }
    if (kind == "albedo_texture") {
        return Result<duct::resource::ManifestAssetKind>::Ok(
            duct::resource::ManifestAssetKind::AlbedoTexture);
    }
    return Result<duct::resource::ManifestAssetKind>::Err(ErrorCode::InvalidData,
                                                          "unknown asset database kind");
}

[[nodiscard]] auto AssetDatabaseKindName(duct::resource::ManifestAssetKind kind)
    -> std::string_view {
    switch (kind) {
    case duct::resource::ManifestAssetKind::Mesh:
        return "mesh";
    case duct::resource::ManifestAssetKind::Material:
        return "material";
    case duct::resource::ManifestAssetKind::AlbedoTexture:
        return "albedo_texture";
    case duct::resource::ManifestAssetKind::Unknown:
    default:
        return "unknown";
    }
}

[[nodiscard]] auto EntryKey(const std::string& sourcePath, duct::resource::ManifestAssetKind kind,
                            std::uint32_t slot, const std::string& outputPath) -> std::string {
    return sourcePath + "|" + std::string(AssetDatabaseKindName(kind)) + "|" +
           std::to_string(slot) + "|" + outputPath;
}

[[nodiscard]] auto DatabaseRootForFile(const std::filesystem::path& databasePath)
    -> std::filesystem::path {
    const auto parentPath = databasePath.parent_path();
    return parentPath.empty() ? std::filesystem::path(".") : parentPath;
}

[[nodiscard]] auto IsValidStoredProjectPath(std::string_view path) -> bool {
    if (path.empty()) {
        return false;
    }
    return IsRelativeProjectPath(std::filesystem::path(path).lexically_normal());
}

[[nodiscard]] auto ValidateEntries(const std::vector<AssetDatabaseEntry>& entries) -> Result<void> {
    std::unordered_set<duct::core::AssetId, duct::core::AssetIdHash> ids;
    std::unordered_set<std::string> keys;

    for (const auto& entry : entries) {
        if (entry.assetId.IsNull()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has null assetId");
        }
        if (!IsValidStoredProjectPath(entry.sourcePath)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has invalid sourcePath");
        }
        if (entry.kind == duct::resource::ManifestAssetKind::Unknown) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has unknown kind");
        }
        if (entry.typeName.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has empty typeName");
        }
        auto typeHashResult =
            duct::resource::detail::ResolveManifestTypeHash(entry.kind, entry.typeName);
        if (typeHashResult.IsErr()) {
            return Result<void>::Err(typeHashResult.GetError(),
                                     "Asset database entry " +
                                         std::string(typeHashResult.GetMessage()));
        }
        if (!IsValidStoredProjectPath(entry.latestOutputPath)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has invalid latestOutputPath");
        }
        if (!ids.insert(entry.assetId).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database contains duplicate assetId");
        }
        if (!keys.insert(EntryKey(entry.sourcePath, entry.kind, entry.slot, entry.latestOutputPath))
                 .second) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Asset database contains duplicate source/kind/slot/output key");
        }
    }

    return Result<void>::Ok();
}

} // namespace

auto AssetDatabase::SetProjectRoot(std::filesystem::path projectRoot) -> Result<void> {
    auto normalizedRootResult = NormalizeProjectRoot(projectRoot);
    if (normalizedRootResult.IsErr()) {
        projectRoot_.clear();
        return Result<void>::Err(normalizedRootResult.GetError(),
                                 std::string(normalizedRootResult.GetMessage()));
    }
    projectRoot_ = std::move(normalizedRootResult).Unwrap();
    return Result<void>::Ok();
}

auto CreateAssetDatabase(std::filesystem::path projectRoot) -> Result<AssetDatabase> {
    AssetDatabase database;
    auto rootResult = database.SetProjectRoot(std::move(projectRoot));
    if (rootResult.IsErr()) {
        return Result<AssetDatabase>::Err(rootResult.GetError(),
                                          std::string(rootResult.GetMessage()));
    }
    return Result<AssetDatabase>::Ok(std::move(database));
}

auto AssetDatabase::FindOrCreateAsset(const std::filesystem::path& sourcePath,
                                      duct::resource::ManifestAssetKind kind, std::uint32_t slot,
                                      std::string typeName,
                                      const std::filesystem::path& latestOutputPath)
    -> Result<duct::core::AssetId> {
    if (projectRoot_.empty()) {
        return Result<duct::core::AssetId>::Err(ErrorCode::InvalidPath,
                                                "Asset database project root is required");
    }
    if (kind == duct::resource::ManifestAssetKind::Unknown) {
        return Result<duct::core::AssetId>::Err(ErrorCode::InvalidData,
                                                "Asset database asset kind is unknown");
    }
    if (typeName.empty()) {
        return Result<duct::core::AssetId>::Err(ErrorCode::InvalidData,
                                                "Asset database typeName is empty");
    }
    auto typeHashResult = duct::resource::detail::ResolveManifestTypeHash(kind, typeName);
    if (typeHashResult.IsErr()) {
        return Result<duct::core::AssetId>::Err(typeHashResult.GetError(),
                                                "Asset database " +
                                                    std::string(typeHashResult.GetMessage()));
    }

    auto normalizedSourceResult = NormalizePathForDatabase(projectRoot_, sourcePath);
    if (normalizedSourceResult.IsErr()) {
        return Result<duct::core::AssetId>::Err(normalizedSourceResult.GetError(),
                                                std::string(normalizedSourceResult.GetMessage()));
    }
    auto normalizedOutputResult = NormalizePathForDatabase(projectRoot_, latestOutputPath);
    if (normalizedOutputResult.IsErr()) {
        return Result<duct::core::AssetId>::Err(normalizedOutputResult.GetError(),
                                                std::string(normalizedOutputResult.GetMessage()));
    }

    std::string normalizedSource = std::move(normalizedSourceResult).Unwrap();
    std::string normalizedOutput = std::move(normalizedOutputResult).Unwrap();

    for (auto& entry : entries_) {
        if (entry.sourcePath == normalizedSource && entry.kind == kind && entry.slot == slot &&
            entry.latestOutputPath == normalizedOutput) {
            if (entry.typeName != typeName) {
                return Result<duct::core::AssetId>::Err(
                    ErrorCode::InvalidData,
                    "Asset database entry typeName does not match existing identity record");
            }
            return Result<duct::core::AssetId>::Ok(entry.assetId);
        }
    }

    AssetDatabaseEntry entry;
    entry.assetId = duct::core::GenerateGuidV4();
    entry.sourcePath = std::move(normalizedSource);
    entry.kind = kind;
    entry.slot = slot;
    entry.typeName = std::move(typeName);
    entry.latestOutputPath = std::move(normalizedOutput);

    const duct::core::AssetId assetId = entry.assetId;
    entries_.push_back(std::move(entry));
    return Result<duct::core::AssetId>::Ok(assetId);
}

auto LoadOrCreateAssetDatabase(const std::filesystem::path& path) -> Result<AssetDatabase> {
    if (path.empty()) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidPath,
                                          "Asset database path is required");
    }

    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    if (ec) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidPath,
                                          "Failed to inspect asset database path: " + ec.message());
    }
    if (!exists) {
        return CreateAssetDatabase(DatabaseRootForFile(path));
    }

    auto bytesResult = ReadFileBytes(path);
    if (bytesResult.IsErr()) {
        return Result<AssetDatabase>::Err(bytesResult.GetError(),
                                          std::string(bytesResult.GetMessage()));
    }
    auto parseResult = ParseAssetDatabaseFromJson(std::move(bytesResult).Unwrap());
    if (parseResult.IsErr()) {
        return parseResult;
    }
    auto database = std::move(parseResult).Unwrap();
    auto rootResult = database.SetProjectRoot(DatabaseRootForFile(path));
    if (rootResult.IsErr()) {
        return Result<AssetDatabase>::Err(rootResult.GetError(),
                                          std::string(rootResult.GetMessage()));
    }
    return Result<AssetDatabase>::Ok(std::move(database));
}

auto ParseAssetDatabaseFromJson(std::span<const std::byte> bytes) -> Result<AssetDatabase> {
    if (bytes.empty()) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidData, "Asset database JSON is empty");
    }

    nlohmann::json json;
    try {
        json = nlohmann::json::parse(reinterpret_cast<const char*>(bytes.data()),
                                     reinterpret_cast<const char*>(bytes.data() + bytes.size()));
    } catch (const nlohmann::json::parse_error& e) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                          "Invalid asset database JSON: " + std::string(e.what()));
    }

    if (!json.is_object() || !json.contains("schemaVersion") ||
        !json["schemaVersion"].is_number_unsigned()) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                          "Unsupported asset database schemaVersion");
    }
    const auto schemaVersion = json["schemaVersion"].get<std::uint64_t>();
    if (schemaVersion != kAssetDatabaseSchemaVersion) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                          "Unsupported asset database schemaVersion");
    }
    if (!json.contains("assets") || !json["assets"].is_array()) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                          "Asset database assets must be an array");
    }

    std::vector<AssetDatabaseEntry> entries;
    for (const auto& item : json["assets"]) {
        if (!item.is_object() || !item.contains("assetId") || !item["assetId"].is_string() ||
            !item.contains("sourcePath") || !item["sourcePath"].is_string() ||
            !item.contains("kind") || !item["kind"].is_string() || !item.contains("slot") ||
            !item["slot"].is_number_unsigned() || !item.contains("typeName") ||
            !item["typeName"].is_string() || !item.contains("latestOutputPath") ||
            !item["latestOutputPath"].is_string()) {
            return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                              "Asset database entry has invalid fields");
        }

        auto idResult = duct::core::ParseGuid(item["assetId"].get<std::string>());
        if (idResult.IsErr()) {
            return Result<AssetDatabase>::Err(idResult.GetError(),
                                              std::string(idResult.GetMessage()));
        }
        auto kindResult = ParseAssetDatabaseKind(item["kind"].get<std::string>());
        if (kindResult.IsErr()) {
            return Result<AssetDatabase>::Err(kindResult.GetError(),
                                              std::string(kindResult.GetMessage()));
        }
        const auto slotValue = item["slot"].get<std::uint64_t>();
        if (slotValue > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
            return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                              "Asset database slot exceeds uint32 range");
        }

        AssetDatabaseEntry entry;
        entry.assetId = std::move(idResult).Unwrap();
        entry.sourcePath = item["sourcePath"].get<std::string>();
        entry.kind = std::move(kindResult).Unwrap();
        entry.slot = static_cast<std::uint32_t>(slotValue);
        entry.typeName = item["typeName"].get<std::string>();
        entry.latestOutputPath = item["latestOutputPath"].get<std::string>();
        entries.push_back(std::move(entry));
    }

    auto validationResult = ValidateEntries(entries);
    if (validationResult.IsErr()) {
        return Result<AssetDatabase>::Err(validationResult.GetError(),
                                          std::string(validationResult.GetMessage()));
    }

    AssetDatabase database;
    database.SetEntries(std::move(entries));
    return Result<AssetDatabase>::Ok(std::move(database));
}

auto WriteAssetDatabaseToJson(const AssetDatabase& database) -> Result<std::vector<std::byte>> {
    auto validationResult = ValidateEntries(database.GetEntries());
    if (validationResult.IsErr()) {
        return Result<std::vector<std::byte>>::Err(validationResult.GetError(),
                                                   std::string(validationResult.GetMessage()));
    }

    nlohmann::json json;
    json["schemaVersion"] = kAssetDatabaseSchemaVersion;
    json["assets"] = nlohmann::json::array();

    for (const auto& entry : database.GetEntries()) {
        nlohmann::json item;
        item["assetId"] = duct::core::FormatGuid(entry.assetId);
        item["sourcePath"] = entry.sourcePath;
        item["kind"] = std::string(AssetDatabaseKindName(entry.kind));
        item["slot"] = entry.slot;
        item["typeName"] = entry.typeName;
        item["latestOutputPath"] = entry.latestOutputPath;
        json["assets"].push_back(std::move(item));
    }

    const std::string text = json.dump(2);
    std::vector<std::byte> bytes(text.size());
    std::memcpy(bytes.data(), text.data(), text.size());
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

} // namespace duct::asset_database
