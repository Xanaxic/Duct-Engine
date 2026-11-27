#include "editor-app/app/product/editor_project_assets.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/io/vfs.h"
#include "engine/jobs/job_system.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tools/asset_database/project_asset_write_session.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"
#include <algorithm>
#include <array>
#include <fstream>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace duct::editor {
namespace {

constexpr std::array kPlacementTextureUsages{
    resource::ManifestDependencyUsage::BaseColor,
    resource::ManifestDependencyUsage::Normal,
    resource::ManifestDependencyUsage::MetallicRoughness,
    resource::ManifestDependencyUsage::Emissive,
    resource::ManifestDependencyUsage::Occlusion,
};

[[nodiscard]] auto
CollectPlacementMaterial(resource::AssetRegistry& assets, resource::Registry& resources,
                         ResourceLease& lease, const resource::AssetManifest& manifest,
                         core::AssetId materialId, std::vector<core::AssetId>& textureIds,
                         std::unordered_set<core::AssetId, core::AssetIdHash>& seen)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto materialPath, assets.GetPath(materialId));
    DUCT_TRY_ASSIGN(auto materialHandle, resources.Load<resource::MaterialResource>(materialPath));
    lease.Hold(materialId, materialHandle);
    DUCT_TRY_ASSIGN(auto materialResource, resources.Get(materialHandle));
    DUCT_TRY(resource::ValidateMaterial(materialResource.get()));
    const auto& value = materialResource.get();
    for (const auto& textureRef : value.TextureRefs()) {
        const auto map = textureRef.binding->texture.assetId;
        if (map.IsNull()) {
            continue;
        }
        const auto usage = kPlacementTextureUsages[static_cast<std::size_t>(textureRef.slot)];
        if (!std::ranges::any_of(manifest.dependencies, [&](const auto& dependency) {
                return dependency.fromAssetId == materialId && dependency.toAssetId == map &&
                       dependency.usage == usage;
            })) {
            return Result<void>::Err(
                Error(ErrorCode::InvalidState,
                      "Material texture reference does not match its dependency manifest",
                      ErrorSubsystem::Editor));
        }
        if (seen.insert(map).second)
            textureIds.push_back(map);
    }
    return Result<void>::Ok();
}

auto ReadPlacementTexture(const std::filesystem::path& path) -> Result<resource::TextureResource> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (!file || size < 0 || static_cast<std::uint64_t>(size) > asset_database::kMaxFileBytes)
        return Result<resource::TextureResource>::Err(
            ErrorCode::InvalidData, "Cannot read bounded placement texture: " + path.string(),
            ErrorSubsystem::Editor);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), size) ||
        file.peek() != std::char_traits<char>::eof() || file.bad())
        return Result<resource::TextureResource>::Err(
            ErrorCode::InvalidData, "Placement texture changed or was unreadable: " + path.string(),
            ErrorSubsystem::Editor);
    return resource::Traits<resource::TextureResource>::LoadFromBytes(bytes);
}

