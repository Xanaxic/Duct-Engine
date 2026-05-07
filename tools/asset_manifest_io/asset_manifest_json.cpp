// asset_manifest_json.cpp - Manifest JSON parse/write using nlohmann-json.
// THIS IS THE ONLY FILE in the repo allowed to include <nlohmann/json.hpp>.

#include "tools/asset_manifest_io/asset_manifest_json.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"

#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace duct::asset_manifest_io {

namespace {

// --- AssetId hex helpers ---

[[nodiscard]] auto HexDigitValue(char c) noexcept -> int {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

[[nodiscard]] auto ParseAssetIdHex(std::string_view hex) -> duct::Result<duct::core::AssetId> {
    if (hex.size() != 32) {
        return duct::Result<duct::core::AssetId>::Err(duct::ErrorCode::InvalidData,
                                                      "AssetId must be 32 hex characters");
    }
    std::uint64_t hi = 0;
    std::uint64_t lo = 0;
    for (std::size_t i = 0; i < 16; ++i) {
        int val = HexDigitValue(hex[i]);
        if (val < 0) {
            return duct::Result<duct::core::AssetId>::Err(duct::ErrorCode::InvalidData,
                                                          "AssetId contains non-hex character");
        }
        hi = (hi << 4) | static_cast<std::uint64_t>(val);
    }
    for (std::size_t i = 16; i < 32; ++i) {
        int val = HexDigitValue(hex[i]);
        if (val < 0) {
            return duct::Result<duct::core::AssetId>::Err(duct::ErrorCode::InvalidData,
                                                          "AssetId contains non-hex character");
        }
        lo = (lo << 4) | static_cast<std::uint64_t>(val);
    }
    return duct::Result<duct::core::AssetId>::Ok(duct::core::AssetId{hi, lo});
}

[[nodiscard]] auto FormatAssetIdHex(duct::core::AssetId id) -> std::string {
    std::string result(32, '0');
    const char kHexChars[] = "0123456789ABCDEF";
    for (int i = 15; i >= 0; --i) {
        result[static_cast<std::size_t>(15 - i)] = kHexChars[(id.hi >> (i * 4)) & 0xF];
    }
    for (int i = 15; i >= 0; --i) {
        result[static_cast<std::size_t>(31 - i)] = kHexChars[(id.lo >> (i * 4)) & 0xF];
    }
    return result;
}

// --- JSON field parsing helpers ---

[[nodiscard]] auto ParseJsonAssetEntry(const nlohmann::json& jEntry, std::size_t index)
    -> duct::Result<duct::resource::ManifestEntry> {
    duct::resource::ManifestEntry entry;
    auto prefix = "Asset entry " + std::to_string(index) + ": ";

    // assetId
    if (!jEntry.contains("assetId") || !jEntry["assetId"].is_string()) {
        return duct::Result<duct::resource::ManifestEntry>::Err(
            duct::ErrorCode::InvalidData, prefix + "missing or invalid assetId");
    }
    auto assetIdResult = ParseAssetIdHex(jEntry["assetId"].get<std::string>());
    if (assetIdResult.IsErr()) {
        return duct::Result<duct::resource::ManifestEntry>::Err(
            assetIdResult.GetError(), prefix + std::string(assetIdResult.GetMessage()));
    }
    entry.assetId = std::move(assetIdResult).Unwrap();

    // typeName
    if (!jEntry.contains("typeName") || !jEntry["typeName"].is_string()) {
        return duct::Result<duct::resource::ManifestEntry>::Err(
            duct::ErrorCode::InvalidData, prefix + "typeName must be non-empty");
    }
    entry.typeName = jEntry["typeName"].get<std::string>();

    // path
    if (!jEntry.contains("path") || !jEntry["path"].is_string()) {
        return duct::Result<duct::resource::ManifestEntry>::Err(duct::ErrorCode::InvalidData,
                                                                prefix + "path must be non-empty");
    }
    entry.path = jEntry["path"].get<std::string>();

    // kind
    if (!jEntry.contains("kind") || !jEntry["kind"].is_string()) {
        return duct::Result<duct::resource::ManifestEntry>::Err(duct::ErrorCode::InvalidData,
                                                                prefix + "unknown kind ''");
    }
    auto kindResult = duct::resource::ParseManifestAssetKind(jEntry["kind"].get<std::string>());
    if (kindResult.IsErr()) {
        return duct::Result<duct::resource::ManifestEntry>::Err(
            kindResult.GetError(), prefix + std::string(kindResult.GetMessage()));
    }
    entry.kind = std::move(kindResult).Unwrap();

    // slot
    if (!jEntry.contains("slot")) {
        return duct::Result<duct::resource::ManifestEntry>::Err(duct::ErrorCode::InvalidData,
                                                                prefix + "missing or invalid slot");
    }
    const auto& jSlot = jEntry["slot"];
    if (!jSlot.is_number_unsigned()) {
        return duct::Result<duct::resource::ManifestEntry>::Err(duct::ErrorCode::InvalidData,
                                                                prefix + "missing or invalid slot");
    }
    std::uint64_t slotVal = jSlot.get<std::uint64_t>();
    if (slotVal > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
        return duct::Result<duct::resource::ManifestEntry>::Err(duct::ErrorCode::InvalidData,
                                                                prefix + "missing or invalid slot");
    }
    entry.slot = static_cast<std::uint32_t>(slotVal);

    return duct::Result<duct::resource::ManifestEntry>::Ok(std::move(entry));
}

[[nodiscard]] auto ParseJsonDependency(const nlohmann::json& jDep, std::size_t index)
    -> duct::Result<duct::resource::ManifestDependency> {
    duct::resource::ManifestDependency dep;
    auto prefix = "Dependency entry " + std::to_string(index) + ": ";

    // fromAssetId
    if (!jDep.contains("fromAssetId") || !jDep["fromAssetId"].is_string()) {
        return duct::Result<duct::resource::ManifestDependency>::Err(
            duct::ErrorCode::InvalidData, prefix + "missing or invalid assetId");
    }
    auto fromResult = ParseAssetIdHex(jDep["fromAssetId"].get<std::string>());
    if (fromResult.IsErr()) {
        return duct::Result<duct::resource::ManifestDependency>::Err(
            fromResult.GetError(), prefix + std::string(fromResult.GetMessage()));
    }
    dep.fromAssetId = std::move(fromResult).Unwrap();

    // toAssetId
    if (!jDep.contains("toAssetId") || !jDep["toAssetId"].is_string()) {
        return duct::Result<duct::resource::ManifestDependency>::Err(
            duct::ErrorCode::InvalidData, prefix + "missing or invalid assetId");
    }
    auto toResult = ParseAssetIdHex(jDep["toAssetId"].get<std::string>());
    if (toResult.IsErr()) {
        return duct::Result<duct::resource::ManifestDependency>::Err(
            toResult.GetError(), prefix + std::string(toResult.GetMessage()));
    }
    dep.toAssetId = std::move(toResult).Unwrap();

    // usage
    if (!jDep.contains("usage") || !jDep["usage"].is_string()) {
        return duct::Result<duct::resource::ManifestDependency>::Err(
            duct::ErrorCode::InvalidData, prefix + "unsupported usage ''");
    }
    auto usageResult =
        duct::resource::ParseManifestDependencyUsage(jDep["usage"].get<std::string>());
    if (usageResult.IsErr()) {
        return duct::Result<duct::resource::ManifestDependency>::Err(
            usageResult.GetError(), prefix + std::string(usageResult.GetMessage()));
    }
    dep.usage = std::move(usageResult).Unwrap();

    return duct::Result<duct::resource::ManifestDependency>::Ok(std::move(dep));
}

} // namespace

auto ParseManifestFromJson(std::span<const std::byte> jsonData)
    -> duct::Result<duct::resource::AssetManifest> {
    if (jsonData.empty()) {
        return duct::Result<duct::resource::AssetManifest>::Err(duct::ErrorCode::InvalidData,
                                                                "Manifest JSON must not be empty");
    }

    nlohmann::json j;
    try {
        j = nlohmann::json::parse(reinterpret_cast<const char*>(jsonData.data()),
                                  reinterpret_cast<const char*>(jsonData.data()) + jsonData.size(),
                                  /*callback=*/nullptr,
                                  /*allow_exceptions=*/true,
                                  /*ignore_comments=*/false);
    } catch (const nlohmann::json::parse_error& e) {
        return duct::Result<duct::resource::AssetManifest>::Err(
            duct::ErrorCode::InvalidData, "Manifest is not valid JSON: " + std::string(e.what()));
    }

    duct::resource::AssetManifest manifest;

    // manifestVersion
    if (!j.contains("manifestVersion") || !j["manifestVersion"].is_number_unsigned()) {
        return duct::Result<duct::resource::AssetManifest>::Err(
            duct::ErrorCode::InvalidData, "Missing or invalid manifest version");
    }
    std::uint64_t versionVal = j["manifestVersion"].get<std::uint64_t>();
    if (versionVal > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
        return duct::Result<duct::resource::AssetManifest>::Err(
            duct::ErrorCode::InvalidData, "Missing or invalid manifest version");
    }
    manifest.manifestVersion = static_cast<std::uint32_t>(versionVal);

    // rootMeshAssetId
    if (!j.contains("rootMeshAssetId") || !j["rootMeshAssetId"].is_string()) {
        return duct::Result<duct::resource::AssetManifest>::Err(
            duct::ErrorCode::InvalidData, "Missing or invalid rootMeshAssetId");
    }
    auto rootIdResult = ParseAssetIdHex(j["rootMeshAssetId"].get<std::string>());
    if (rootIdResult.IsErr()) {
        return duct::Result<duct::resource::AssetManifest>::Err(
            rootIdResult.GetError(), std::string(rootIdResult.GetMessage()));
    }
    manifest.rootMeshAssetId = std::move(rootIdResult).Unwrap();

    // assets
    if (!j.contains("assets") || !j["assets"].is_array()) {
        return duct::Result<duct::resource::AssetManifest>::Err(duct::ErrorCode::InvalidData,
                                                                "Missing or invalid assets array");
    }
    const auto& jAssets = j["assets"];
    for (std::size_t i = 0; i < jAssets.size(); ++i) {
        auto entryResult = ParseJsonAssetEntry(jAssets[i], i);
        if (entryResult.IsErr()) {
            return duct::Result<duct::resource::AssetManifest>::Err(
                entryResult.GetError(), std::string(entryResult.GetMessage()));
        }
        manifest.assets.push_back(std::move(entryResult).Unwrap());
    }

    // dependencies (optional, defaults to empty)
    if (j.contains("dependencies")) {
        if (!j["dependencies"].is_null()) {
            if (!j["dependencies"].is_array()) {
                return duct::Result<duct::resource::AssetManifest>::Err(
                    duct::ErrorCode::InvalidData, "dependencies must be an array");
            }
            const auto& jDeps = j["dependencies"];
            for (std::size_t i = 0; i < jDeps.size(); ++i) {
                auto depResult = ParseJsonDependency(jDeps[i], i);
                if (depResult.IsErr()) {
                    return duct::Result<duct::resource::AssetManifest>::Err(
                        depResult.GetError(), std::string(depResult.GetMessage()));
                }
                manifest.dependencies.push_back(std::move(depResult).Unwrap());
            }
        }
    }

    // Validate the parsed manifest
    auto validationResult = duct::resource::ValidateAssetManifest(manifest);
    if (validationResult.IsErr()) {
        return duct::Result<duct::resource::AssetManifest>::Err(
            validationResult.GetError(), std::string(validationResult.GetMessage()));
    }

    return duct::Result<duct::resource::AssetManifest>::Ok(std::move(manifest));
}

auto WriteManifestToJson(const duct::resource::AssetManifest& manifest)
    -> duct::Result<std::vector<std::byte>> {
    // Validate before writing
    auto validationResult = duct::resource::ValidateAssetManifest(manifest);
    if (validationResult.IsErr()) {
        return duct::Result<std::vector<std::byte>>::Err(
            validationResult.GetError(), std::string(validationResult.GetMessage()));
    }

    nlohmann::ordered_json j;

    j["manifestVersion"] = manifest.manifestVersion;
    j["rootMeshAssetId"] = FormatAssetIdHex(manifest.rootMeshAssetId);

    auto& jAssets = j["assets"];
    jAssets = nlohmann::ordered_json::array();
    for (const auto& entry : manifest.assets) {
        nlohmann::ordered_json jEntry;
        jEntry["assetId"] = FormatAssetIdHex(entry.assetId);
        jEntry["typeName"] = entry.typeName;
        jEntry["path"] = entry.path;
        jEntry["kind"] = std::string(duct::resource::ManifestAssetKindName(entry.kind));
        jEntry["slot"] = entry.slot;
        jAssets.push_back(std::move(jEntry));
    }

    auto& jDeps = j["dependencies"];
    jDeps = nlohmann::ordered_json::array();
    for (const auto& dep : manifest.dependencies) {
        nlohmann::ordered_json jDep;
        jDep["fromAssetId"] = FormatAssetIdHex(dep.fromAssetId);
        jDep["toAssetId"] = FormatAssetIdHex(dep.toAssetId);
        jDep["usage"] = std::string(duct::resource::ManifestDependencyUsageName(dep.usage));
        jDeps.push_back(std::move(jDep));
    }

    std::string jsonStr = j.dump();
    std::vector<std::byte> result;
    result.resize(jsonStr.size());
    std::memcpy(result.data(), jsonStr.data(), jsonStr.size());
    return duct::Result<std::vector<std::byte>>::Ok(std::move(result));
}

namespace {

[[nodiscard]] auto NormalizeManifestVfsPath(std::string_view rawPath) -> std::string {
    std::string normalized;
    normalized.reserve(rawPath.size());

    for (char ch : rawPath) {
        if (ch == '\\') {
            normalized.push_back('/');
        } else {
            normalized.push_back(ch);
        }
    }

    // Ensure leading '/'
    if (normalized.empty() || normalized.front() != '/') {
        normalized.insert(normalized.begin(), '/');
    }

    // Collapse duplicate slashes
    std::size_t writePos = 1;
    for (std::size_t readPos = 1; readPos < normalized.size(); ++readPos) {
        if (normalized[readPos] == '/' && normalized[writePos - 1] == '/') {
            continue;
        }
        normalized[writePos++] = normalized[readPos];
    }
    normalized.resize(writePos);

    // Strip trailing slash unless path is just "/"
    if (normalized.size() > 1 && normalized.back() == '/') {
        normalized.pop_back();
    }

    return normalized;
}

[[nodiscard]] auto DeriveVirtualRootFromManifestPath(std::string_view normalizedPath) -> std::string {
    auto lastSlash = normalizedPath.rfind('/');
    if (lastSlash == std::string_view::npos || lastSlash == 0) {
        return "/";
    }
    return std::string(normalizedPath.substr(0, lastSlash));
}

} // namespace

auto LoadAndMountManifest(duct::io::VFS& vfs, duct::resource::AssetRegistry& registry,
                          std::string_view manifestVfsPath,
                          const duct::resource::ManifestMountDesc* overrideDesc)
    -> duct::Result<duct::resource::ManifestMountResult> {
    auto normalizedPath = NormalizeManifestVfsPath(manifestVfsPath);

    if (!normalizedPath.ends_with(".ductmanifest")) {
        return duct::Result<duct::resource::ManifestMountResult>::Err(
            duct::ErrorCode::InvalidPath,
            "Manifest path must end with .ductmanifest: " + normalizedPath);
    }

    auto readResult = vfs.ReadBinary(normalizedPath);
    if (readResult.IsErr()) {
        return duct::Result<duct::resource::ManifestMountResult>::Err(
            readResult.GetError(), std::string(readResult.GetMessage()));
    }

    auto parseResult =
        duct::asset_manifest_io::ParseManifestFromJson(std::move(readResult).Unwrap());
    if (parseResult.IsErr()) {
        return duct::Result<duct::resource::ManifestMountResult>::Err(
            parseResult.GetError(), std::string(parseResult.GetMessage()));
    }
    auto manifest = std::move(parseResult).Unwrap();

    duct::resource::ManifestMountDesc desc;

    if (overrideDesc != nullptr && !overrideDesc->virtualRoot.empty()) {
        desc.virtualRoot = overrideDesc->virtualRoot;
        desc.allowIdempotent = overrideDesc->allowIdempotent;
    } else {
        desc.virtualRoot = DeriveVirtualRootFromManifestPath(normalizedPath);
        desc.allowIdempotent =
            (overrideDesc != nullptr) ? overrideDesc->allowIdempotent : true;
    }

    return duct::resource::MountAssetManifest(manifest, registry, desc);
}

} // namespace duct::asset_manifest_io
