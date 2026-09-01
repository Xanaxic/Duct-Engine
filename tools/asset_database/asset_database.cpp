#include "tools/asset_database/asset_database.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/hash/crc32.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <sstream>
#include <string_view>
#include <unordered_set>
#include <utility>

#include <nlohmann/json.hpp>

namespace duct::asset_database {

namespace {

struct TextureKindDescriptor {
    duct::resource::ManifestAssetKind kind = duct::resource::ManifestAssetKind::Unknown;
    std::string_view kindName;
    std::string_view subassetPrefix;
};

constexpr std::array kTextureKindDescriptors{
    TextureKindDescriptor{duct::resource::ManifestAssetKind::AlbedoTexture, "albedo_texture",
                          "albedo"},
    TextureKindDescriptor{duct::resource::ManifestAssetKind::NormalTexture, "normal_texture",
                          "normal"},
    TextureKindDescriptor{duct::resource::ManifestAssetKind::MetallicRoughnessTexture,
                          "metallic_roughness_texture", "metallic_roughness"},
    TextureKindDescriptor{duct::resource::ManifestAssetKind::EmissiveTexture, "emissive_texture",
                          "emissive"},
};

[[nodiscard]] auto FindTextureKindDescriptor(duct::resource::ManifestAssetKind kind) noexcept
    -> const TextureKindDescriptor* {
    for (const auto& descriptor : kTextureKindDescriptors) {
        if (descriptor.kind == kind) {
            return &descriptor;
        }
    }
    return nullptr;
}

[[nodiscard]] auto FindTextureKindDescriptor(std::string_view kindName) noexcept
    -> const TextureKindDescriptor* {
    for (const auto& descriptor : kTextureKindDescriptors) {
        if (descriptor.kindName == kindName) {
            return &descriptor;
        }
    }
    return nullptr;
}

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
                "Failed to normalize asset database project root: " + ec.message(),
                duct::ErrorSubsystem::Tooling);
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
                                        "Asset database project root is required",
                                        duct::ErrorSubsystem::Tooling);
    }
    if (path.empty()) {
        return Result<std::string>::Err(ErrorCode::InvalidPath, "Asset database path is empty",
                                        duct::ErrorSubsystem::Tooling);
    }

    const auto candidate = path.is_absolute() ? path : (projectRoot / path);
    std::error_code ec;
    auto normalized = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        auto absolutePath = std::filesystem::absolute(candidate, ec);
        if (ec) {
            return Result<std::string>::Err(
                ErrorCode::InvalidPath, "Failed to normalize asset database path: " + ec.message(),
                duct::ErrorSubsystem::Tooling);
        }
        normalized = absolutePath.lexically_normal();
    }

    auto relative = normalized.lexically_relative(projectRoot);
    if (!IsRelativeProjectPath(relative)) {
        return Result<std::string>::Err(ErrorCode::InvalidPath,
                                        "Asset database paths must stay under the project root",
                                        duct::ErrorSubsystem::Tooling);
    }
    return Result<std::string>::Ok(relative.generic_string());
}

[[nodiscard]] auto ReadFileBytes(const std::filesystem::path& path, std::string_view label)
    -> Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileNotFound,
                                                   std::string(label) + " file not found",
                                                   duct::ErrorSubsystem::Tooling);
    }

    const auto size = file.tellg();
    if (size < 0) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Failed to read " + std::string(label) + " size",
                                                   duct::ErrorSubsystem::Tooling);
    }

    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!file.good() && !file.eof()) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Failed to read " + std::string(label) + " bytes",
            duct::ErrorSubsystem::Tooling);
    }
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

[[nodiscard]] auto WriteFileBytes(const std::filesystem::path& path,
                                  std::span<const std::byte> bytes) -> Result<void> {
    const auto parent = path.parent_path();
    std::error_code ec;
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "Failed to create sidecar directory: " + ec.message(),
                                     duct::ErrorSubsystem::Tooling);
        }
    }

    auto tempPath = path;
    tempPath += ".tmp";
    {
        std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
        if (!file) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "Failed to open sidecar temp file: " + tempPath.string(),
                                     duct::ErrorSubsystem::Tooling);
        }
        file.write(reinterpret_cast<const char*>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()));
        if (!file.good()) {
            return Result<void>::Err(ErrorCode::PlatformFailure,
                                     "Failed to write sidecar temp file: " + tempPath.string(),
                                     duct::ErrorSubsystem::Tooling);
        }
    }

    std::filesystem::rename(tempPath, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(tempPath, path, ec);
        if (ec) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "Failed to finalize sidecar file: " + ec.message(),
                                     duct::ErrorSubsystem::Tooling);
        }
    }
    return Result<void>::Ok();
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
    if (const auto* descriptor = FindTextureKindDescriptor(kind); descriptor != nullptr) {
        return Result<duct::resource::ManifestAssetKind>::Ok(descriptor->kind);
    }
    return Result<duct::resource::ManifestAssetKind>::Err(
        ErrorCode::InvalidData, "unknown asset database kind", duct::ErrorSubsystem::Tooling);
}

