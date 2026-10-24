#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "editor_project_assets.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "tools/asset_database/project_asset_trash.h"
#include <algorithm>
#include <cctype>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace duct::editor {
namespace {
auto ReadCatalogSource(const asset_database::Catalog& catalog,
                       const asset_database::CatalogRecord& record, std::size_t maxBytes)
    -> Result<std::vector<std::byte>> {
    DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(record.sourcePath));
    if (record.presence == asset_database::AssetSourcePresence::Trashed && record.sourceAssetId) {
        DUCT_TRY_ASSIGN(auto trash, asset_database::LoadTrashRecord(catalog.projectRoot,
                                                                    *record.sourceAssetId));
        DUCT_TRY_ASSIGN(auto original, io::PathFromUtf8(trash.sourcePath));
        path = asset_database::TrashRoot(catalog.projectRoot, trash.sourceId) / "package" /
               original.filename();
    }
    return ReadBinaryFile(catalog.projectRoot / path, maxBytes);
}
} // namespace

auto ProjectAssets::QuerySnapshot(const asset_database::CatalogQuery& query,
                                  const std::atomic_bool& cancelled)
    -> Result<ProjectAssetSnapshot> {
    ProjectAssetSnapshot snapshot;
    DUCT_TRY_ASSIGN(snapshot.catalog, asset_database::QueryAssets(query, cancelled));
    const auto& catalog = snapshot.catalog;
    std::unordered_map<core::AssetId, const asset_database::CatalogRecord*, core::AssetIdHash>
        scenes;
    for (const auto& record : catalog.assets) {
        if (record.assetId && record.nativeAuthoredSource &&
            record.identity == asset_database::AssetIdentityState::Valid &&
            (record.presence == asset_database::AssetSourcePresence::Present ||
             record.presence == asset_database::AssetSourcePresence::Trashed))
            scenes.emplace(*record.assetId, &record);
    }
    for (const auto& record : catalog.assets) {
        if (cancelled.load())
            return Result<ProjectAssetSnapshot>::Err(ErrorCode::OperationCancelled,
                                                     "Asset presentation query cancelled",
                                                     ErrorSubsystem::Editor);
        DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(record.sourcePath));
        auto extension = path.extension().string();
        std::ranges::transform(extension, extension.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (extension != ".ductbake")
            continue;
        BakedLightingAsset bake{.sourcePath = record.sourcePath,
                                .assetId = record.assetId.value_or(core::AssetId{}),
                                .kind = record.artifact ? record.artifact->kind
                                                        : resource::AssetKindId{}};
        if (record.presence == asset_database::AssetSourcePresence::Present ||
            record.presence == asset_database::AssetSourcePresence::Trashed) {
            auto recipe =
                ReadCatalogSource(catalog, record, asset_database::kMaxLightingBakeRecipeBytes)
                    .AndThen(asset_database::InspectLightingBakeRecipe);
            if (recipe.IsOk()) {
                bake.kind = recipe.Unwrap().kind;
                bake.sourceScene = recipe.Unwrap().sourceScene;
                bake.entityId = recipe.Unwrap().entity;
            } else {
                bake.diagnostic = std::string(recipe.GetError().Message());
            }
        } else {
            bake.diagnostic = "Baked lighting source is not available";
        }
        if (bake.kind == resource::asset_kind_ids::kIrradianceVolume)
            bake.name = "Missing Volume";
        else if (bake.kind == resource::asset_kind_ids::kReflectionProbe)
            bake.name = "Missing Probe";
        snapshot.bakedLighting.push_back(std::move(bake));
    }
    auto& bakes = snapshot.bakedLighting;
    std::ranges::sort(bakes, [](const auto& a, const auto& b) {
        return std::tie(a.sourceScene.hi, a.sourceScene.lo) <
               std::tie(b.sourceScene.hi, b.sourceScene.lo);
    });
    for (std::size_t first = 0; first < bakes.size();) {
        const auto sceneId = bakes[first].sourceScene;
        auto end = first + 1;
        while (end < bakes.size() && bakes[end].sourceScene == sceneId)
            ++end;
        const auto group = std::span(bakes).subspan(first, end - first);
        first = end;
        if (sceneId.IsNull())
            continue;
        const auto source = scenes.find(sceneId);
        if (source == scenes.end()) {
            for (auto& item : group)
                item.diagnostic = "Missing Scene: baked result's source Scene is unavailable";
            continue;
        }
        auto names = ReadCatalogSource(catalog, *source->second, kMaxSceneFileBytes)
                         .AndThen(scene::ReadEntityNames);
        if (names.IsOk()) {
            ResolveBakedLightingNames(sceneId, names.Unwrap(), group);
        } else {
            for (auto& item : group)
                item.diagnostic =
                    "Scene names unavailable: " + std::string(names.GetError().Message());
        }
        if (cancelled.load())
            return Result<ProjectAssetSnapshot>::Err(ErrorCode::OperationCancelled,
                                                     "Asset presentation query cancelled",
                                                     ErrorSubsystem::Editor);
    }
    return Result<ProjectAssetSnapshot>::Ok(std::move(snapshot));
}