auto LoadPlacementTextures(jobs::JobSystem& jobs, const resource::AssetRegistry& assets,
                           const io::VFS& vfs, resource::Registry& resources, ResourceLease& lease,
                           std::span<const core::AssetId> textureIds) -> Result<void> {
    using resource::TextureResource;
    struct Input {
        core::AssetId id;
        std::string path;
        std::optional<std::filesystem::path> file;
        std::optional<Result<TextureResource>> decoded;
    };
    std::vector<Input> inputs;
    std::vector<std::size_t> pending;
    std::unordered_set<std::string> uniquePaths;
    for (const auto id : textureIds) {
        DUCT_TRY_ASSIGN(const auto uri, assets.GetPath(id));
        if (!uniquePaths.emplace(uri).second)
            continue;
        Input input{id, std::string(uri), {}, {}};
        auto loaded = resources.FindLoaded<TextureResource>(uri);
        if (loaded.IsErr()) {
            if (loaded.GetError().Code() != ErrorCode::ResourceNotFound)
                return Result<void>::Err(std::move(loaded).TakeError());
            DUCT_TRY_ASSIGN(input.file, vfs.Resolve(uri));
            pending.push_back(inputs.size());
        }
        inputs.push_back(std::move(input));
    }
    if (!pending.empty()) {
        // Only immutable file paths and independent payloads cross the jobs boundary.
        // Registry and lease effects stay ordered on the owner thread.
        DUCT_TRY_ASSIGN(auto work,
                        jobs.ParallelFor({
                            .count = static_cast<std::uint32_t>(pending.size()),
                            .body =
                                [&](jobs::JobContext&, std::uint32_t begin, std::uint32_t end) {
                                    for (auto i = begin; i < end; ++i) {
                                        auto& input = inputs[pending[i]];
                                        input.decoded.emplace(ReadPlacementTexture(*input.file));
                                    }
                                },
                            .grainSize = 1,
                            .debugName = "Editor.MeshPlacementTextures",
                        }));
        DUCT_TRY(jobs.Wait(work));
    }
    for (auto& input : inputs) {
        if (input.decoded) {
            DUCT_TRY_ASSIGN(auto decoded, std::move(*input.decoded), input.path);
            DUCT_TRY_ASSIGN(auto handle, resources.RegisterLoaded(input.path, std::move(decoded)));
            lease.Hold(input.id, handle);
        } else {
            DUCT_TRY_ASSIGN(auto handle, resources.Load<TextureResource>(input.path));
            lease.Hold(input.id, handle);
        }
    }
    return Result<void>::Ok();
}

} // namespace