[[nodiscard]] auto AssetDatabaseKindName(duct::resource::ManifestAssetKind kind)
    -> std::string_view {
    switch (kind) {
    case duct::resource::ManifestAssetKind::Mesh:
        return "mesh";
    case duct::resource::ManifestAssetKind::Material:
        return "material";
    case duct::resource::ManifestAssetKind::AlbedoTexture:
    case duct::resource::ManifestAssetKind::NormalTexture:
    case duct::resource::ManifestAssetKind::MetallicRoughnessTexture:
    case duct::resource::ManifestAssetKind::EmissiveTexture:
        if (const auto* descriptor = FindTextureKindDescriptor(kind); descriptor != nullptr) {
            return descriptor->kindName;
        }
        duct::Fatal("AssetDatabase", "Texture kind descriptor table is missing a manifest kind");
    case duct::resource::ManifestAssetKind::Unknown:
    default:
        return "unknown";
    }
}

[[nodiscard]] auto SemanticSubassetKey(duct::resource::ManifestAssetKind kind, std::uint32_t slot)
    -> std::string {
    switch (kind) {
    case duct::resource::ManifestAssetKind::Mesh:
        return {};
    case duct::resource::ManifestAssetKind::Material:
        return "material:" + std::to_string(slot);
    case duct::resource::ManifestAssetKind::AlbedoTexture:
    case duct::resource::ManifestAssetKind::NormalTexture:
    case duct::resource::ManifestAssetKind::MetallicRoughnessTexture:
    case duct::resource::ManifestAssetKind::EmissiveTexture:
        if (const auto* descriptor = FindTextureKindDescriptor(kind); descriptor != nullptr) {
            return std::string(descriptor->subassetPrefix) + ":" + std::to_string(slot);
        }
        duct::Fatal("AssetDatabase", "Texture kind descriptor table is missing a manifest kind");
    case duct::resource::ManifestAssetKind::Unknown:
    default:
        return "unknown:" + std::to_string(slot);
    }
}

[[nodiscard]] auto EntryKey(const std::string& sourcePath, const std::string& subassetKey)
    -> std::string {
    return sourcePath + "|" + subassetKey;
}

[[nodiscard]] auto IsValidStoredProjectPath(std::string_view path) -> bool {
    if (path.empty()) {
        return false;
    }
    return IsRelativeProjectPath(std::filesystem::path(path).lexically_normal());
}

[[nodiscard]] auto IsValidSubassetKey(std::string_view key) -> bool {
    return key.find('|') == std::string_view::npos && key.find('\\') == std::string_view::npos &&
           key.find('/') == std::string_view::npos;
}

