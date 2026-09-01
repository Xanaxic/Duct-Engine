#include "tools/asset_importer/material_asset_output.h"

#include "engine/resource/resource_file_extensions.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tools/asset_importer/texture_decode.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::asset_importer {

namespace {

enum class TextureRole {
    Albedo,
    Normal,
    MetallicRoughness,
    Emissive,
};

struct TextureRoleDescriptor {
    TextureRole role = TextureRole::Albedo;
    duct::resource::ManifestAssetKind manifestKind = duct::resource::ManifestAssetKind::Unknown;
    duct::resource::ManifestDependencyUsage dependencyUsage =
        duct::resource::ManifestDependencyUsage::Unknown;
    std::string_view filenameSuffix;
    duct::resource::TextureFormat colorSpace = duct::resource::TextureFormat::Unknown;
    const std::string MaterialSlotInfo::* sourceUriField = nullptr;
    duct::resource::ResourceRef<duct::resource::TextureResource>
        duct::resource::MaterialTextureSlots::* materialSlotField = nullptr;
};

constexpr std::array kTextureRoles{
    TextureRoleDescriptor{TextureRole::Albedo, duct::resource::ManifestAssetKind::AlbedoTexture,
                          duct::resource::ManifestDependencyUsage::Albedo, "albedo",
                          duct::resource::TextureFormat::R8G8B8A8_SRGB,
                          &MaterialSlotInfo::albedoTextureUri,
                          &duct::resource::MaterialTextureSlots::albedoMap},
    TextureRoleDescriptor{TextureRole::Normal, duct::resource::ManifestAssetKind::NormalTexture,
                          duct::resource::ManifestDependencyUsage::Normal, "normal",
                          duct::resource::TextureFormat::R8G8B8A8_UNorm,
                          &MaterialSlotInfo::normalTextureUri,
                          &duct::resource::MaterialTextureSlots::normalMap},
    TextureRoleDescriptor{TextureRole::MetallicRoughness,
                          duct::resource::ManifestAssetKind::MetallicRoughnessTexture,
                          duct::resource::ManifestDependencyUsage::MetallicRoughness,
                          "metallic_roughness", duct::resource::TextureFormat::R8G8B8A8_UNorm,
                          &MaterialSlotInfo::metallicRoughnessTextureUri,
                          &duct::resource::MaterialTextureSlots::metallicRoughnessMap},
    TextureRoleDescriptor{TextureRole::Emissive, duct::resource::ManifestAssetKind::EmissiveTexture,
                          duct::resource::ManifestDependencyUsage::Emissive, "emissive",
                          duct::resource::TextureFormat::R8G8B8A8_SRGB,
                          &MaterialSlotInfo::emissiveTextureUri,
                          &duct::resource::MaterialTextureSlots::emissiveMap},
};

[[nodiscard]] auto FindTextureRole(duct::resource::ManifestAssetKind kind) noexcept
    -> const TextureRoleDescriptor* {
    for (const auto& role : kTextureRoles) {
        if (role.manifestKind == kind) {
            return &role;
        }
    }
    return nullptr;
}

[[nodiscard]] auto FindTextureRole(std::string_view manifestKindName) noexcept
    -> const TextureRoleDescriptor* {
    for (const auto& role : kTextureRoles) {
        if (duct::resource::ManifestAssetKindName(role.manifestKind) == manifestKindName) {
            return &role;
        }
    }
    return nullptr;
}

[[nodiscard]] auto ArtifactFormatName(duct::resource::ManifestAssetKind kind)
    -> Result<std::string_view> {
    switch (kind) {
    case duct::resource::ManifestAssetKind::Mesh:
        return Result<std::string_view>::Ok("ductmesh.v2");
    case duct::resource::ManifestAssetKind::Material:
        return Result<std::string_view>::Ok("ductmat.v3");
    case duct::resource::ManifestAssetKind::AlbedoTexture:
    case duct::resource::ManifestAssetKind::NormalTexture:
    case duct::resource::ManifestAssetKind::MetallicRoughnessTexture:
    case duct::resource::ManifestAssetKind::EmissiveTexture:
        return Result<std::string_view>::Ok("ducttex.v1");
    case duct::resource::ManifestAssetKind::BuiltinTexture:
    case duct::resource::ManifestAssetKind::EnvironmentMap:
    case duct::resource::ManifestAssetKind::Unknown:
        break;
    }
    return Result<std::string_view>::Err(
        ErrorCode::InvalidData,
        "Unsupported artifact kind: " + std::string(duct::resource::ManifestAssetKindName(kind)),
        duct::ErrorSubsystem::Tooling);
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
                                                    std::string(input),
                                                duct::ErrorSubsystem::Tooling);
            }
            int hi = HexDigitValue(input[i + 1]);
            int lo = HexDigitValue(input[i + 2]);
            if (hi < 0 || lo < 0) {
                return Result<std::string>::Err(ErrorCode::InvalidData,
                                                "Invalid percent-encoding in URI: " +
                                                    std::string(input),
                                                duct::ErrorSubsystem::Tooling);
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
        return Result<duct::core::Sha256Digest>::Err(
            ErrorCode::FileNotFound, "Source dependency file not found: " + path.string(),
            duct::ErrorSubsystem::Tooling);
    }

    const auto size = file.tellg();
    if (size < 0) {
        return Result<duct::core::Sha256Digest>::Err(
            ErrorCode::InvalidData, "Failed to read source dependency size: " + path.string(),
            duct::ErrorSubsystem::Tooling);
    }

    const auto byteCount = static_cast<std::size_t>(size);
    std::vector<std::byte> bytes(byteCount);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(byteCount));
    if (!file.good() && !file.eof()) {
        return Result<duct::core::Sha256Digest>::Err(
            ErrorCode::InvalidData, "Failed to read source dependency bytes: " + path.string(),
            duct::ErrorSubsystem::Tooling);
    }

    return Result<duct::core::Sha256Digest>::Ok(
        duct::core::Sha256(std::span<const std::byte>{bytes.data(), bytes.size()}));
}

