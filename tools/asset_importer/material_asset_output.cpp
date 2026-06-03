#include "tools/asset_importer/material_asset_output.h"

#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tools/asset_importer/texture_decode.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <string>
#include <unordered_map>
#include <utility>

namespace duct::asset_importer {

namespace {

[[nodiscard]] auto ArtifactFormatName(duct::resource::ManifestAssetKind kind)
    -> std::string_view {
    switch (kind) {
    case duct::resource::ManifestAssetKind::Mesh:
        return "ductmesh.v1";
    case duct::resource::ManifestAssetKind::Material:
        return "ductmaterial.v1";
    case duct::resource::ManifestAssetKind::AlbedoTexture:
        return "ducttexture.v1";
    case duct::resource::ManifestAssetKind::Unknown:
        break;
    }
    return "unknown";
}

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

// Percent-decode a URI string. Invalid/incomplete escapes return error.
[[nodiscard]] auto PercentDecode(std::string_view input) -> Result<std::string> {
    std::string result;
    result.reserve(input.size());

    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '%') {
            if (i + 2 >= input.size()) {
                return Result<std::string>::Err(ErrorCode::InvalidData,
                                                "Incomplete percent-encoding in URI: " +
                                                    std::string(input));
            }
            int hi = HexDigitValue(input[i + 1]);
            int lo = HexDigitValue(input[i + 2]);
            if (hi < 0 || lo < 0) {
                return Result<std::string>::Err(ErrorCode::InvalidData,
                                                "Invalid percent-encoding in URI: " +
                                                    std::string(input));
            }
            result.push_back(static_cast<char>((hi << 4) | lo));
            i += 2;
        } else {
            result.push_back(input[i]);
        }
    }
    return Result<std::string>::Ok(std::move(result));
}

[[nodiscard]] auto HasUriScheme(std::string_view uri) noexcept -> bool {
    for (char c : uri) {
        if (c == ':') {
            return true;
        }
        if (c == '/' || c == '\\') {
            return false;
        }
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '-' || c == '.')) {
            return false;
        }
    }
    return false;
}

[[nodiscard]] auto ContainsParentTraversal(const std::filesystem::path& path) -> bool {
    return std::any_of(path.begin(), path.end(), [](const auto& part) { return part == ".."; });
}

[[nodiscard]] auto PathStartsWith(const std::filesystem::path& path,
                                  const std::filesystem::path& prefix) -> bool {
    auto pathIt = path.begin();
    auto prefixIt = prefix.begin();
    for (; prefixIt != prefix.end(); ++prefixIt, ++pathIt) {
        if (pathIt == path.end() || *pathIt != *prefixIt) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] auto ReadSourceContentHash(const std::filesystem::path& path)
    -> Result<duct::core::Sha256Digest> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return Result<duct::core::Sha256Digest>::Err(ErrorCode::FileNotFound,
                                                     "Source dependency file not found: " +
                                                         path.string());
    }

    const auto size = file.tellg();
    if (size < 0) {
        return Result<duct::core::Sha256Digest>::Err(ErrorCode::InvalidData,
                                                     "Failed to read source dependency size: " +
                                                         path.string());
    }

    const auto byteCount = static_cast<std::size_t>(size);
    std::vector<std::byte> bytes(byteCount);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(byteCount));
    if (!file.good() && !file.eof()) {
        return Result<duct::core::Sha256Digest>::Err(ErrorCode::InvalidData,
                                                     "Failed to read source dependency bytes: " +
                                                         path.string());
    }

    return Result<duct::core::Sha256Digest>::Ok(
        duct::core::Sha256(std::span<const std::byte>{bytes.data(), bytes.size()}));
}

} // namespace