[[nodiscard]] auto ValidateEntries(const std::vector<AssetDatabaseEntry>& entries) -> Result<void> {
    std::unordered_set<duct::core::AssetId, duct::core::AssetIdHash> ids;
    std::unordered_set<std::string> keys;

    for (const auto& entry : entries) {
        if (entry.assetId.IsNull()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has null assetId",
                                     duct::ErrorSubsystem::Tooling);
        }
        if (!IsValidStoredProjectPath(entry.sourcePath)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has invalid sourcePath",
                                     duct::ErrorSubsystem::Tooling);
        }
        if (entry.kind == duct::resource::ManifestAssetKind::Unknown) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has unknown kind",
                                     duct::ErrorSubsystem::Tooling);
        }
        if (!IsValidSubassetKey(entry.subassetKey)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has invalid subassetKey",
                                     duct::ErrorSubsystem::Tooling);
        }
        if (entry.typeName.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has empty typeName",
                                     duct::ErrorSubsystem::Tooling);
        }
        auto typeHashResult =
            duct::resource::ResolveManifestAssetTypeHash(entry.kind, entry.typeName);
        if (typeHashResult.IsErr()) {
            return duct::PropagateError(std::move(typeHashResult).TakeError(),
                                        "Asset database entry ");
        }
        if (!IsValidStoredProjectPath(entry.latestOutputPath)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has invalid latestOutputPath",
                                     duct::ErrorSubsystem::Tooling);
        }
        if (entry.artifactId.IsNull()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has null artifactId",
                                     duct::ErrorSubsystem::Tooling);
        }
        if (entry.importerProfile.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has empty importerProfile",
                                     duct::ErrorSubsystem::Tooling);
        }
        if (entry.platform.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has empty platform",
                                     duct::ErrorSubsystem::Tooling);
        }
        if (entry.format.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database entry has empty format",
                                     duct::ErrorSubsystem::Tooling);
        }
        const auto expectedArtifactId = duct::core::DeriveArtifactId(
            duct::core::ArtifactIdentityInput{.assetId = entry.assetId,
                                              .sourceContentHash = entry.sourceContentHash,
                                              .importerProfile = entry.importerProfile,
                                              .subassetKey = entry.subassetKey,
                                              .platform = entry.platform,
                                              .format = entry.format});
        if (entry.artifactId != expectedArtifactId) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Asset database entry artifactId does not match identity fields",
                duct::ErrorSubsystem::Tooling);
        }
        if (!ids.insert(entry.assetId).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database contains duplicate assetId",
                                     duct::ErrorSubsystem::Tooling);
        }
        if (!keys.insert(EntryKey(entry.sourcePath, entry.subassetKey)).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset database contains duplicate source/subasset key",
                                     duct::ErrorSubsystem::Tooling);
        }
    }

    return Result<void>::Ok();
}

[[nodiscard]] auto HexCrc32(std::uint32_t crc) -> std::string {
    std::ostringstream out;
    out << "crc32:" << std::hex << std::nouppercase << std::setw(8) << std::setfill('0') << crc;
    return out.str();
}

[[nodiscard]] auto JsonBytes(std::string_view text) -> std::vector<std::byte> {
    std::vector<std::byte> bytes(text.size());
    std::memcpy(bytes.data(), text.data(), text.size());
    return bytes;
}

[[nodiscard]] auto BuildSourceMetaPayload(const SourceMeta& meta) -> nlohmann::ordered_json {
    nlohmann::ordered_json payload;
    payload["metaVersion"] = kSourceMetaVersion;
    payload["assetId"] = duct::core::FormatGuid(meta.assetId);
    nlohmann::ordered_json subassets = nlohmann::ordered_json::object();

    std::map<std::string, duct::core::AssetId> sorted(meta.subassets.begin(), meta.subassets.end());
    for (const auto& [key, id] : sorted) {
        subassets[key] = duct::core::FormatGuid(id);
    }
    payload["subassets"] = std::move(subassets);
    return payload;
}

[[nodiscard]] auto SourceMetaChecksum(const SourceMeta& meta) -> std::string {
    const auto payloadText = BuildSourceMetaPayload(meta).dump();
    const auto payloadBytes = std::as_bytes(std::span{payloadText.data(), payloadText.size()});
    return HexCrc32(duct::core::Crc32(payloadBytes));
}

