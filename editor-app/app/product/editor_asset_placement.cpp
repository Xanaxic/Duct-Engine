#include "editor_project_assets.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"
#include <algorithm>
#include <array>

namespace duct::editor {
auto ProjectAssets::PrepareMeshPlacement(const AssetDragPayload& payload,
                                         resource::Registry& resources)
    -> Result<MeshPlacementAssets> {
    using namespace asset_database;
    PlacementResourceLease lease(resources);
    if (!CanImport() || !snapshot_ || payload.projectId != project_->id ||
        payload.sessionEpoch != epoch_ || payload.assetId.IsNull())
        return Result<MeshPlacementAssets>::Err(
            Error(ErrorCode::InvalidState,
                  "Asset drop belongs to an unavailable or different project session",
                  ErrorSubsystem::Editor));
    const std::atomic_bool cancelled = false;
    DUCT_TRY_ASSIGN(auto catalog,
                    QueryAssets({project_->projectRoot, project_->contentRoot}, cancelled));
    const auto record = std::ranges::find_if(
        catalog.assets, [&](const auto& value) { return value.assetId == payload.assetId; });
    if (record == catalog.assets.end() || record->identity != AssetIdentityState::Valid ||
        record->presence != AssetSourcePresence::Present ||
        record->artifactState != AssetArtifactState::Recorded || !record->artifact ||
        record->artifact->kind != resource::ManifestAssetKind::Mesh ||
        (record->inputState != AssetInputState::Current &&
         record->inputState != AssetInputState::Unknown))
        return Result<MeshPlacementAssets>::Err(
            Error(ErrorCode::InvalidState, "Asset drop requires a current, imported mesh source",
                  ErrorSubsystem::Editor));
    DUCT_TRY_ASSIGN(auto meshPathView, registry_->GetPath(payload.assetId));
    const std::string meshPath(meshPathView);
    if (meshPath != virtualRoot_ + "/" + record->artifact->latestOutputPath)
        return Result<MeshPlacementAssets>::Err(
            Error(ErrorCode::InvalidState,
                  "ReloadRequired: reopen the project before placing this asset generation",
                  ErrorSubsystem::Editor));
    DUCT_TRY_ASSIGN(auto physicalMesh, io::PathFromUtf8(record->artifact->latestOutputPath));
    const auto physicalManifest =
        asset_importer::MakeManifestOutputPath(project_->projectRoot / physicalMesh);
    std::error_code ec;
    const auto size = std::filesystem::file_size(physicalManifest, ec);
    if (ec || size > 64U * 1024U * 1024U)
        return Result<MeshPlacementAssets>::Err(Error(
            ErrorCode::InvalidState, "Asset manifest is unavailable or exceeds its byte limit",
            ErrorSubsystem::Editor));
    DUCT_TRY_ASSIGN(auto nativeMeshPath, io::PathFromUtf8(meshPath));
    DUCT_TRY_ASSIGN(auto manifestPath,
                    io::PathToGenericUtf8(asset_importer::MakeManifestOutputPath(nativeMeshPath)));
    DUCT_TRY_ASSIGN(auto manifestBytes, vfs_->ReadBinary(manifestPath));
    DUCT_TRY_ASSIGN(auto manifest, asset_manifest_io::ParseManifestFromJson(manifestBytes));
    if (manifest.rootMeshAssetId != payload.assetId)
        return Result<MeshPlacementAssets>::Err(Error(
            ErrorCode::InvalidState, "Asset manifest root identity does not match the dropped mesh",
            ErrorSubsystem::Editor));
    for (const auto& entry : manifest.assets) {
        const auto indexed = std::ranges::find_if(
            catalog.assets, [&](const auto& value) { return value.assetId == entry.assetId; });
        if (indexed == catalog.assets.end() || indexed->sourcePath != record->sourcePath ||
            indexed->identity != AssetIdentityState::Valid ||
            indexed->artifactState != AssetArtifactState::Recorded || !indexed->artifact ||
            indexed->artifact->artifactId != entry.artifactId ||
            indexed->artifact->kind != entry.kind || indexed->artifact->slot != entry.slot)
            return Result<MeshPlacementAssets>::Err(
                Error(ErrorCode::InvalidState,
                      "Asset dependency catalog does not match the import manifest",
                      ErrorSubsystem::Editor));
        DUCT_TRY_ASSIGN(auto path, registry_->GetPath(entry.assetId));
        DUCT_TRY_ASSIGN(auto type, registry_->GetRegisteredTypeHash(entry.assetId));
        DUCT_TRY_ASSIGN(auto expectedType,
                        resource::ResolveManifestAssetTypeHash(entry.kind, entry.typeName));
        if (type != expectedType ||
            path != virtualRoot_ + "/" + indexed->artifact->latestOutputPath)
            return Result<MeshPlacementAssets>::Err(
                Error(ErrorCode::InvalidState, "Asset dependency requires project reload",
                      ErrorSubsystem::Editor));
        DUCT_TRY_ASSIGN(auto relative, io::PathFromUtf8(entry.path));
        DUCT_TRY_ASSIGN(
            auto resolved,
            io::PathToGenericUtf8((nativeMeshPath.parent_path() / relative).lexically_normal()));
        if (resolved != path)
            return Result<MeshPlacementAssets>::Err(
                Error(ErrorCode::InvalidState,
                      "Asset dependency locator does not match its registered identity",
                      ErrorSubsystem::Editor));
    }
    DUCT_TRY_ASSIGN(auto meshHandle, resources.Load<resource::MeshResource>(meshPath));
    lease.Hold(meshHandle);
    DUCT_TRY_ASSIGN(auto mesh, resources.Get(meshHandle));
    DUCT_TRY(resource::ValidateMeshAsset(mesh.get()));
    const auto& submeshes = mesh.get().GetAsset().submeshes;
    if (submeshes.size() != 1)
        return Result<MeshPlacementAssets>::Err(
            Error(ErrorCode::InvalidState,
                  "Scene placement supports one mesh submesh; this asset requires a "
                  "multi-material scene binding",
                  ErrorSubsystem::Editor));
    const auto material = std::ranges::find_if(manifest.assets, [&](const auto& entry) {
        return entry.kind == resource::ManifestAssetKind::Material &&
               entry.slot == submeshes.front().materialSlot;
    });
    if (material == manifest.assets.end())
        return Result<MeshPlacementAssets>::Err(
            Error(ErrorCode::InvalidState, "Mesh material slot has no imported material identity",
                  ErrorSubsystem::Editor));
    DUCT_TRY_ASSIGN(auto materialPath, registry_->GetPath(material->assetId));
    DUCT_TRY_ASSIGN(auto materialHandle, resources.Load<resource::MaterialResource>(materialPath));
    lease.Hold(materialHandle);
    DUCT_TRY_ASSIGN(auto materialResource, resources.Get(materialHandle));
    DUCT_TRY(resource::ValidateMaterial(materialResource.get()));
    const auto& value = materialResource.get();
    const std::array maps{value.GetBaseColorMap().assetId, value.GetNormalMap().assetId,
                          value.GetMetallicRoughnessMap().assetId, value.GetEmissiveMap().assetId};
    const std::array usages{resource::ManifestDependencyUsage::BaseColor,
                            resource::ManifestDependencyUsage::Normal,
                            resource::ManifestDependencyUsage::MetallicRoughness,
                            resource::ManifestDependencyUsage::Emissive};
    for (std::size_t index = 0; index < maps.size(); ++index) {
        if (maps[index].IsNull())
            continue;
        if (!std::ranges::any_of(manifest.dependencies, [&](const auto& dependency) {
                return dependency.fromAssetId == material->assetId &&
                       dependency.toAssetId == maps[index] && dependency.usage == usages[index];
            }))
            return Result<MeshPlacementAssets>::Err(
                Error(ErrorCode::InvalidState,
                      "Material texture reference does not match its dependency manifest",
                      ErrorSubsystem::Editor));
        DUCT_TRY_ASSIGN(auto texturePath, registry_->GetPath(maps[index]));
        DUCT_TRY_ASSIGN(auto texture, resources.Load<resource::TextureResource>(texturePath));
        lease.Hold(texture);
    }
    DUCT_TRY_ASSIGN(auto sourcePath, io::PathFromUtf8(record->sourcePath));
    DUCT_TRY_ASSIGN(auto name, io::PathToGenericUtf8(sourcePath.stem()));
    return Result<MeshPlacementAssets>::Ok(
        {payload.assetId, material->assetId, std::move(name), std::move(lease)});
}
} // namespace duct::editor
