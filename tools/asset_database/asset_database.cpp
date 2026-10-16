#include "tools/asset_database/asset_database.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/crc32.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"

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

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace duct::asset_database {

auto IsReservedWindowsDeviceName(std::string_view component) -> bool {
    const auto dot = component.find('.');
    auto stem = std::string(component.substr(0, dot));
    std::ranges::transform(stem, stem.begin(), [](unsigned char value) {
        return static_cast<char>(value >= 'a' && value <= 'z' ? value - 'a' + 'A' : value);
    });
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" || stem == "CONIN$" ||
        stem == "CONOUT$") {
        return true;
    }
    if (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
        stem[3] >= '1' && stem[3] <= '9') {
        return true;
    }
    return (stem.starts_with("COM") || stem.starts_with("LPT")) &&
           (stem.substr(3) == "\xC2\xB9" || stem.substr(3) == "\xC2\xB2" ||
            stem.substr(3) == "\xC2\xB3");
}

auto ComparePathTextHostCase(const std::filesystem::path& left, const std::filesystem::path& right)
    -> int {
#if defined(_WIN32)
    const auto leftText = left.generic_wstring();
    const auto rightText = right.generic_wstring();
    const int comparison =
        CompareStringOrdinal(leftText.c_str(), static_cast<int>(leftText.size()), rightText.c_str(),
                             static_cast<int>(rightText.size()), TRUE);
    if (comparison == CSTR_LESS_THAN) {
        return -1;
    }
    if (comparison == CSTR_GREATER_THAN) {
        return 1;
    }
    return 0;
#else
    return left.compare(right);
#endif
}

auto ValidateContentName(std::string_view name) -> Result<void> {
    const auto invalid = [](std::string message) {
        return Result<void>::Err(ErrorCode::InvalidPath, std::move(message),
                                 ErrorSubsystem::Tooling);
    };
    DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(name));
    (void)path;
    if (name.empty() || name == "." || name == ".." || name.back() == '.' || name.back() == ' ')
        return invalid("Content names cannot be empty or end with a dot or space");
    if (name.find_first_of("/\\<>:\"|?*") != std::string_view::npos ||
        std::ranges::any_of(name, [](unsigned char value) { return value < 32; }))
        return invalid("Content name contains a reserved character");
    if (IsReservedWindowsDeviceName(name.substr(0, name.find('.'))))
        return invalid("Content name is reserved by the filesystem");
    return Result<void>::Ok();
}

auto ContentNamesCollide(std::string_view left, std::string_view right) -> bool {
    auto leftPath = io::PathFromUtf8(left);
    auto rightPath = io::PathFromUtf8(right);
    if (leftPath.IsErr() || rightPath.IsErr())
        return left == right;
    return ComparePathTextHostCase(leftPath.Unwrap(), rightPath.Unwrap()) == 0;
}