struct ResolvedTextureSource {
    DecodedTexture decoded;
    duct::core::Sha256Digest sourceContentHash{};
};

[[nodiscard]] auto EmbeddedTextureEncodingName(EmbeddedTextureEncoding encoding)
    -> Result<std::string_view> {
    switch (encoding) {
    case EmbeddedTextureEncoding::Compressed:
        return Result<std::string_view>::Ok("compressed");
    case EmbeddedTextureEncoding::Bgra8:
        return Result<std::string_view>::Ok("bgra8");
    }
    return Result<std::string_view>::Err(
        ErrorCode::InvalidData, "Unknown embedded texture encoding", duct::ErrorSubsystem::Tooling);
}

auto AppendU32Le(std::vector<std::byte>& payload, std::uint32_t value) -> void {
    for (std::uint32_t shift = 0; shift < 32; shift += 8) {
        payload.push_back(static_cast<std::byte>((value >> shift) & 0xFFu));
    }
}

auto AppendU64Le(std::vector<std::byte>& payload, std::uint64_t value) -> void {
    for (std::uint32_t shift = 0; shift < 64; shift += 8) {
        payload.push_back(static_cast<std::byte>((value >> shift) & 0xFFu));
    }
}

auto AppendBytes(std::vector<std::byte>& payload, std::span<const std::byte> bytes) -> void {
    AppendU64Le(payload, static_cast<std::uint64_t>(bytes.size()));
    payload.insert(payload.end(), bytes.begin(), bytes.end());
}

auto AppendString(std::vector<std::byte>& payload, std::string_view text) -> void {
    AppendBytes(payload, std::as_bytes(std::span{text.data(), text.size()}));
}

