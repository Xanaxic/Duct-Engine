#include "material_asset_output.h"

#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "imported_asset_ids.h"
#include "texture_decode.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <system_error>

namespace duct::asset_importer {
namespace {

[[nodiscard]] auto SidecarPath(const std::filesystem::path& meshOutputPath, std::uint32_t slot,
                               const char* extension) -> std::filesystem::path {
    auto result = meshOutputPath;
    result.replace_filename(meshOutputPath.stem().string() + "_" + std::to_string(slot) +
                            extension);
    return result;
}

[[nodiscard]] auto HexValue(char c) noexcept -> int {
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

[[nodiscard]] auto DecodeUriPercentEscapes(std::string_view uri) -> duct::Result<std::string> {
    std::string decoded;
    decoded.reserve(uri.size());
    for (std::size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] != '%') {
            decoded.push_back(uri[i]);
            continue;
        }
        if (i + 2 >= uri.size()) {
            return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                                  "Texture URI has incomplete percent escape");
        }
        const int hi = HexValue(uri[i + 1]);
        const int lo = HexValue(uri[i + 2]);
        if (hi < 0 || lo < 0) {
            return duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                                  "Texture URI has invalid percent escape");
        }
        decoded.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
    }
    return duct::Result<std::string>::Ok(std::move(decoded));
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

[[nodiscard]] auto ResolveTextureUriToFile(const std::filesystem::path& inputPath,
                                           std::string_view uri)
    -> duct::Result<std::filesystem::path> {
    if (HasUriScheme(uri)) {
        return duct::Result<std::filesystem::path>::Err(duct::ErrorCode::InvalidData,
                                                        "Texture URI schemes are not supported");
    }

    auto decodedResult = DecodeUriPercentEscapes(uri);
    if (decodedResult.IsErr()) {
        return duct::Result<std::filesystem::path>::Err(decodedResult.GetError(),
                                                        std::string(decodedResult.GetMessage()));
    }
    const auto& decoded = decodedResult.Unwrap();
    const std::filesystem::path decodedPath(decoded);
    if (decodedPath.is_absolute() || decodedPath.has_root_name() || decodedPath.has_root_directory()) {
        return duct::Result<std::filesystem::path>::Err(duct::ErrorCode::InvalidPath,
                                                        "Absolute texture URI is not allowed");
    }
    if (ContainsParentTraversal(decodedPath)) {
        return duct::Result<std::filesystem::path>::Err(duct::ErrorCode::InvalidPath,
                                                        "Texture URI parent traversal is not allowed");
    }

    std::error_code ec;
    const auto inputDir = std::filesystem::weakly_canonical(inputPath.parent_path(), ec);
    if (ec) {
        return duct::Result<std::filesystem::path>::Err(duct::ErrorCode::InvalidPath,
                                                        "Failed to canonicalize input directory: " +
                                                            ec.message());
    }
    const auto candidate = (inputDir / decodedPath).lexically_normal();
    if (!std::filesystem::exists(candidate, ec)) {
        return duct::Result<std::filesystem::path>::Err(duct::ErrorCode::FileNotFound,
                                                        "Texture file not found: " +
                                                            candidate.string());
    }
    if (ec) {
        return duct::Result<std::filesystem::path>::Err(duct::ErrorCode::InvalidPath,
                                                        "Failed to inspect texture file: " +
                                                            ec.message());
    }

    const auto canonicalCandidate = std::filesystem::weakly_canonical(candidate, ec);
    if (ec || !PathStartsWith(canonicalCandidate, inputDir)) {
        return duct::Result<std::filesystem::path>::Err(duct::ErrorCode::InvalidPath,
                                                        "Texture URI escapes input directory");
    }
    return duct::Result<std::filesystem::path>::Ok(canonicalCandidate);
}

} // namespace

auto ImportedAssetOutputKindName(ImportedAssetOutputKind kind) noexcept -> const char* {
    switch (kind) {
    case ImportedAssetOutputKind::Mesh: return "mesh";
    case ImportedAssetOutputKind::AlbedoTexture: return "albedo_texture";
    case ImportedAssetOutputKind::Material: return "material";
    }
    return "unknown";
}