namespace {

struct TextureKindDescriptor {
    duct::resource::ManifestAssetKind kind = duct::resource::ManifestAssetKind::Unknown;
    std::string_view kindName;
    std::string_view subassetPrefix;
};

constexpr std::array kTextureKindDescriptors{
    TextureKindDescriptor{duct::resource::ManifestAssetKind::BaseColorTexture, "albedo_texture",
                          "albedo"},
    TextureKindDescriptor{duct::resource::ManifestAssetKind::NormalTexture, "normal_texture",
                          "normal"},
    TextureKindDescriptor{duct::resource::ManifestAssetKind::MetallicRoughnessTexture,
                          "metallic_roughness_texture", "metallic_roughness"},
    TextureKindDescriptor{duct::resource::ManifestAssetKind::EmissiveTexture, "emissive_texture",
                          "emissive"},
    TextureKindDescriptor{duct::resource::ManifestAssetKind::OcclusionTexture, "occlusion_texture",
                          "occlusion"},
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
    case duct::resource::ManifestAssetKind::BaseColorTexture:
    case duct::resource::ManifestAssetKind::NormalTexture:
    case duct::resource::ManifestAssetKind::MetallicRoughnessTexture:
    case duct::resource::ManifestAssetKind::EmissiveTexture:
    case duct::resource::ManifestAssetKind::OcclusionTexture:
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
    case duct::resource::ManifestAssetKind::BaseColorTexture:
    case duct::resource::ManifestAssetKind::NormalTexture:
    case duct::resource::ManifestAssetKind::MetallicRoughnessTexture:
    case duct::resource::ManifestAssetKind::EmissiveTexture:
    case duct::resource::ManifestAssetKind::OcclusionTexture:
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

[[nodiscard]] auto BuildSourceMetaPayload(const SourceMeta& meta,
                                          std::uint32_t version = kSourceMetaVersion)
    -> nlohmann::ordered_json {
    nlohmann::ordered_json payload;
    payload["metaVersion"] = version;
    payload["assetId"] = duct::core::FormatGuid(meta.assetId);
    nlohmann::ordered_json subassets = nlohmann::ordered_json::object();

    std::map<std::string, duct::core::AssetId> sorted(meta.subassets.begin(), meta.subassets.end());
    for (const auto& [key, id] : sorted) {
        subassets[key] = duct::core::FormatGuid(id);
    }
    payload["subassets"] = std::move(subassets);
    if (version >= 2) {
        payload["imported"] = nullptr;
        if (meta.imported) {
            payload["imported"] = {{"importerProfile", meta.imported->importerProfile},
                                   {"inputFingerprints", meta.imported->inputFingerprints},
                                   {"materialSlots", meta.imported->materialSlots}};
        }
    }
    if (version >= 3) {
        payload["attachedFiles"] = meta.attachedFiles;
    }
    return payload;
}

[[nodiscard]] auto SourceMetaChecksum(const SourceMeta& meta,
                                      std::uint32_t version = kSourceMetaVersion) -> std::string {
    const auto payloadText = BuildSourceMetaPayload(meta, version).dump();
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
    const auto version = json["metaVersion"].get<std::uint64_t>();
    if (version < 1 || version > kSourceMetaVersion) {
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

    if (version >= 3) {
        try {
            meta.attachedFiles = json.at("attachedFiles").get<std::vector<std::string>>();
        } catch (const nlohmann::json::exception& error) {
            return Result<SourceMeta>::Err(ErrorCode::InvalidData,
                                           "Invalid attached files: " + std::string(error.what()),
                                           ErrorSubsystem::Tooling);
        }
        if (meta.attachedFiles.size() > 4096) {
            return Result<SourceMeta>::Err(ErrorCode::InvalidData,
                                           "Source has too many attached files",
                                           ErrorSubsystem::Tooling);
        }
        std::unordered_set<std::string> attached;
        for (const auto& locator : meta.attachedFiles) {
            DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(locator));
            DUCT_TRY_ASSIGN(auto normalized, io::PathToGenericUtf8(path.lexically_normal()));
            if (path.empty() || path.is_absolute() || path.has_root_name() ||
                std::ranges::any_of(path, [](const auto& part) { return part == ".."; }) ||
                normalized == "." || normalized != locator || !attached.insert(locator).second) {
                return Result<SourceMeta>::Err(ErrorCode::InvalidData,
                                               "Invalid attached file locator",
                                               ErrorSubsystem::Tooling);
            }
        }
    }
    if (version >= 2) {
        try {
            const auto& imported = json.at("imported");
            if (!imported.is_null()) {
                SourceImportRecord record;
                record.importerProfile = imported.at("importerProfile").get<std::string>();
                record.inputFingerprints =
                    imported.at("inputFingerprints").get<std::map<std::string, std::string>>();
                record.materialSlots = imported.at("materialSlots").get<std::vector<std::string>>();
                if (record.importerProfile.empty() || record.inputFingerprints.empty() ||
                    record.inputFingerprints.size() > 4096 || record.materialSlots.size() > 4096)
                    return Result<SourceMeta>::Err(ErrorCode::InvalidData,
                                                   "Invalid source import record",
                                                   ErrorSubsystem::Tooling);
                for (const auto& [path, hash] : record.inputFingerprints) {
                    auto decoded = io::PathFromUtf8(path);
                    if (decoded.IsErr())
                        return Result<SourceMeta>::Err(std::move(decoded).TakeError());
                    const auto relative = std::move(decoded).Unwrap();
                    if (relative.empty() || relative.is_absolute() || relative.has_root_name() ||
                        std::ranges::any_of(relative,
                                            [](const auto& part) { return part == ".."; }) ||
                        hash.size() != 64 || !std::ranges::all_of(hash, [](unsigned char c) {
                            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                        }))
                        return Result<SourceMeta>::Err(ErrorCode::InvalidData,
                                                       "Invalid source input fingerprint",
                                                       ErrorSubsystem::Tooling);
                }
                meta.imported = std::move(record);
            }
        } catch (const nlohmann::json::exception& error) {
            return Result<SourceMeta>::Err(ErrorCode::InvalidData,
                                           "Invalid source import record: " +
                                               std::string(error.what()),
                                           ErrorSubsystem::Tooling);
        }
    }
    if (json["checksum"].get<std::string>() !=
        SourceMetaChecksum(meta, static_cast<std::uint32_t>(version))) {
        return Result<SourceMeta>::Err(ErrorCode::InvalidData, "Source meta checksum mismatch",
                                       duct::ErrorSubsystem::Tooling);
    }
    return Result<SourceMeta>::Ok(std::move(meta));
}

} // namespace

auto IdentityIndex::Build(const std::filesystem::path& projectRoot) -> Result<IdentityIndex> {
    IdentityIndex index;
    std::error_code ec;
    std::filesystem::recursive_directory_iterator it(projectRoot, ec), end;
    if (ec)
        return Result<IdentityIndex>::Err(ErrorCode::InvalidPath, ec.message(),
                                          ErrorSubsystem::Tooling);
    const auto record = [&](core::AssetId id, const std::filesystem::path& sidecar) {
        auto [owner, inserted] = index.owners_.emplace(id, Owner{sidecar, {}});
        if (!inserted && owner->second.sidecar != sidecar && owner->second.duplicate.empty())
            owner->second.duplicate = sidecar;
    };
    while (it != end) {
        if (++index.visitedEntryCount_ > 100000)
            return Result<IdentityIndex>::Err(ErrorCode::PoolExhausted,
                                              "Identity scan exceeds entry limit",
                                              ErrorSubsystem::Tooling);
        const auto status = it->symlink_status(ec);
        if (ec || std::filesystem::is_symlink(status))
            return Result<IdentityIndex>::Err(
                ErrorCode::InvalidPath, "Identity scan cannot inspect a path or symbolic link",
                ErrorSubsystem::Tooling);
        if (std::filesystem::is_directory(status)) {
            if (it->path() == projectRoot / ".git" ||
                it->path() == projectRoot / ".duct/transactions")
                it.disable_recursion_pending();
        } else if (std::filesystem::is_regular_file(status) &&
                   it->path().extension() == ".ductmeta") {
            const auto currentMetaPath = std::filesystem::weakly_canonical(it->path(), ec);
            if (ec)
                return Result<IdentityIndex>::Err(ErrorCode::InvalidPath, ec.message(),
                                                  ErrorSubsystem::Tooling);
            const auto size = it->file_size(ec);
            if (ec || size > 1024 * 1024)
                return Result<IdentityIndex>::Err(ErrorCode::InvalidData,
                                                  "Identity sidecar exceeds scan byte limit",
                                                  ErrorSubsystem::Tooling);
            auto metaSource = it->path();
            metaSource.replace_extension();
            DUCT_TRY_ASSIGN(auto meta, LoadSourceMeta(metaSource));
            record(meta.assetId, currentMetaPath);
            for (const auto& [key, id] : meta.subassets) {
                (void)key;
                record(id, currentMetaPath);
            }
        }
        it.increment(ec);
        if (ec)
            return Result<IdentityIndex>::Err(ErrorCode::InvalidPath, ec.message(),
                                              ErrorSubsystem::Tooling);
    }
    return Result<IdentityIndex>::Ok(std::move(index));
}

auto IdentityIndex::Validate(const std::filesystem::path& sourcePath, core::AssetId assetId) const
    -> Result<void> {
    std::error_code ec;
    const auto sourceMetaPath =
        std::filesystem::weakly_canonical(SourceMetaPathFor(sourcePath), ec);
    if (ec)
        return Result<void>::Err(ErrorCode::InvalidPath, ec.message(), ErrorSubsystem::Tooling);
    const auto found = owners_.find(assetId);
    if (found == owners_.end())
        return Result<void>::Ok();
    const auto& owner = found->second;
    const auto conflicting = owner.sidecar != sourceMetaPath ? owner.sidecar : owner.duplicate;
    if (conflicting.empty())
        return Result<void>::Ok();
    return Result<void>::Err(ErrorCode::InvalidData,
                             "Duplicate asset identity in " + conflicting.string(),
                             ErrorSubsystem::Tooling);
}

auto ValidateIdentities(const std::filesystem::path& projectRoot,
                        std::span<const IdentityClaim> claims) -> Result<void> {
    DUCT_TRY_ASSIGN(auto index, IdentityIndex::Build(projectRoot));
    for (const auto& claim : claims)
        DUCT_TRY(index.Validate(claim.sourcePath, claim.assetId));
    return Result<void>::Ok();
}

auto ValidateIdentity(const std::filesystem::path& projectRoot,
                      const std::filesystem::path& sourcePath, core::AssetId assetId)
    -> Result<void> {
    const IdentityClaim claim{sourcePath, assetId};
    return ValidateIdentities(projectRoot, std::span<const IdentityClaim>(&claim, 1));
}

auto SourceMetaPathFor(const std::filesystem::path& sourcePath) -> std::filesystem::path {
    auto metaPath = sourcePath;
    metaPath += ".ductmeta";
    return metaPath;
}

auto LoadSourceMeta(const std::filesystem::path& sourcePath) -> Result<SourceMeta> {
    return ReadFileBytes(SourceMetaPathFor(sourcePath), "Source meta").AndThen([&](auto bytes) {
        return ParseSourceMetaFromJson(std::move(bytes));
    });
}

auto ParseSourceMeta(std::span<const std::byte> bytes) -> Result<SourceMeta> {
    return ParseSourceMetaFromJson(bytes);
}

auto SerializeSourceMeta(const SourceMeta& meta) -> Result<std::vector<std::byte>> {
    if (meta.assetId.IsNull()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Source meta assetId must not be null",
                                                   duct::ErrorSubsystem::Tooling);
    }
    nlohmann::ordered_json json = BuildSourceMetaPayload(meta);
    json["checksum"] = SourceMetaChecksum(meta);
    return Result<std::vector<std::byte>>::Ok(JsonBytes(json.dump(2)));
}

