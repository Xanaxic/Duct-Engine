// asset_manifest_json.cpp - Manifest JSON parse/write using nlohmann-json.
// nlohmann-json stays in tool-side implementation files; runtime targets do not link it.

#include "tools/asset_manifest_io/asset_manifest_json.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/resource/asset_manifest.h"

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

// --- JSON field parsing helpers ---

[[nodiscard]] auto ParseJsonAssetEntry(const nlohmann::json& jEntry, std::size_t index,
                                       std::uint32_t manifestVersion)
    -> duct::Result<duct::resource::ManifestEntry> {
    duct::resource::ManifestEntry entry;
    auto prefix = "Asset entry " + std::to_string(index) + ": ";

    // assetId
    if (!jEntry.contains("assetId") || !jEntry["assetId"].is_string()) {
        return duct::Result<duct::resource::ManifestEntry>::Err(
            duct::ErrorCode::InvalidData, prefix + "missing or invalid assetId");
    }
    auto assetIdResult = duct::core::ParseAssetId(jEntry["assetId"].get<std::string>());
    if (assetIdResult.IsErr()) {
        return duct::Result<duct::resource::ManifestEntry>::Err(
            assetIdResult.GetError(), prefix + std::string(assetIdResult.GetMessage()));
    }
    entry.assetId = std::move(assetIdResult).Unwrap();

    if (manifestVersion >= 3U) {
        if (!jEntry.contains("artifactId") || !jEntry["artifactId"].is_string()) {
            return duct::Result<duct::resource::ManifestEntry>::Err(
                duct::ErrorCode::InvalidData, prefix + "missing or invalid artifactId");
        }
        auto artifactIdResult =
            duct::core::ParseArtifactId(jEntry["artifactId"].get<std::string>());
        if (artifactIdResult.IsErr()) {
            return duct::Result<duct::resource::ManifestEntry>::Err(
                artifactIdResult.GetError(), prefix + std::string(artifactIdResult.GetMessage()));
        }
        entry.artifactId = std::move(artifactIdResult).Unwrap();
    } else if (jEntry.contains("artifactId") && jEntry["artifactId"].is_string()) {
        auto artifactIdResult =
            duct::core::ParseArtifactId(jEntry["artifactId"].get<std::string>());
        if (artifactIdResult.IsErr()) {
            return duct::Result<duct::resource::ManifestEntry>::Err(
                artifactIdResult.GetError(), prefix + std::string(artifactIdResult.GetMessage()));
        }
        entry.artifactId = std::move(artifactIdResult).Unwrap();
    }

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
                                                                prefix + "missing or invalid kind");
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
            duct::ErrorCode::InvalidData, prefix + "missing or invalid fromAssetId");
    }
    auto fromResult = duct::core::ParseAssetId(jDep["fromAssetId"].get<std::string>());
    if (fromResult.IsErr()) {
        return duct::Result<duct::resource::ManifestDependency>::Err(
            fromResult.GetError(), prefix + std::string(fromResult.GetMessage()));
    }
    dep.fromAssetId = std::move(fromResult).Unwrap();

    // toAssetId
    if (!jDep.contains("toAssetId") || !jDep["toAssetId"].is_string()) {
        return duct::Result<duct::resource::ManifestDependency>::Err(
            duct::ErrorCode::InvalidData, prefix + "missing or invalid toAssetId");
    }
    auto toResult = duct::core::ParseAssetId(jDep["toAssetId"].get<std::string>());
    if (toResult.IsErr()) {
        return duct::Result<duct::resource::ManifestDependency>::Err(
            toResult.GetError(), prefix + std::string(toResult.GetMessage()));
    }
    dep.toAssetId = std::move(toResult).Unwrap();

    // usage
    if (!jDep.contains("usage") || !jDep["usage"].is_string()) {
        return duct::Result<duct::resource::ManifestDependency>::Err(
            duct::ErrorCode::InvalidData, prefix + "missing or invalid usage");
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
    if (manifest.manifestVersion != 2U && manifest.manifestVersion != 3U) {
        return duct::Result<duct::resource::AssetManifest>::Err(
            duct::ErrorCode::InvalidData,
            "Unsupported manifest version: " + std::to_string(manifest.manifestVersion));
    }

    // rootMeshAssetId
    if (!j.contains("rootMeshAssetId") || !j["rootMeshAssetId"].is_string()) {
        return duct::Result<duct::resource::AssetManifest>::Err(
            duct::ErrorCode::InvalidData, "Missing or invalid rootMeshAssetId");
    }
    auto rootIdResult = duct::core::ParseAssetId(j["rootMeshAssetId"].get<std::string>());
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
        auto entryResult = ParseJsonAssetEntry(jAssets[i], i, manifest.manifestVersion);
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
    j["rootMeshAssetId"] = duct::core::FormatGuid(manifest.rootMeshAssetId);

    auto& jAssets = j["assets"];
    jAssets = nlohmann::ordered_json::array();
    for (const auto& entry : manifest.assets) {
        nlohmann::ordered_json jEntry;
        jEntry["assetId"] = duct::core::FormatGuid(entry.assetId);
        if (manifest.manifestVersion >= 3U || !entry.artifactId.IsNull()) {
            jEntry["artifactId"] = duct::core::FormatGuid(entry.artifactId);
        }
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
        jDep["fromAssetId"] = duct::core::FormatGuid(dep.fromAssetId);
        jDep["toAssetId"] = duct::core::FormatGuid(dep.toAssetId);
        jDep["usage"] = std::string(duct::resource::ManifestDependencyUsageName(dep.usage));
        jDeps.push_back(std::move(jDep));
    }

    std::string jsonStr = j.dump();
    std::vector<std::byte> result;
    result.resize(jsonStr.size());
    std::memcpy(result.data(), jsonStr.data(), jsonStr.size());
    return duct::Result<std::vector<std::byte>>::Ok(std::move(result));
}

} // namespace duct::asset_manifest_io