auto ProjectAssets::FindLightingBakeScene(core::AssetId scene) const
    -> const asset_database::CatalogRecord* {
    if (scene.IsNull() || !snapshot_)
        return nullptr;
    const auto& records = snapshot_->catalog.assets;
    const auto source = std::ranges::find_if(records, [&](const auto& record) {
        return record.assetId == scene && record.nativeAuthoredSource &&
               record.identity == asset_database::AssetIdentityState::Valid &&
               record.presence == asset_database::AssetSourcePresence::Present;
    });
    return source != records.end() ? &*source : nullptr;
}

auto ProjectAssets::ReadLightingBakeTargets(core::AssetId sourceScene) const
    -> Result<std::vector<asset_database::LightingBakeTarget>> {
    std::vector<asset_database::LightingBakeTarget> result;
    if (!snapshot_)
        return Result<std::vector<asset_database::LightingBakeTarget>>::Ok(std::move(result));
    const auto& catalog = snapshot_->catalog;
    for (const auto& record : catalog.assets) {
        if (record.presence != asset_database::AssetSourcePresence::Present)
            continue;
        DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(record.sourcePath));
        if (path.extension() != ".ductbake")
            continue;
        DUCT_TRY_ASSIGN(auto bytes, ReadBinaryFile(catalog.projectRoot / path,
                                                   asset_database::kMaxLightingBakeRecipeBytes));
        DUCT_TRY_ASSIGN(auto recipe, asset_database::InspectLightingBakeRecipe(bytes));
        if (recipe.sourceScene == sourceScene) {
            if (!record.assetId || record.identity != asset_database::AssetIdentityState::Valid)
                return Result<std::vector<asset_database::LightingBakeTarget>>::Err(
                    ErrorCode::InvalidData, "Bake recipe has no valid catalog identity",
                    ErrorSubsystem::Editor);
            result.push_back({path, *record.assetId, sourceScene, recipe.entity, recipe.kind,
                              std::move(recipe.inputRevision)});
        }
    }
    return Result<std::vector<asset_database::LightingBakeTarget>>::Ok(std::move(result));
}