[[nodiscard]] auto HashEmbeddedTextureSource(const EmbeddedTextureSource& texture)
    -> Result<duct::core::Sha256Digest> {
    auto encodingNameResult = EmbeddedTextureEncodingName(texture.encoding);
    if (encodingNameResult.IsErr()) {
        return Result<duct::core::Sha256Digest>::Err(std::move(encodingNameResult).TakeError());
    }

    std::vector<std::byte> payload;
    payload.reserve(texture.bytes.size() + texture.formatHint.size() + 96);

    // Length framing keeps metadata and raw bytes unambiguous while preserving deterministic
    // ArtifactId inputs across machines and importer runs.
    AppendString(payload, "embedded-texture-v1");
    AppendString(payload, encodingNameResult.Unwrap());
    AppendU32Le(payload, texture.width);
    AppendU32Le(payload, texture.height);
    AppendString(payload, texture.formatHint);
    AppendBytes(payload, std::span<const std::byte>{texture.bytes.data(), texture.bytes.size()});

    return Result<duct::core::Sha256Digest>::Ok(
        duct::core::Sha256(std::span<const std::byte>{payload.data(), payload.size()}));
}

[[nodiscard]] auto FindEmbeddedTexture(const MeshImportResult& importResult,
                                       std::string_view uri) noexcept
    -> const EmbeddedTextureSource* {
    for (const auto& texture : importResult.embeddedTextures) {
        if (texture.uri == uri) {
            return &texture;
        }
    }
    return nullptr;
}

[[nodiscard]] auto DecodeEmbeddedTexture(const EmbeddedTextureSource& texture)
    -> Result<DecodedTexture> {
    switch (texture.encoding) {
    case EmbeddedTextureEncoding::Compressed:
        return DecodeImageMemoryToRgba8(texture.bytes, texture.uri);
    case EmbeddedTextureEncoding::Bgra8:
        return DecodeBgra8ToRgba8(texture.width, texture.height, texture.bytes);
    }
    return Result<DecodedTexture>::Err(ErrorCode::InvalidData,
                                       "Unknown embedded texture encoding: " + texture.uri,
                                       duct::ErrorSubsystem::Tooling);
}

[[nodiscard]] auto ResolveTextureSourceToRgba8(const MeshImportResult& importResult,
                                               const std::filesystem::path& inputPath,
                                               std::string_view uri)
    -> Result<ResolvedTextureSource> {
    if (uri.empty()) {
        return Result<ResolvedTextureSource>::Err(ErrorCode::InvalidData, "Empty texture URI",
                                                  duct::ErrorSubsystem::Tooling);
    }

    if (uri.starts_with("data:")) {
        return Result<ResolvedTextureSource>::Err(
            ErrorCode::InvalidData, "data: URIs are not supported in SP-A: " + std::string(uri),
            duct::ErrorSubsystem::Tooling);
    }

    if (uri.starts_with("*")) {
        const auto* embedded = FindEmbeddedTexture(importResult, uri);
        if (embedded == nullptr) {
            return Result<ResolvedTextureSource>::Err(
                ErrorCode::InvalidData,
                "Embedded texture URI not found in import result: " + std::string(uri),
                duct::ErrorSubsystem::Tooling);
        }

        auto decodeResult = DecodeEmbeddedTexture(*embedded);
        if (decodeResult.IsErr()) {
            return Result<ResolvedTextureSource>::Err(std::move(decodeResult).TakeError());
        }

        ResolvedTextureSource source;
        auto embeddedHashResult = HashEmbeddedTextureSource(*embedded);
        if (embeddedHashResult.IsErr()) {
            return Result<ResolvedTextureSource>::Err(std::move(embeddedHashResult).TakeError());
        }

        source.decoded = std::move(decodeResult).Unwrap();
        source.sourceContentHash = std::move(embeddedHashResult).Unwrap();
        return Result<ResolvedTextureSource>::Ok(std::move(source));
    }

    auto resolveResult = ResolveTextureUriToFile(inputPath, std::string(uri));
    if (resolveResult.IsErr()) {
        return Result<ResolvedTextureSource>::Err(std::move(resolveResult).TakeError());
    }
    auto texturePath = std::move(resolveResult).Unwrap();
    auto textureSourceHashResult = ReadSourceContentHash(texturePath);
    if (textureSourceHashResult.IsErr()) {
        return Result<ResolvedTextureSource>::Err(std::move(textureSourceHashResult).TakeError());
    }
    auto decodeResult = DecodeImageFileToRgba8(texturePath);
    if (decodeResult.IsErr()) {
        return Result<ResolvedTextureSource>::Err(std::move(decodeResult).TakeError());
    }

    ResolvedTextureSource source;
    source.decoded = std::move(decodeResult).Unwrap();
    source.sourceContentHash = std::move(textureSourceHashResult).Unwrap();
    return Result<ResolvedTextureSource>::Ok(std::move(source));
}

} // namespace