[[nodiscard]] auto ParseSourceMetaFromJson(std::span<const std::byte> bytes) -> Result<SourceMeta> {
    if (bytes.empty()) {
        return Result<SourceMeta>::Err(ErrorCode::InvalidData, "Source meta JSON is empty",
                                       duct::ErrorSubsystem::Tooling);
    }

    nlohmann::json json;
    try {
        json = nlohmann::json::parse(reinterpret_cast<const char*>(bytes.data()),
                                     reinterpret_cast<const char*>(bytes.data() + bytes.size()));
    } catch (const nlohmann::json::parse_error& e) {
        return Result<SourceMeta>::Err(ErrorCode::InvalidData,
                                       "Invalid source meta JSON: " + std::string(e.what()),
                                       duct::ErrorSubsystem::Tooling);
    }

    if (!json.is_object() || !json.contains("metaVersion") ||
        !json["metaVersion"].is_number_unsigned()) {
        return Result<SourceMeta>::Err(ErrorCode::InvalidData, "Unsupported source metaVersion",
                                       duct::ErrorSubsystem::Tooling);
    }
    if (json["metaVersion"].get<std::uint64_t>() != kSourceMetaVersion) {
        return Result<SourceMeta>::Err(ErrorCode::InvalidData, "Unsupported source metaVersion",
                                       duct::ErrorSubsystem::Tooling);
    }
    if (!json.contains("assetId") || !json["assetId"].is_string() || !json.contains("subassets") ||
        !json["subassets"].is_object() || !json.contains("checksum") ||
        !json["checksum"].is_string()) {
        return Result<SourceMeta>::Err(ErrorCode::InvalidData,
                                       "Source meta entry has invalid fields",
                                       duct::ErrorSubsystem::Tooling);
    }

    auto idResult = duct::core::ParseAssetId(json["assetId"].get<std::string>());
    if (idResult.IsErr()) {
        return Result<SourceMeta>::Err(std::move(idResult).TakeError());
    }

    SourceMeta meta;
    meta.assetId = std::move(idResult).Unwrap();
    if (meta.assetId.IsNull()) {
        return Result<SourceMeta>::Err(ErrorCode::InvalidData, "Source meta assetId is null",
                                       duct::ErrorSubsystem::Tooling);
    }

    for (auto it = json["subassets"].begin(); it != json["subassets"].end(); ++it) {
        if (!it.value().is_string() || !IsValidSubassetKey(it.key())) {
            return Result<SourceMeta>::Err(ErrorCode::InvalidData,
                                           "Source meta subasset entry is invalid",
                                           duct::ErrorSubsystem::Tooling);
        }
        auto subassetIdResult = duct::core::ParseAssetId(it.value().get<std::string>());
        if (subassetIdResult.IsErr()) {
            return Result<SourceMeta>::Err(std::move(subassetIdResult).TakeError());
        }
        auto subassetId = std::move(subassetIdResult).Unwrap();
        if (subassetId.IsNull()) {
            return Result<SourceMeta>::Err(ErrorCode::InvalidData,
                                           "Source meta subasset assetId is null",
                                           duct::ErrorSubsystem::Tooling);
        }
        meta.subassets.emplace(it.key(), subassetId);
    }

    if (json["checksum"].get<std::string>() != SourceMetaChecksum(meta)) {
        return Result<SourceMeta>::Err(ErrorCode::InvalidData, "Source meta checksum mismatch",
                                       duct::ErrorSubsystem::Tooling);
    }
    return Result<SourceMeta>::Ok(std::move(meta));
}

[[nodiscard]] auto ValidateNoDuplicateSidecarId(const std::filesystem::path& projectRoot,
                                                const std::filesystem::path& sourcePath,
                                                duct::core::AssetId assetId) -> Result<void> {
    std::error_code ec;
    const auto sourceMetaPath =
        std::filesystem::weakly_canonical(SourceMetaPathFor(sourcePath), ec);
    ec.clear();

    for (std::filesystem::recursive_directory_iterator it(projectRoot, ec), end; it != end;
         it.increment(ec)) {
        if (ec) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "Failed to scan source meta sidecars: " + ec.message(),
                                     duct::ErrorSubsystem::Tooling);
        }
        if (!it->is_regular_file(ec) || it->path().extension() != ".ductmeta") {
            continue;
        }
        const auto currentMetaPath = std::filesystem::weakly_canonical(it->path(), ec);
        if (!ec && currentMetaPath == sourceMetaPath) {
            continue;
        }
        ec.clear();

        auto metaSourcePath = it->path();
        metaSourcePath.replace_extension();
        auto metaResult = LoadSourceMeta(metaSourcePath);
        if (metaResult.IsErr()) {
            return Result<void>::Err(std::move(metaResult).TakeError());
        }
        const auto& meta = metaResult.Unwrap();
        if (meta.assetId == assetId) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Duplicate source meta assetId detected: " +
                                         SourceMetaPathFor(sourcePath).string() + " and " +
                                         it->path().string(),
                                     duct::ErrorSubsystem::Tooling);
        }
        for (const auto& [key, subassetId] : meta.subassets) {
            if (subassetId == assetId) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Duplicate source meta subasset assetId detected: " +
                                             SourceMetaPathFor(sourcePath).string() + " and " +
                                             it->path().string() + " key " + key,
                                         duct::ErrorSubsystem::Tooling);
            }
        }
    }
    return Result<void>::Ok();
}

} // namespace

auto SourceMetaPathFor(const std::filesystem::path& sourcePath) -> std::filesystem::path {
    auto metaPath = sourcePath;
    metaPath += ".ductmeta";
    return metaPath;
}

auto LoadSourceMeta(const std::filesystem::path& sourcePath) -> Result<SourceMeta> {
    auto bytesResult = ReadFileBytes(SourceMetaPathFor(sourcePath), "Source meta");
    if (bytesResult.IsErr()) {
        return Result<SourceMeta>::Err(std::move(bytesResult).TakeError());
    }
    return ParseSourceMetaFromJson(std::move(bytesResult).Unwrap());
}