auto BuildImportedAssetOutputs(const MeshImportResult& importData,
                               const std::filesystem::path& inputPath,
                               const std::filesystem::path& meshOutputPath)
    -> duct::Result<ImportedAssetOutputSet> {
    ImportedAssetOutputSet set;

    auto meshBytesResult = duct::resource::WriteMeshToBytes(importData.mesh);
    if (meshBytesResult.IsErr()) {
        return duct::Result<ImportedAssetOutputSet>::Err(meshBytesResult.GetError(),
                                                         std::string(meshBytesResult.GetMessage()));
    }
    set.outputs.push_back(ImportedAssetOutput{ImportedAssetOutputKind::Mesh, 0U, meshOutputPath,
                                              MakeImportedAssetId(meshOutputPath.generic_string(),
                                                                  "mesh", 0U),
                                              std::move(meshBytesResult).Unwrap()});

    for (const auto& slot : importData.materialSlots) {
        duct::core::AssetId textureAssetId{};
        if (!slot.albedoTextureUri.empty()) {
            if (slot.albedoTextureUri[0] == '*' || slot.albedoTextureUri.rfind("data:", 0) == 0) {
                set.warnings.push_back(
                    {MeshImportWarningSeverity::Warn,
                     "Skipping unsupported albedo texture URI for material slot " +
                         std::to_string(slot.materialSlot) + ": " + slot.albedoTextureUri});
            } else {
                auto texturePathResult = ResolveTextureUriToFile(inputPath, slot.albedoTextureUri);
                if (texturePathResult.IsErr()) {
                    return duct::Result<ImportedAssetOutputSet>::Err(
                        texturePathResult.GetError(), std::string(texturePathResult.GetMessage()));
                }
                auto decodedResult = DecodeImageFileToRgba8(texturePathResult.Unwrap());
                if (decodedResult.IsErr()) {
                    return duct::Result<ImportedAssetOutputSet>::Err(
                        decodedResult.GetError(), std::string(decodedResult.GetMessage()));
                }
                auto decoded = std::move(decodedResult).Unwrap();
                duct::resource::TextureResource texture(
                    decoded.width, decoded.height, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                    std::move(decoded.pixels));
                auto textureBytesResult = duct::resource::WriteTextureToBytes(texture);
                if (textureBytesResult.IsErr()) {
                    return duct::Result<ImportedAssetOutputSet>::Err(
                        textureBytesResult.GetError(), std::string(textureBytesResult.GetMessage()));
                }
                textureAssetId = MakeImportedAssetId(meshOutputPath.generic_string(),
                                                     "albedo_texture", slot.materialSlot);
                set.outputs.push_back(ImportedAssetOutput{
                    ImportedAssetOutputKind::AlbedoTexture, slot.materialSlot,
                    SidecarPath(meshOutputPath, slot.materialSlot, ".ducttexture"), textureAssetId,
                    std::move(textureBytesResult).Unwrap()});
            }
        }

        duct::resource::MaterialTextureSlots textureSlots;
        textureSlots.albedoMap.assetId = textureAssetId;
        const duct::math::float4 albedo{slot.baseColorFactor[0], slot.baseColorFactor[1],
                                        slot.baseColorFactor[2], slot.baseColorFactor[3]};
        duct::resource::MaterialResource material(albedo, 0.0F, 0.5F, 1.0F,
                                                  {0.0F, 0.0F, 0.0F}, textureSlots);
        auto materialBytesResult = duct::resource::WriteMaterialToBytes(material);
        if (materialBytesResult.IsErr()) {
            return duct::Result<ImportedAssetOutputSet>::Err(
                materialBytesResult.GetError(), std::string(materialBytesResult.GetMessage()));
        }
        set.outputs.push_back(ImportedAssetOutput{
            ImportedAssetOutputKind::Material, slot.materialSlot,
            SidecarPath(meshOutputPath, slot.materialSlot, ".ductmaterial"),
            MakeImportedAssetId(meshOutputPath.generic_string(), "material", slot.materialSlot),
            std::move(materialBytesResult).Unwrap()});
    }

    return duct::Result<ImportedAssetOutputSet>::Ok(std::move(set));
}

} // namespace duct::asset_importer