auto ResolveTextureUriToFile(const std::filesystem::path& inputFile, const std::string& uri)
    -> Result<std::filesystem::path> {
    if (uri.empty()) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData, "Empty texture URI",
                                                  duct::ErrorSubsystem::Tooling);
    }

    if (uri.starts_with("data:")) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "data: URIs are not supported in v0: " + uri,
                                                  duct::ErrorSubsystem::Tooling);
    }

    if (uri.starts_with("*")) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData,
            "Embedded texture URIs must be resolved from import payloads: " + uri,
            duct::ErrorSubsystem::Tooling);
    }

    if (HasUriScheme(uri)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "URI schemes are not supported in v0: " + uri,
                                                  duct::ErrorSubsystem::Tooling);
    }

    if (std::filesystem::path(uri).is_absolute()) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData, "Absolute texture paths are not supported: " + uri,
            duct::ErrorSubsystem::Tooling);
    }

    // Percent-decode
    auto decodedResult = PercentDecode(uri);
    if (decodedResult.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(decodedResult).TakeError());
    }
    std::string decoded = std::move(decodedResult).Unwrap();

    std::filesystem::path decodedPath(decoded);
    if (ContainsParentTraversal(decodedPath)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "Path traversal detected in texture URI: " + uri,
                                                  duct::ErrorSubsystem::Tooling);
    }
    if (decodedPath.is_absolute()) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "Decoded texture path is absolute: " + decoded,
                                                  duct::ErrorSubsystem::Tooling);
    }

    // Canonicalize the input file's parent directory
    std::error_code ec;
    const auto inputParent =
        inputFile.parent_path().empty() ? std::filesystem::path(".") : inputFile.parent_path();
    auto inputDir = std::filesystem::canonical(inputParent, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Cannot resolve input file directory: " + ec.message(),
            duct::ErrorSubsystem::Tooling);
    }

    // Join and normalize
    auto candidate = (inputDir / decodedPath).lexically_normal();

    // Verify candidate stays within input directory
    auto weakCanon = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Cannot canonicalize texture path: " + ec.message(),
            duct::ErrorSubsystem::Tooling);
    }

    if (!PathStartsWith(weakCanon, inputDir)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData, "Resolved texture path escapes input directory: " + uri,
            duct::ErrorSubsystem::Tooling);
    }

    // Verify file exists
    if (!std::filesystem::exists(weakCanon, ec)) {
        if (ec) {
            return Result<std::filesystem::path>::Err(
                ErrorCode::InvalidPath, "Cannot inspect texture path: " + ec.message(),
                duct::ErrorSubsystem::Tooling);
        }
        return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                                  "Texture file not found: " + weakCanon.string(),
                                                  duct::ErrorSubsystem::Tooling);
    }

    return Result<std::filesystem::path>::Ok(weakCanon);
}