auto WriteSourceMeta(const std::filesystem::path& sourcePath, const SourceMeta& meta)
    -> Result<void> {
    if (meta.assetId.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Source meta assetId must not be null",
                                 duct::ErrorSubsystem::Tooling);
    }
    nlohmann::ordered_json json = BuildSourceMetaPayload(meta);
    json["checksum"] = SourceMetaChecksum(meta);
    const auto text = json.dump(2);
    const auto bytes = JsonBytes(text);
    return WriteFileBytes(SourceMetaPathFor(sourcePath), bytes);
}

auto LoadOrCreateSourceMeta(const std::filesystem::path& sourcePath) -> Result<SourceMeta> {
    std::error_code ec;
    const bool exists = std::filesystem::exists(SourceMetaPathFor(sourcePath), ec);
    if (ec) {
        return Result<SourceMeta>::Err(ErrorCode::InvalidPath,
                                       "Failed to inspect source meta path: " + ec.message(),
                                       duct::ErrorSubsystem::Tooling);
    }
    if (exists) {
        return LoadSourceMeta(sourcePath);
    }

    SourceMeta meta;
    meta.assetId = duct::core::GenerateAssetIdV4();
    auto writeResult = WriteSourceMeta(sourcePath, meta);
    if (writeResult.IsErr()) {
        return Result<SourceMeta>::Err(std::move(writeResult).TakeError());
    }
    return Result<SourceMeta>::Ok(std::move(meta));
}

auto AssetDatabase::SetProjectRoot(std::filesystem::path projectRoot) -> Result<void> {
    auto normalizedRootResult = NormalizeProjectRoot(projectRoot);
    if (normalizedRootResult.IsErr()) {
        projectRoot_.clear();
        return Result<void>::Err(std::move(normalizedRootResult).TakeError());
    }
    projectRoot_ = std::move(normalizedRootResult).Unwrap();
    return Result<void>::Ok();
}

auto CreateAssetDatabase(std::filesystem::path projectRoot) -> Result<AssetDatabase> {
    AssetDatabase database;
    auto rootResult = database.SetProjectRoot(std::move(projectRoot));
    if (rootResult.IsErr()) {
        return Result<AssetDatabase>::Err(std::move(rootResult).TakeError());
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
                                                "Asset database project root is required",
                                                duct::ErrorSubsystem::Tooling);
    }
    if (kind == duct::resource::ManifestAssetKind::Unknown) {
        return Result<duct::core::AssetId>::Err(ErrorCode::InvalidData,
                                                "Asset database asset kind is unknown",
                                                duct::ErrorSubsystem::Tooling);
    }
    if (typeName.empty()) {
        return Result<duct::core::AssetId>::Err(ErrorCode::InvalidData,
                                                "Asset database typeName is empty",
                                                duct::ErrorSubsystem::Tooling);
    }
    auto typeHashResult = duct::resource::ResolveManifestAssetTypeHash(kind, typeName);
    if (typeHashResult.IsErr()) {
        return duct::PropagateError(std::move(typeHashResult).TakeError(), "Asset database ");
    }

    auto normalizedSourceResult = NormalizePathForDatabase(projectRoot_, sourcePath);
    if (normalizedSourceResult.IsErr()) {
        return Result<duct::core::AssetId>::Err(std::move(normalizedSourceResult).TakeError());
    }
    auto normalizedOutputResult = NormalizePathForDatabase(projectRoot_, latestOutputPath);
    if (normalizedOutputResult.IsErr()) {
        return Result<duct::core::AssetId>::Err(std::move(normalizedOutputResult).TakeError());
    }

    const auto absoluteSource = sourcePath.is_absolute() ? sourcePath : (projectRoot_ / sourcePath);
    auto metaResult = LoadOrCreateSourceMeta(absoluteSource);
    if (metaResult.IsErr()) {
        return Result<duct::core::AssetId>::Err(std::move(metaResult).TakeError());
    }
    auto meta = std::move(metaResult).Unwrap();

    const std::string subassetKey = SemanticSubassetKey(kind, slot);
    duct::core::AssetId assetId = meta.assetId;
    bool metaChanged = false;
    if (!subassetKey.empty()) {
        auto [it, inserted] = meta.subassets.emplace(subassetKey, duct::core::AssetId{});
        if (inserted || it->second.IsNull()) {
            it->second = duct::core::GenerateAssetIdV4();
            metaChanged = true;
        }
        assetId = it->second;
    }

    if (metaChanged) {
        auto writeMetaResult = WriteSourceMeta(absoluteSource, meta);
        if (writeMetaResult.IsErr()) {
            return Result<duct::core::AssetId>::Err(std::move(writeMetaResult).TakeError());
        }
    }

    auto duplicateResult = ValidateNoDuplicateSidecarId(projectRoot_, absoluteSource, assetId);
    if (duplicateResult.IsErr()) {
        return Result<duct::core::AssetId>::Err(std::move(duplicateResult).TakeError());
    }

    std::string normalizedSource = std::move(normalizedSourceResult).Unwrap();
    std::string normalizedOutput = std::move(normalizedOutputResult).Unwrap();

    for (auto& entry : entries_) {
        if (entry.assetId == assetId) {
            if (entry.subassetKey != subassetKey || entry.kind != kind || entry.slot != slot ||
                entry.typeName != typeName) {
                return Result<duct::core::AssetId>::Err(
                    ErrorCode::InvalidData,
                    "Asset database entry does not match source meta identity record",
                    duct::ErrorSubsystem::Tooling);
            }
            entry.sourcePath = std::move(normalizedSource);
            entry.latestOutputPath = std::move(normalizedOutput);
            return Result<duct::core::AssetId>::Ok(assetId);
        }
    }

    AssetDatabaseEntry entry;
    entry.assetId = assetId;
    entry.sourcePath = std::move(normalizedSource);
    entry.kind = kind;
    entry.slot = slot;
    entry.subassetKey = subassetKey;
    entry.typeName = std::move(typeName);
    entry.latestOutputPath = std::move(normalizedOutput);
    entries_.push_back(std::move(entry));
    return Result<duct::core::AssetId>::Ok(assetId);
}