auto WriteSourceMeta(const std::filesystem::path& sourcePath, const SourceMeta& meta)
    -> Result<void> {
    return SerializeSourceMeta(meta).AndThen([&](auto bytes) {
        return io::WriteBinaryFileAtomic(SourceMetaPathFor(sourcePath), bytes, "WriteSourceMeta");
    });
}

auto AssetDatabase::RecordSourceImport(const std::filesystem::path& sourcePath,
                                       SourceImportRecord record,
                                       std::vector<std::string> attachedFiles) -> Result<void> {
    const auto absolute = sourcePath.is_absolute() ? sourcePath : projectRoot_ / sourcePath;
    auto prepared =
        std::ranges::find(sourceMetadataUpdates_, absolute, &PreparedSourceMetadata::sourcePath);
    if (prepared == sourceMetadataUpdates_.end()) {
        auto loaded = LoadSourceMeta(absolute);
        if (loaded.IsErr())
            return Result<void>::Err(std::move(loaded).TakeError());
        sourceMetadataUpdates_.push_back({absolute, std::move(loaded).Unwrap()});
        prepared = std::prev(sourceMetadataUpdates_.end());
    }
    auto metadata = prepared->metadata;
    metadata.imported = std::move(record);
    metadata.attachedFiles = std::move(attachedFiles);
    auto serialized = SerializeSourceMeta(metadata);
    if (serialized.IsErr())
        return Result<void>::Err(std::move(serialized).TakeError());
    auto validated = ParseSourceMetaFromJson(serialized.Unwrap());
    if (validated.IsErr())
        return Result<void>::Err(std::move(validated).TakeError());
    prepared->metadata = std::move(metadata);
    return Result<void>::Ok();
}