auto MakeSidecarOutputPath(const std::filesystem::path& meshOutputPath, std::uint32_t slot,
                           std::string_view kind) -> Result<std::filesystem::path> {
    auto stem = meshOutputPath.stem().string();
    auto parent = meshOutputPath.parent_path();
    if (kind == "material") {
        return Result<std::filesystem::path>::Ok(
            parent / (stem + "_" + std::to_string(slot) +
                      std::string(duct::resource::kMaterialFileExtension)));
    }
    if (const auto* role = FindTextureRole(kind); role != nullptr) {
        return Result<std::filesystem::path>::Ok(
            parent / (stem + "_" + std::to_string(slot) + "_" + std::string(role->filenameSuffix) +
                      std::string(duct::resource::kTextureFileExtension)));
    }
    return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                              "Unsupported sidecar kind: " + std::string(kind),
                                              duct::ErrorSubsystem::Tooling);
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

        duct::math::float4 baseColorFactor{
            matSlot.baseColorFactor[0],
            matSlot.baseColorFactor[1],
            matSlot.baseColorFactor[2],
            matSlot.baseColorFactor[3],
        };

        duct::resource::MaterialTextureSlots slots;

        if (!matSlot.occlusionTextureUri.empty()) {
            result.warnings.push_back(
                "Material slot " + std::to_string(slot) +
                ": occlusion texture is present but not imported because MaterialResource has "
                "no occlusion slot in SP-A");
        }

        for (const auto& role : kTextureRoles) {
            const auto& uri = matSlot.*role.sourceUriField;
            if (uri.empty()) {
                continue;
            }

            auto sourceResult = ResolveTextureSourceToRgba8(importResult, inputPath, uri);
            if (sourceResult.IsErr()) {
                return Result<SidecarOutputResult>::Err(std::move(sourceResult).TakeError());
            }
            auto source = std::move(sourceResult).Unwrap();

            duct::resource::TextureResource textureResource(source.decoded.width,
                                                            source.decoded.height, role.colorSpace,
                                                            std::move(source.decoded.pixels));

            auto writeResult = duct::resource::WriteTextureToBytes(textureResource);
            if (writeResult.IsErr()) {
                return Result<SidecarOutputResult>::Err(std::move(writeResult).TakeError());
            }
            auto texOutputPathResult = MakeSidecarOutputPath(
                outputMeshPath, slot, duct::resource::ManifestAssetKindName(role.manifestKind));
            if (texOutputPathResult.IsErr()) {
                return Result<SidecarOutputResult>::Err(std::move(texOutputPathResult).TakeError());
            }
            auto texOutputPath = std::move(texOutputPathResult).Unwrap();

            auto textureIdResult = assetDatabase.FindOrCreateAsset(
                inputPath, role.manifestKind, slot,
                std::string(
                    duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName()),
                texOutputPath);
            if (textureIdResult.IsErr()) {
                return Result<SidecarOutputResult>::Err(std::move(textureIdResult).TakeError());
            }
            auto textureAssetId = std::move(textureIdResult).Unwrap();
            slots.*(role.materialSlotField) =
                duct::resource::ResourceRef<duct::resource::TextureResource>{textureAssetId};

            auto textureFormatResult = ArtifactFormatName(role.manifestKind);
            if (textureFormatResult.IsErr()) {
                return Result<SidecarOutputResult>::Err(std::move(textureFormatResult).TakeError());
            }

            auto texBytes = std::move(writeResult).Unwrap();
            auto texArtifactResult = assetDatabase.RecordArtifact(
                textureAssetId, source.sourceContentHash, std::string(importerProfile),
                std::string(kImporterPlatform), std::string(textureFormatResult.Unwrap()),
                texOutputPath);
            if (texArtifactResult.IsErr()) {
                return Result<SidecarOutputResult>::Err(std::move(texArtifactResult).TakeError());
            }
            auto texArtifactId = std::move(texArtifactResult).Unwrap();

            SidecarWritePlan texPlan;
            texPlan.finalPath = texOutputPath;
            texPlan.tempPath = texOutputPath;
            texPlan.tempPath += ".tmp";
            texPlan.bytes = std::move(texBytes);
            result.plans.push_back(std::move(texPlan));

            result.assetInfos.push_back(ProducedAssetInfo{role.manifestKind, slot, texOutputPath,
                                                          textureAssetId, texArtifactId});
        }

        duct::resource::MaterialResource matResource(
            baseColorFactor, matSlot.metallicFactor, matSlot.roughnessFactor, matSlot.normalScale,
            duct::math::float3{matSlot.emissiveFactor[0], matSlot.emissiveFactor[1],
                               matSlot.emissiveFactor[2]},
            std::move(slots));

        auto matWriteResult = duct::resource::WriteMaterialToBytes(matResource);
        if (matWriteResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(std::move(matWriteResult).TakeError());
        }

        auto matBytes = std::move(matWriteResult).Unwrap();
        auto matOutputPathResult = MakeSidecarOutputPath(outputMeshPath, slot, "material");
        if (matOutputPathResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(std::move(matOutputPathResult).TakeError());
        }
        auto matOutputPath = std::move(matOutputPathResult).Unwrap();
        auto materialIdResult = assetDatabase.FindOrCreateAsset(
            inputPath, duct::resource::ManifestAssetKind::Material, slot,
            std::string(
                duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName()),
            matOutputPath);
        if (materialIdResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(std::move(materialIdResult).TakeError());
        }
        auto matAssetId = materialIdResult.Unwrap();
        auto materialFormatResult = ArtifactFormatName(duct::resource::ManifestAssetKind::Material);
        if (materialFormatResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(std::move(materialFormatResult).TakeError());
        }
        auto matArtifactResult = assetDatabase.RecordArtifact(
            matAssetId, sourceContentHash, std::string(importerProfile),
            std::string(kImporterPlatform), std::string(materialFormatResult.Unwrap()),
            matOutputPath);
        if (matArtifactResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(std::move(matArtifactResult).TakeError());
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

auto BuildImportManifest(duct::core::AssetId meshAssetId, duct::core::ArtifactId meshArtifactId,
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
                                                assetOutputPath.string(),
                                            duct::ErrorSubsystem::Tooling);
        }
        if (relPath.starts_with('/')) {
            return Result<std::string>::Err(ErrorCode::InvalidPath,
                                            "Manifest-relative path is absolute: " + relPath,
                                            duct::ErrorSubsystem::Tooling);
        }
        if (relPath.find('\\') != std::string::npos) {
            return Result<std::string>::Err(ErrorCode::InvalidPath,
                                            "Manifest-relative path contains backslash: " + relPath,
                                            duct::ErrorSubsystem::Tooling);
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
                                                relPath,
                                            duct::ErrorSubsystem::Tooling);
        }
        return Result<std::string>::Ok(std::move(relPath));
    };

    AssetManifest manifest;
    manifest.manifestVersion = 3;

    // 1. Mesh entry
    {
        auto meshPathResult = computeRelativePath(outputMeshPath);
        if (meshPathResult.IsErr()) {
            return Result<AssetManifest>::Err(std::move(meshPathResult).TakeError());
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
            return Result<AssetManifest>::Err(std::move(relPathResult).TakeError());
        }

        ManifestEntry entry;
        entry.assetId = info.assetId;
        entry.artifactId = info.artifactId;
        entry.path = std::move(relPathResult).Unwrap();
        entry.kind = info.kind;
        entry.slot = info.slot;

        if (FindTextureRole(info.kind) != nullptr) {
            entry.typeName = std::string(
                duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
        } else if (info.kind == duct::resource::ManifestAssetKind::Material) {
            entry.typeName = std::string(
                duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
        } else {
            return Result<AssetManifest>::Err(
                ErrorCode::InvalidData,
                "BuildImportManifest: unsupported ProducedAssetInfo kind: " +
                    std::string(duct::resource::ManifestAssetKindName(info.kind)),
                duct::ErrorSubsystem::Tooling);
        }
        manifest.assets.push_back(std::move(entry));
    }

    for (const auto& matEntry : manifest.assets) {
        if (matEntry.kind != duct::resource::ManifestAssetKind::Material) {
            continue;
        }
        for (const auto& role : kTextureRoles) {
            for (const auto& textureEntry : manifest.assets) {
                if (textureEntry.kind != role.manifestKind || textureEntry.slot != matEntry.slot) {
                    continue;
                }
                ManifestDependency dep;
                dep.fromAssetId = matEntry.assetId;
                dep.toAssetId = textureEntry.assetId;
                dep.usage = role.dependencyUsage;
                manifest.dependencies.push_back(dep);
                break;
            }
        }
    }

    // 4. Set root mesh
    manifest.rootMeshAssetId = meshAssetId;

    // 5. Validate before returning
    auto validationResult = duct::resource::ValidateAssetManifest(manifest);
    if (validationResult.IsErr()) {
        return Result<AssetManifest>::Err(std::move(validationResult).TakeError());
    }

    return Result<AssetManifest>::Ok(std::move(manifest));
}

} // namespace duct::asset_importer