auto ResolveTextureUriToFile(const std::filesystem::path& inputFile, const std::string& uri)
    -> Result<std::filesystem::path> {
    if (uri.empty()) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData, "Empty texture URI");
    }

    if (uri.starts_with("data:")) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "data: URIs are not supported in v0: " + uri);
    }

    if (uri.starts_with("*")) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData, "Embedded textures are not supported in v0: " + uri);
    }

    if (HasUriScheme(uri)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "URI schemes are not supported in v0: " + uri);
    }

    if (std::filesystem::path(uri).is_absolute()) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData, "Absolute texture paths are not supported: " + uri);
    }

    // Percent-decode
    auto decodedResult = PercentDecode(uri);
    if (decodedResult.IsErr()) {
        return Result<std::filesystem::path>::Err(decodedResult.GetError(),
                                                  std::string(decodedResult.GetMessage()));
    }
    std::string decoded = std::move(decodedResult).Unwrap();

    std::filesystem::path decodedPath(decoded);
    if (ContainsParentTraversal(decodedPath)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "Path traversal detected in texture URI: " + uri);
    }
    if (decodedPath.is_absolute()) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "Decoded texture path is absolute: " + decoded);
    }

    // Canonicalize the input file's parent directory
    std::error_code ec;
    const auto inputParent =
        inputFile.parent_path().empty() ? std::filesystem::path(".") : inputFile.parent_path();
    auto inputDir = std::filesystem::canonical(inputParent, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Cannot resolve input file directory: " + ec.message());
    }

    // Join and normalize
    auto candidate = (inputDir / decodedPath).lexically_normal();

    // Verify candidate stays within input directory
    auto weakCanon = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Cannot canonicalize texture path: " + ec.message());
    }

    if (!PathStartsWith(weakCanon, inputDir)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData, "Resolved texture path escapes input directory: " + uri);
    }

    // Verify file exists
    if (!std::filesystem::exists(weakCanon, ec)) {
        if (ec) {
            return Result<std::filesystem::path>::Err(
                ErrorCode::InvalidPath, "Cannot inspect texture path: " + ec.message());
        }
        return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                                  "Texture file not found: " + weakCanon.string());
    }

    return Result<std::filesystem::path>::Ok(weakCanon);
}

auto MakeSidecarOutputPath(const std::filesystem::path& meshOutputPath, std::uint32_t slot,
                           std::string_view kind) -> std::filesystem::path {
    auto stem = meshOutputPath.stem().string(); // e.g., "model" from "model.ductmesh"
    auto parent = meshOutputPath.parent_path();
    std::string ext;
    if (kind == "texture") {
        ext = ".ducttexture";
    } else if (kind == "material") {
        ext = ".ductmaterial";
    } else {
        ext = ".ductasset";
    }
    std::string filename = stem + "_" + std::to_string(slot) + ext;
    return parent / filename;
}