auto AssetDatabase::SetProjectRoot(std::filesystem::path projectRoot) -> Result<void> {
    identityIndex_.reset();
    auto normalizedRootResult = NormalizeProjectRoot(projectRoot);
    if (normalizedRootResult.IsErr()) {
        projectRoot_.clear();
        return Result<void>::Err(std::move(normalizedRootResult).TakeError());
    }
    projectRoot_ = std::move(normalizedRootResult).Unwrap();
    return Result<void>::Ok();
}

auto CreateDatabase(std::filesystem::path projectRoot) -> Result<AssetDatabase> {
    AssetDatabase database;
    auto rootResult = database.SetProjectRoot(std::move(projectRoot));
    if (rootResult.IsErr()) {
        return Result<AssetDatabase>::Err(std::move(rootResult).TakeError());
    }
    return Result<AssetDatabase>::Ok(std::move(database));
}

auto AssetDatabase::PrepareAsset(const std::filesystem::path& sourcePath,
                                 duct::resource::ManifestAssetKind kind, std::uint32_t slot,
                                 std::string typeName,
                                 const std::filesystem::path& latestOutputPath,
                                 const SourceMeta* sourceMetadata) -> Result<duct::core::AssetId> {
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
    std::error_code metaError;
    const bool metaExists = std::filesystem::exists(SourceMetaPathFor(absoluteSource), metaError);
    if (metaError) {
        return Result<duct::core::AssetId>::Err(
            ErrorCode::InvalidPath, "Cannot inspect source metadata: " + metaError.message(),
            duct::ErrorSubsystem::Tooling);
    }
    SourceMeta meta;
    const auto prepared = std::ranges::find(sourceMetadataUpdates_, absoluteSource,
                                            &PreparedSourceMetadata::sourcePath);
    if (prepared != sourceMetadataUpdates_.end()) {
        meta = prepared->metadata;
    } else if (metaExists) {
        auto loaded = LoadSourceMeta(absoluteSource);
        if (loaded.IsErr()) {
            return Result<duct::core::AssetId>::Err(std::move(loaded).TakeError());
        }
        meta = std::move(loaded).Unwrap();
    } else if (sourceMetadata != nullptr) {
        meta = *sourceMetadata;
    } else {
        meta.assetId = duct::core::GenerateAssetIdV4();
    }

    const std::string subassetKey = SemanticSubassetKey(kind, slot);
    duct::core::AssetId assetId = meta.assetId;
    bool metaChanged = !metaExists;
    if (!subassetKey.empty()) {
        auto [it, inserted] = meta.subassets.emplace(subassetKey, duct::core::AssetId{});
        if (inserted || it->second.IsNull()) {
            it->second = duct::core::GenerateAssetIdV4();
            metaChanged = true;
        }
        assetId = it->second;
    }

    const auto prepareMeta = [&]() {
        if (!metaChanged)
            return;
        if (prepared != sourceMetadataUpdates_.end()) {
            prepared->metadata = std::move(meta);
        } else {
            sourceMetadataUpdates_.push_back({absoluteSource, std::move(meta)});
        }
    };

    if (!identityIndex_.has_value()) {
        auto built = IdentityIndex::Build(projectRoot_);
        if (built.IsErr()) {
            return Result<duct::core::AssetId>::Err(std::move(built).TakeError());
        }
        identityIndex_ = std::move(built).Unwrap();
    }
    auto duplicateResult = identityIndex_->Validate(absoluteSource, assetId);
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
            prepareMeta();
            entry.sourcePath = std::move(normalizedSource);
            entry.latestOutputPath = std::move(normalizedOutput);
            return Result<duct::core::AssetId>::Ok(assetId);
        }
    }

    prepareMeta();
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

auto PathForProject(const std::filesystem::path& projectRoot) -> std::filesystem::path {
    return projectRoot / std::filesystem::path(kAssetDatabaseDirectoryName) /
           std::filesystem::path(kAssetDatabaseFileName);
}

auto LoadOrCreateDatabase(const std::filesystem::path& projectRoot) -> Result<AssetDatabase> {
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

    const auto path = PathForProject(normalizedRoot);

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
        return CreateDatabase(std::move(normalizedRoot));
    }

    auto bytesResult = ReadFileBytes(path, "Asset database");
    if (bytesResult.IsErr()) {
        return Result<AssetDatabase>::Err(std::move(bytesResult).TakeError());
    }
    auto parseResult = ParseDatabaseFromJson(std::move(bytesResult).Unwrap());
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

auto ParseDatabaseFromJson(std::span<const std::byte> bytes) -> Result<AssetDatabase> {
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

auto WriteDatabaseToJson(const AssetDatabase& database) -> Result<std::vector<std::byte>> {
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