auto ProjectAssets::PrepareLightingBakeTargets(core::AssetId sourceScene,
                                               std::span<const core::SceneEntityId> probes,
                                               resource::AssetKindId kind)
    -> Result<std::vector<asset_database::LightingBakeTarget>> {
    DUCT_TRY(ValidateWriteAdmission());
    const auto& catalog = Snapshot()->catalog;
    const auto* source = FindLightingBakeScene(sourceScene);
    if (!source)
        return Result<std::vector<asset_database::LightingBakeTarget>>::Err(
            ErrorCode::InvalidData, "Bake source is not a registered project Scene",
            ErrorSubsystem::Editor);
    std::unordered_map<core::SceneEntityId, asset_database::LightingBakeTarget,
                       core::SceneEntityIdHash>
        recipes;
    DUCT_TRY_ASSIGN(auto existingTargets, ReadLightingBakeTargets(sourceScene));
    for (auto& target : existingTargets)
        if (target.kind == kind)
            recipes.try_emplace(target.entity, std::move(target));
    DUCT_TRY_ASSIGN(auto scenePath, io::PathFromUtf8(source->sourcePath));
    auto folderName = scenePath.stem();
    folderName += "_Lighting";
    const auto folder = catalog.projectRoot / scenePath.parent_path() / folderName;
    std::vector<asset_database::LightingBakeTarget> result;
    for (const auto probe : probes) {
        const auto existing = recipes.find(probe);
        const auto filename =
            std::string(kind == resource::asset_kind_ids::kIrradianceVolume ? "Irradiance Volume "
                                                                            : "Reflection Probe ") +
            core::FormatGuid(sourceScene) + "_" + core::FormatGuid(probe) + ".ductbake";
        DUCT_TRY_ASSIGN(auto filenamePath, io::PathFromUtf8(filename));
        if (existing != recipes.end()) {
            result.push_back(existing->second);
        } else {
            result.push_back({(folder / filenamePath).lexically_relative(catalog.projectRoot),
                              core::GenerateAssetIdV4(), sourceScene, probe, kind});
        }
        // WriteSession revalidates containment, identity and concurrent file changes on the
        // worker. Do not rescan project identity once per probe on the owner thread.
    }
    return Result<std::vector<asset_database::LightingBakeTarget>>::Ok(std::move(result));
}

auto ProjectAssets::PublishLightingBake(
    std::vector<asset_database::LightingBakeTarget> targets,
    std::vector<resource::ReflectionProbeData> probes, std::uint32_t sampleCount,
    const std::function<void(asset_database::CommitStage, std::size_t)>& observe,
    resource::IrradianceVolumeData irradiance)
    -> Result<std::shared_ptr<const AssetOperationReceipt>> {
    DUCT_TRY(ValidateWriteAdmission());
    if (!registry_)
        return Result<std::shared_ptr<const AssetOperationReceipt>>::Err(
            ErrorCode::NotInitialized, "Bake publication requires runtime asset adoption",
            ErrorSubsystem::Editor);
    std::vector<asset_database::LightingBakeSourceAsset> sources;
    std::unordered_set<core::AssetId, core::AssetIdHash> seen;
    for (const auto& probe : probes) {
        if (!probe)
            return Result<std::shared_ptr<const AssetOperationReceipt>>::Err(
                ErrorCode::InvalidData, "Bake publication requires complete immutable data",
                ErrorSubsystem::Editor);
        for (const auto id : probe->sourceAssets) {
            if (!seen.insert(id).second)
                continue;
            DUCT_TRY_ASSIGN(auto path, registry_->GetPath(id));
            sources.push_back({id, std::string(path)});
        }
    }
    if (irradiance)
        for (const auto id : irradiance->sourceAssets) {
            if (!seen.insert(id).second)
                continue;
            DUCT_TRY_ASSIGN(auto path, registry_->GetPath(id));
            sources.push_back({id, std::string(path)});
        }
    const auto root = project_->projectRoot, content = project_->contentRoot;
    auto completion = std::make_shared<AssetOperationReceipt>();
    DUCT_TRY(SubmitWrite(
        [root, content, targets = std::move(targets), probes = std::move(probes),
         sources = std::move(sources), sampleCount, observe, irradiance = std::move(irradiance)](
            const std::atomic_bool& cancelled) -> Result<WriteResult> {
            DUCT_TRY_ASSIGN(auto publication, asset_database::PublishLightingBake(
                                                  root, content, targets, probes, sampleCount,
                                                  sources, cancelled, observe, irradiance));
            return Result<WriteResult>::Ok({std::move(publication.commit.cleanupDiagnostic),
                                            std::move(publication.artifacts)});
        },
        false, completion));
    return Result<std::shared_ptr<const AssetOperationReceipt>>::Ok(std::move(completion));
}
} // namespace duct::editor