auto AssetDatabase::RecordArtifact(duct::core::AssetId assetId,
                                   const duct::core::Sha256Digest& sourceContentHash,
                                   std::string importerProfile, std::string platform,
                                   std::string format,
                                   const std::filesystem::path& latestOutputPath)
    -> Result<duct::core::ArtifactId> {
    if (projectRoot_.empty()) {
        return Result<duct::core::ArtifactId>::Err(ErrorCode::InvalidPath,
                                                   "Asset database project root is required",
                                                   duct::ErrorSubsystem::Tooling);
    }
    if (assetId.IsNull()) {
        return Result<duct::core::ArtifactId>::Err(ErrorCode::InvalidData,
                                                   "Artifact assetId must not be null",
                                                   duct::ErrorSubsystem::Tooling);
    }
    if (importerProfile.empty()) {
        return Result<duct::core::ArtifactId>::Err(ErrorCode::InvalidData,
                                                   "Artifact importerProfile is empty",
                                                   duct::ErrorSubsystem::Tooling);
    }
    if (platform.empty()) {
        return Result<duct::core::ArtifactId>::Err(
            ErrorCode::InvalidData, "Artifact platform is empty", duct::ErrorSubsystem::Tooling);
    }
    if (format.empty()) {
        return Result<duct::core::ArtifactId>::Err(
            ErrorCode::InvalidData, "Artifact format is empty", duct::ErrorSubsystem::Tooling);
    }

    auto normalizedOutputResult = NormalizePathForDatabase(projectRoot_, latestOutputPath);
    if (normalizedOutputResult.IsErr()) {
        return Result<duct::core::ArtifactId>::Err(std::move(normalizedOutputResult).TakeError());
    }
    auto normalizedOutput = std::move(normalizedOutputResult).Unwrap();

    for (auto& entry : entries_) {
        if (entry.assetId != assetId) {
            continue;
        }

        const auto artifactId = duct::core::DeriveArtifactId(duct::core::ArtifactIdentityInput{
            .assetId = assetId,
            .sourceContentHash = sourceContentHash,
            .importerProfile = importerProfile,
            .subassetKey = entry.subassetKey,
            .platform = platform,
            .format = format,
        });

        entry.latestOutputPath = std::move(normalizedOutput);
        entry.artifactId = artifactId;
        entry.sourceContentHash = sourceContentHash;
        entry.importerProfile = std::move(importerProfile);
        entry.platform = std::move(platform);
        entry.format = std::move(format);
        return Result<duct::core::ArtifactId>::Ok(artifactId);
    }

    return Result<duct::core::ArtifactId>::Err(ErrorCode::InvalidData,
                                               "Artifact assetId is not present in database",
                                               duct::ErrorSubsystem::Tooling);
}