auto BuildSidecarOutputs(const MeshImportResult& importResult,
                         const std::filesystem::path& inputPath,
                         const std::filesystem::path& outputMeshPath,
                         const duct::core::Sha256Digest& sourceContentHash,
                         std::string_view importerProfile,
                         duct::asset_database::AssetDatabase& assetDatabase)
    -> Result<SidecarOutputResult> {

    SidecarOutputResult result;

    for (const auto& matSlot : importResult.materialSlots) {
        const std::uint32_t slot = matSlot.materialSlot;

        // Build material with defaults first
        duct::math::float4 baseColorFactor{
            matSlot.baseColorFactor[0],
            matSlot.baseColorFactor[1],
            matSlot.baseColorFactor[2],
            matSlot.baseColorFactor[3],
        };

        duct::core::AssetId albedoAssetId{};

        // --- Texture processing ---
        if (!matSlot.albedoTextureUri.empty()) {
            // Check for unsupported URIs
            if (matSlot.albedoTextureUri.starts_with("*") ||
                matSlot.albedoTextureUri.starts_with("data:")) {
                // Skip with warning
                result.warnings.push_back(
                    "Material slot " + std::to_string(slot) +
                    ": unsupported texture URI in v0: " + matSlot.albedoTextureUri);
            } else {
                auto resolveResult = ResolveTextureUriToFile(inputPath, matSlot.albedoTextureUri);
                if (resolveResult.IsErr()) {
                    return Result<SidecarOutputResult>::Err(
                        resolveResult.GetError(), std::string(resolveResult.GetMessage()));
                }
                auto texturePath = std::move(resolveResult).Unwrap();
                auto textureSourceHashResult = ReadSourceContentHash(texturePath);
                if (textureSourceHashResult.IsErr()) {
                    return Result<SidecarOutputResult>::Err(
                        textureSourceHashResult.GetError(),
                        std::string(textureSourceHashResult.GetMessage()));
                }
                const auto textureSourceHash = std::move(textureSourceHashResult).Unwrap();

                auto decodeResult = DecodeImageFileToRgba8(texturePath);
                if (decodeResult.IsErr()) {
                    return Result<SidecarOutputResult>::Err(decodeResult.GetError(),
                                                            std::string(decodeResult.GetMessage()));
                }
                auto decoded = std::move(decodeResult).Unwrap();

                // Albedo textures are always sRGB per glTF spec.
                duct::resource::TextureResource texResource(
                    decoded.width, decoded.height, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                    std::move(decoded.pixels));

                auto writeResult = duct::resource::WriteTextureToBytes(texResource);
                if (writeResult.IsErr()) {
                    return Result<SidecarOutputResult>::Err(writeResult.GetError(),
                                                            std::string(writeResult.GetMessage()));
                }
                auto texOutputPath = MakeSidecarOutputPath(outputMeshPath, slot, "texture");

                auto textureIdResult = assetDatabase.FindOrCreateAsset(
                    inputPath, duct::resource::ManifestAssetKind::AlbedoTexture, slot,
                    std::string(duct::resource::ResourceTraits<
                                duct::resource::TextureResource>::GetTypeName()),
                    texOutputPath);
                if (textureIdResult.IsErr()) {
                    return Result<SidecarOutputResult>::Err(
                        textureIdResult.GetError(), std::string(textureIdResult.GetMessage()));
                }
                albedoAssetId = textureIdResult.Unwrap();

                auto texBytes = std::move(writeResult).Unwrap();
                auto texArtifactResult = assetDatabase.RecordArtifact(
                    albedoAssetId, textureSourceHash, std::string(importerProfile),
                    std::string(kImporterPlatform),
                    std::string(ArtifactFormatName(duct::resource::ManifestAssetKind::AlbedoTexture)),
                    texOutputPath);
                if (texArtifactResult.IsErr()) {
                    return Result<SidecarOutputResult>::Err(
                        texArtifactResult.GetError(), std::string(texArtifactResult.GetMessage()));
                }
                auto texArtifactId = std::move(texArtifactResult).Unwrap();

                SidecarWritePlan texPlan;
                texPlan.finalPath = texOutputPath;
                texPlan.tempPath = texOutputPath;
                texPlan.tempPath += ".tmp";
                texPlan.bytes = std::move(texBytes);
                result.plans.push_back(std::move(texPlan));

                result.assetInfos.push_back(
                    ProducedAssetInfo{duct::resource::ManifestAssetKind::AlbedoTexture, slot,
                                      texOutputPath, albedoAssetId, texArtifactId});
            }
        }

        // --- Material output ---
        duct::resource::MaterialTextureSlots slots;
        slots.albedoMap.assetId = albedoAssetId;

        duct::resource::MaterialResource matResource(baseColorFactor, 0.0f, 0.5f, 1.0f,
                                                     duct::math::float3{0.0f, 0.0f, 0.0f},
                                                     std::move(slots));

        auto matWriteResult = duct::resource::WriteMaterialToBytes(matResource);
        if (matWriteResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(matWriteResult.GetError(),
                                                    std::string(matWriteResult.GetMessage()));
        }

        auto matBytes = std::move(matWriteResult).Unwrap();
        auto matOutputPath = MakeSidecarOutputPath(outputMeshPath, slot, "material");
        auto materialIdResult = assetDatabase.FindOrCreateAsset(
            inputPath, duct::resource::ManifestAssetKind::Material, slot,
            std::string(
                duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName()),
            matOutputPath);
        if (materialIdResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(materialIdResult.GetError(),
                                                    std::string(materialIdResult.GetMessage()));
        }
        auto matAssetId = materialIdResult.Unwrap();
        auto matArtifactResult = assetDatabase.RecordArtifact(
            matAssetId, sourceContentHash, std::string(importerProfile),
            std::string(kImporterPlatform),
            std::string(ArtifactFormatName(duct::resource::ManifestAssetKind::Material)),
            matOutputPath);
        if (matArtifactResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(matArtifactResult.GetError(),
                                                    std::string(matArtifactResult.GetMessage()));
        }
        auto matArtifactId = std::move(matArtifactResult).Unwrap();

        SidecarWritePlan matPlan;
        matPlan.finalPath = matOutputPath;
        matPlan.tempPath = matOutputPath;
        matPlan.tempPath += ".tmp";
        matPlan.bytes = std::move(matBytes);
        result.plans.push_back(std::move(matPlan));

        result.assetInfos.push_back(ProducedAssetInfo{duct::resource::ManifestAssetKind::Material,
                                                      slot, matOutputPath, matAssetId,
                                                      matArtifactId});
    }

    return Result<SidecarOutputResult>::Ok(std::move(result));
}

auto MakeManifestOutputPath(const std::filesystem::path& meshOutputPath) -> std::filesystem::path {
    auto stem = meshOutputPath.stem().string();
    auto parent = meshOutputPath.parent_path();
    return parent / (stem + ".ductmanifest");
}