auto ProjectAssets::PrepareMeshPlacement(const AssetDragPayload& payload,
                                         resource::Registry& resources)
    -> Result<MeshPlacementAssets> {
    using namespace asset_database;
    ResourceLease lease(resources);
    if (!CanImport() || !snapshot_ || payload.projectId != project_->id ||
        payload.sessionEpoch != epoch_ || payload.assetId.IsNull())
        return Result<MeshPlacementAssets>::Err(
            Error(ErrorCode::InvalidState,
                  "Asset drop belongs to an unavailable or different project session",
                  ErrorSubsystem::Editor));
    const auto& catalog = snapshot_->catalog;
    std::unordered_map<core::AssetId, const CatalogRecord*, core::AssetIdHash> byId;
    for (const auto& row : catalog.assets) {
        if (row.assetId && row.identity == AssetIdentityState::Valid &&
            row.presence == AssetSourcePresence::Present &&
            row.artifactState == AssetArtifactState::Recorded && row.artifact)
            byId.emplace(*row.assetId, &row);
    }
    const auto found = byId.find(payload.assetId);
    if (found == byId.end() || found->second->artifact->kind != resource::asset_kind_ids::kMesh)
        return Result<MeshPlacementAssets>::Err(
            Error(ErrorCode::InvalidState, "Asset drop requires a current, imported mesh source",
                  ErrorSubsystem::Editor));
    const auto* record = found->second;
    DUCT_TRY_ASSIGN(auto readSession, ReadSession::Begin(catalog.projectRoot));
    DUCT_TRY_ASSIGN(auto meshPathView, registry_->GetPath(payload.assetId));
    const std::string meshPath(meshPathView);
    if (meshPath != virtualRoot_ + "/" + record->artifact->latestOutputPath)
        return Result<MeshPlacementAssets>::Err(
            Error(ErrorCode::InvalidState, "Asset runtime registration does not match the catalog",
                  ErrorSubsystem::Editor));
    DUCT_TRY_ASSIGN(auto nativeMeshPath, io::PathFromUtf8(meshPath));
    DUCT_TRY_ASSIGN(auto manifestPath,
                    io::PathToGenericUtf8(asset_importer::MakeManifestOutputPath(nativeMeshPath)));
    DUCT_TRY_ASSIGN(auto manifestBytes, vfs_->ReadBinary(manifestPath, 64U * 1024U * 1024U));
    DUCT_TRY_ASSIGN(auto manifest, asset_manifest_io::ParseManifestFromJson(manifestBytes));
    if (manifest.rootMeshAssetId != payload.assetId)
        return Result<MeshPlacementAssets>::Err(Error(
            ErrorCode::InvalidState, "Asset manifest root identity does not match the dropped mesh",
            ErrorSubsystem::Editor));
    std::vector<const CatalogRecord*> selected;
    selected.reserve(manifest.assets.size() + 1);
    selected.push_back(record);
    for (const auto& entry : manifest.assets) {
        const auto match = byId.find(entry.assetId);
        if (match == byId.end() || match->second->sourcePath != record->sourcePath ||
            match->second->artifact->artifactId != entry.artifactId ||
            match->second->artifact->kind != entry.kind ||
            match->second->artifact->slot != entry.slot)
            return Result<MeshPlacementAssets>::Err(
                Error(ErrorCode::InvalidState,
                      "Asset dependency catalog does not match the import manifest",
                      ErrorSubsystem::Editor));
        const auto* indexed = match->second;
        if (indexed != record)
            selected.push_back(indexed);
        DUCT_TRY_ASSIGN(auto path, registry_->GetPath(entry.assetId));
        DUCT_TRY_ASSIGN(auto type, registry_->GetRegisteredTypeHash(entry.assetId));
        DUCT_TRY_ASSIGN(auto expectedType,
                        resource::DefaultAssetKinds().ResolveTypeHash(entry.kind, entry.typeName));
        if (type != expectedType ||
            path != virtualRoot_ + "/" + indexed->artifact->latestOutputPath)
            return Result<MeshPlacementAssets>::Err(
                Error(ErrorCode::InvalidState,
                      "Asset dependency runtime registration does not match the catalog",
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
    DUCT_TRY(ValidatePlacementAssetGroup(catalog, *record, selected));
    DUCT_TRY_ASSIGN(auto meshHandle, resources.Load<resource::MeshResource>(meshPath));
    lease.Hold(payload.assetId, meshHandle);
    DUCT_TRY_ASSIGN(auto mesh, resources.Get(meshHandle));
    DUCT_TRY(resource::ValidateMeshAsset(mesh.get()));
    const auto& submeshes = mesh.get().GetAsset().submeshes;
    std::uint32_t slotCount = 0;
    for (const auto& submesh : submeshes) {
        if (submesh.materialSlot >= manifest.assets.size())
            return Result<MeshPlacementAssets>::Err(
                ErrorCode::InvalidState, "Mesh material slot has no imported material identity",
                ErrorSubsystem::Editor);
        slotCount = std::max(slotCount, submesh.materialSlot + 1U);
    }
    std::vector<core::AssetId> materialIds;
    materialIds.reserve(slotCount);
    std::vector<core::AssetId> textureIds;
    std::unordered_set<core::AssetId, core::AssetIdHash> seenTextures;
    for (std::uint32_t slot = 0; slot < slotCount; ++slot) {
        const auto material = std::ranges::find_if(manifest.assets, [&](const auto& entry) {
            return entry.kind == duct::resource::asset_kind_ids::kMaterial && entry.slot == slot;
        });
        if (material == manifest.assets.end()) {
            return Result<MeshPlacementAssets>::Err(Error(
                ErrorCode::InvalidState, "Mesh material slot has no imported material identity",
                ErrorSubsystem::Editor));
        }
        DUCT_TRY(CollectPlacementMaterial(*registry_, resources, lease, manifest, material->assetId,
                                          textureIds, seenTextures));
        materialIds.push_back(material->assetId);
    }
    DUCT_TRY(LoadPlacementTextures(*jobs_, *registry_, *vfs_, resources, lease, textureIds));
    DUCT_TRY(readSession->ValidatePublication());
    DUCT_TRY_ASSIGN(auto sourcePath, io::PathFromUtf8(record->sourcePath));
    DUCT_TRY_ASSIGN(auto name, io::PathToGenericUtf8(sourcePath.stem()));
    return Result<MeshPlacementAssets>::Ok(
        {payload.assetId, std::move(materialIds), std::move(name), std::move(lease)});
}
} // namespace duct::editor