auto AssetDatabasePathForProject(const std::filesystem::path& projectRoot)
    -> std::filesystem::path {
    return projectRoot / std::filesystem::path(kAssetDatabaseDirectoryName) /
           std::filesystem::path(kAssetDatabaseFileName);
}

auto LoadOrCreateProjectAssetDatabase(const std::filesystem::path& projectRoot)
    -> Result<AssetDatabase> {
    if (projectRoot.empty()) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidPath,
                                          "Asset database project root is required",
                                          duct::ErrorSubsystem::Tooling);
    }

    auto normalizedRootResult = NormalizeProjectRoot(projectRoot);
    if (normalizedRootResult.IsErr()) {
        return Result<AssetDatabase>::Err(std::move(normalizedRootResult).TakeError());
    }
    auto normalizedRoot = std::move(normalizedRootResult).Unwrap();

    std::error_code ec;
    const bool isProjectDirectory = std::filesystem::is_directory(normalizedRoot, ec);
    if (ec) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidPath,
                                          "Failed to inspect asset database project root: " +
                                              ec.message(),
                                          duct::ErrorSubsystem::Tooling);
    }
    if (!isProjectDirectory) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidPath,
                                          "Asset database project root is not a directory: " +
                                              normalizedRoot.string(),
                                          duct::ErrorSubsystem::Tooling);
    }

    const auto path = AssetDatabasePathForProject(normalizedRoot);

    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
        return Result<AssetDatabase>::Err(ErrorCode::PlatformFailure,
                                          "Failed to create asset database directory: " +
                                              ec.message(),
                                          duct::ErrorSubsystem::Tooling);
    }

    const bool exists = std::filesystem::exists(path, ec);
    if (ec) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidPath,
                                          "Failed to inspect asset database path: " + ec.message(),
                                          duct::ErrorSubsystem::Tooling);
    }
    if (!exists) {
        return CreateAssetDatabase(std::move(normalizedRoot));
    }

    auto bytesResult = ReadFileBytes(path, "Asset database");
    if (bytesResult.IsErr()) {
        return Result<AssetDatabase>::Err(std::move(bytesResult).TakeError());
    }
    auto parseResult = ParseAssetDatabaseFromJson(std::move(bytesResult).Unwrap());
    if (parseResult.IsErr()) {
        return parseResult;
    }
    auto database = std::move(parseResult).Unwrap();
    auto rootResult = database.SetProjectRoot(std::move(normalizedRoot));
    if (rootResult.IsErr()) {
        return Result<AssetDatabase>::Err(std::move(rootResult).TakeError());
    }
    return Result<AssetDatabase>::Ok(std::move(database));
}