auto BuildImportManifest(duct::core::AssetId meshAssetId,
                         duct::core::ArtifactId meshArtifactId,
                         const std::vector<ProducedAssetInfo>& sidecarInfos,
                         const std::filesystem::path& outputMeshPath,
                         const std::filesystem::path& manifestOutputPath)
    -> duct::Result<duct::resource::AssetManifest> {
    using duct::resource::AssetManifest;
    using duct::resource::ManifestDependency;
    using duct::resource::ManifestEntry;

    const auto manifestDir = manifestOutputPath.parent_path();

    // Helper to compute manifest-relative path for an asset output
    auto computeRelativePath =
        [&manifestDir](const std::filesystem::path& assetOutputPath) -> Result<std::string> {
        auto relPath =
            assetOutputPath.lexically_proximate(manifestDir).lexically_normal().generic_string();

        // Validate the computed relative path
        if (relPath.empty()) {
            return Result<std::string>::Err(ErrorCode::InvalidPath,
                                            "Manifest-relative path is empty for: " +
                                                assetOutputPath.string());
        }
        if (relPath.starts_with('/')) {
            return Result<std::string>::Err(ErrorCode::InvalidPath,
                                            "Manifest-relative path is absolute: " + relPath);
        }
        if (relPath.find('\\') != std::string::npos) {
            return Result<std::string>::Err(
                ErrorCode::InvalidPath, "Manifest-relative path contains backslash: " + relPath);
        }
        // Check for ".." components (exact match, not substring)
        bool hasParentTraversal = false;
        std::size_t start = 0;
        while (start < relPath.size()) {
            auto slashPos = relPath.find('/', start);
            auto comp = (slashPos == std::string::npos)
                            ? std::string_view(relPath).substr(start)
                            : std::string_view(relPath).substr(start, slashPos - start);
            if (comp == "..") {
                hasParentTraversal = true;
                break;
            }
            if (slashPos == std::string::npos) {
                break;
            }
            start = slashPos + 1;
        }
        if (hasParentTraversal) {
            return Result<std::string>::Err(ErrorCode::InvalidPath,
                                            "Manifest-relative path escapes manifest directory: " +
                                                relPath);
        }
        return Result<std::string>::Ok(std::move(relPath));
    };

    AssetManifest manifest;
    manifest.manifestVersion = 3;

    // 1. Mesh entry
    {
        auto meshPathResult = computeRelativePath(outputMeshPath);
        if (meshPathResult.IsErr()) {
            return Result<AssetManifest>::Err(meshPathResult.GetError(),
                                              std::string(meshPathResult.GetMessage()));
        }
        ManifestEntry meshEntry;
        meshEntry.assetId = meshAssetId;
        meshEntry.artifactId = meshArtifactId;
        meshEntry.typeName = std::string(
            duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
        meshEntry.path = std::move(meshPathResult).Unwrap();
        meshEntry.kind = duct::resource::ManifestAssetKind::Mesh;
        meshEntry.slot = 0;
        manifest.assets.push_back(std::move(meshEntry));
    }

    // 2. Sidecar entries
    for (const auto& info : sidecarInfos) {
        auto relPathResult = computeRelativePath(info.outputPath);
        if (relPathResult.IsErr()) {
            return Result<AssetManifest>::Err(relPathResult.GetError(),
                                              std::string(relPathResult.GetMessage()));
        }

        ManifestEntry entry;
        entry.assetId = info.assetId;
        entry.artifactId = info.artifactId;
        entry.path = std::move(relPathResult).Unwrap();
        entry.kind = info.kind;
        entry.slot = info.slot;

        if (info.kind == duct::resource::ManifestAssetKind::AlbedoTexture) {
            entry.typeName = std::string(
                duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
        } else if (info.kind == duct::resource::ManifestAssetKind::Material) {
            entry.typeName = std::string(
                duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
        } else {
            return Result<AssetManifest>::Err(
                ErrorCode::InvalidData,
                "BuildImportManifest: unsupported ProducedAssetInfo kind: " +
                    std::string(duct::resource::ManifestAssetKindName(info.kind)));
        }
        manifest.assets.push_back(std::move(entry));
    }

    std::unordered_map<std::uint32_t, duct::core::AssetId> albedoTextureBySlot;
    albedoTextureBySlot.reserve(manifest.assets.size());
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::AlbedoTexture) {
            albedoTextureBySlot.emplace(entry.slot, entry.assetId);
        }
    }

    for (const auto& matEntry : manifest.assets) {
        if (matEntry.kind != duct::resource::ManifestAssetKind::Material) {
            continue;
        }
        const auto textureIt = albedoTextureBySlot.find(matEntry.slot);
        if (textureIt != albedoTextureBySlot.end()) {
            ManifestDependency dep;
            dep.fromAssetId = matEntry.assetId;
            dep.toAssetId = textureIt->second;
            dep.usage = duct::resource::ManifestDependencyUsage::Albedo;
            manifest.dependencies.push_back(dep);
        }
    }

    // 4. Set root mesh
    manifest.rootMeshAssetId = meshAssetId;

    // 5. Validate before returning
    auto validationResult = duct::resource::ValidateAssetManifest(manifest);
    if (validationResult.IsErr()) {
        return Result<AssetManifest>::Err(validationResult.GetError(),
                                          std::string(validationResult.GetMessage()));
    }

    return Result<AssetManifest>::Ok(std::move(manifest));
}

} // namespace duct::asset_importer