auto ParseAssetDatabaseFromJson(std::span<const std::byte> bytes) -> Result<AssetDatabase> {
    if (bytes.empty()) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidData, "Asset database JSON is empty",
                                          duct::ErrorSubsystem::Tooling);
    }

    nlohmann::json json;
    try {
        json = nlohmann::json::parse(reinterpret_cast<const char*>(bytes.data()),
                                     reinterpret_cast<const char*>(bytes.data() + bytes.size()));
    } catch (const nlohmann::json::parse_error& e) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                          "Invalid asset database JSON: " + std::string(e.what()),
                                          duct::ErrorSubsystem::Tooling);
    }

    if (!json.is_object() || !json.contains("schemaVersion") ||
        !json["schemaVersion"].is_number_unsigned()) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                          "Unsupported asset database schemaVersion",
                                          duct::ErrorSubsystem::Tooling);
    }
    const auto schemaVersion = json["schemaVersion"].get<std::uint64_t>();
    if (schemaVersion != kAssetDatabaseSchemaVersion) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                          "Unsupported asset database schemaVersion",
                                          duct::ErrorSubsystem::Tooling);
    }
    if (!json.contains("assets") || !json["assets"].is_array()) {
        return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                          "Asset database assets must be an array",
                                          duct::ErrorSubsystem::Tooling);
    }

    std::vector<AssetDatabaseEntry> entries;
    for (const auto& item : json["assets"]) {
        if (!item.is_object() || !item.contains("assetId") || !item["assetId"].is_string() ||
            !item.contains("sourcePath") || !item["sourcePath"].is_string() ||
            !item.contains("kind") || !item["kind"].is_string() || !item.contains("slot") ||
            !item["slot"].is_number_unsigned() || !item.contains("subassetKey") ||
            !item["subassetKey"].is_string() || !item.contains("typeName") ||
            !item["typeName"].is_string() || !item.contains("latestOutputPath") ||
            !item["latestOutputPath"].is_string() || !item.contains("artifactId") ||
            !item["artifactId"].is_string() || !item.contains("sourceContentHash") ||
            !item["sourceContentHash"].is_string() || !item.contains("importerProfile") ||
            !item["importerProfile"].is_string() || !item.contains("platform") ||
            !item["platform"].is_string() || !item.contains("format") ||
            !item["format"].is_string()) {
            return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                              "Asset database entry has invalid fields",
                                              duct::ErrorSubsystem::Tooling);
        }

        auto idResult = duct::core::ParseAssetId(item["assetId"].get<std::string>());
        if (idResult.IsErr()) {
            return Result<AssetDatabase>::Err(std::move(idResult).TakeError());
        }
        auto kindResult = ParseAssetDatabaseKind(item["kind"].get<std::string>());
        if (kindResult.IsErr()) {
            return Result<AssetDatabase>::Err(std::move(kindResult).TakeError());
        }
        auto artifactIdResult = duct::core::ParseArtifactId(item["artifactId"].get<std::string>());
        if (artifactIdResult.IsErr()) {
            return Result<AssetDatabase>::Err(std::move(artifactIdResult).TakeError());
        }
        auto sourceContentHashResult =
            duct::core::ParseSha256Hex(item["sourceContentHash"].get<std::string>());
        if (sourceContentHashResult.IsErr()) {
            return Result<AssetDatabase>::Err(std::move(sourceContentHashResult).TakeError());
        }
        const auto slotValue = item["slot"].get<std::uint64_t>();
        if (slotValue > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
            return Result<AssetDatabase>::Err(ErrorCode::InvalidData,
                                              "Asset database slot exceeds uint32 range",
                                              duct::ErrorSubsystem::Tooling);
        }

        AssetDatabaseEntry entry;
        entry.assetId = std::move(idResult).Unwrap();
        entry.sourcePath = item["sourcePath"].get<std::string>();
        entry.kind = std::move(kindResult).Unwrap();
        entry.slot = static_cast<std::uint32_t>(slotValue);
        entry.subassetKey = item["subassetKey"].get<std::string>();
        entry.typeName = item["typeName"].get<std::string>();
        entry.latestOutputPath = item["latestOutputPath"].get<std::string>();
        entry.artifactId = std::move(artifactIdResult).Unwrap();
        entry.sourceContentHash = std::move(sourceContentHashResult).Unwrap();
        entry.importerProfile = item["importerProfile"].get<std::string>();
        entry.platform = item["platform"].get<std::string>();
        entry.format = item["format"].get<std::string>();
        entries.push_back(std::move(entry));
    }

    auto validationResult = ValidateEntries(entries);
    if (validationResult.IsErr()) {
        return Result<AssetDatabase>::Err(std::move(validationResult).TakeError());
    }

    AssetDatabase database;
    database.SetEntries(std::move(entries));
    return Result<AssetDatabase>::Ok(std::move(database));
}

auto WriteAssetDatabaseToJson(const AssetDatabase& database) -> Result<std::vector<std::byte>> {
    auto validationResult = ValidateEntries(database.GetEntries());
    if (validationResult.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(validationResult).TakeError());
    }

    nlohmann::ordered_json json;
    json["schemaVersion"] = kAssetDatabaseSchemaVersion;
    json["assets"] = nlohmann::ordered_json::array();

    for (const auto& entry : database.GetEntries()) {
        nlohmann::ordered_json item;
        item["assetId"] = duct::core::FormatGuid(entry.assetId);
        item["sourcePath"] = entry.sourcePath;
        item["kind"] = std::string(AssetDatabaseKindName(entry.kind));
        item["slot"] = entry.slot;
        item["subassetKey"] = entry.subassetKey;
        item["typeName"] = entry.typeName;
        item["latestOutputPath"] = entry.latestOutputPath;
        item["artifactId"] = duct::core::FormatGuid(entry.artifactId);
        item["sourceContentHash"] = duct::core::FormatSha256Hex(entry.sourceContentHash);
        item["importerProfile"] = entry.importerProfile;
        item["platform"] = entry.platform;
        item["format"] = entry.format;
        json["assets"].push_back(std::move(item));
    }

    return Result<std::vector<std::byte>>::Ok(JsonBytes(json.dump(2)));
}

} // namespace duct::asset_database
