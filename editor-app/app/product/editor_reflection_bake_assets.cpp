#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "editor_project_assets.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/resource/asset_registry.h"
#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace duct::editor {
auto ProjectAssets::PrepareReflectionBakeTargets(core::AssetId sourceScene,
                                                 std::span<const core::SceneEntityId> probes)
    -> Result<std::vector<asset_database::ReflectionBakeTarget>> {
    DUCT_TRY(ValidateWriteAdmission());
    const auto& catalog = Snapshot()->catalog;
    const auto source = std::ranges::find_if(catalog.assets, [&](const auto& record) {
        return record.assetId == sourceScene && record.nativeAuthoredSource &&
               record.identity == asset_database::AssetIdentityState::Valid &&
               record.presence == asset_database::AssetSourcePresence::Present;
    });
    if (source == catalog.assets.end())
        return Result<std::vector<asset_database::ReflectionBakeTarget>>::Err(
            ErrorCode::InvalidData, "Bake source is not a registered project Scene",
            ErrorSubsystem::Editor);
    std::unordered_map<core::SceneEntityId, asset_database::ReflectionBakeTarget,
                       core::SceneEntityIdHash>
        recipes;
    for (const auto& record : catalog.assets) {
        if (record.presence != asset_database::AssetSourcePresence::Present)
            continue;
        DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(record.sourcePath));
        if (path.extension() != ".ductbake")
            continue;
        DUCT_TRY_ASSIGN(auto bytes, ReadBinaryFile(catalog.projectRoot / path,
                                                   asset_database::kMaxReflectionBakeRecipeBytes));
        DUCT_TRY_ASSIGN(auto recipe, asset_database::InspectReflectionBakeRecipe(bytes));
        if (recipe.sourceScene == sourceScene) {
            if (!record.assetId || record.identity != asset_database::AssetIdentityState::Valid)
                return Result<std::vector<asset_database::ReflectionBakeTarget>>::Err(
                    ErrorCode::InvalidData, "Bake recipe has no valid catalog identity",
                    ErrorSubsystem::Editor);
            recipes.try_emplace(recipe.probeId,
                                asset_database::ReflectionBakeTarget{path, *record.assetId,
                                                                     sourceScene, recipe.probeId});
        }
    }
    DUCT_TRY_ASSIGN(auto scenePath, io::PathFromUtf8(source->sourcePath));
    auto folderName = scenePath.stem();
    folderName += "_Lighting";
    const auto folder = catalog.projectRoot / scenePath.parent_path() / folderName;
    std::vector<asset_database::ReflectionBakeTarget> result;
    for (const auto probe : probes) {
        const auto existing = recipes.find(probe);
        const auto filename = "Reflection Probe " + core::FormatGuid(sourceScene) + "_" +
                              core::FormatGuid(probe) + ".ductbake";
        DUCT_TRY_ASSIGN(auto filenamePath, io::PathFromUtf8(filename));
        if (existing != recipes.end()) {
            result.push_back(existing->second);
        } else {
            result.push_back({(folder / filenamePath).lexically_relative(catalog.projectRoot),
                              core::GenerateAssetIdV4(), sourceScene, probe});
        }
        // WriteSession revalidates containment, identity and concurrent file changes on the
        // worker. Do not rescan project identity once per probe on the owner thread.
    }
    return Result<std::vector<asset_database::ReflectionBakeTarget>>::Ok(std::move(result));
}

auto ProjectAssets::PublishReflectionBake(
    std::vector<asset_database::ReflectionBakeTarget> targets,
    std::vector<resource::ReflectionProbeData> probes, std::uint32_t sampleCount,
    const std::function<void(asset_database::CommitStage, std::size_t)>& observe)
    -> Result<std::shared_ptr<const AssetOperationReceipt>> {
    DUCT_TRY(ValidateWriteAdmission());
    if (!registry_)
        return Result<std::shared_ptr<const AssetOperationReceipt>>::Err(
            ErrorCode::NotInitialized, "Bake publication requires runtime asset adoption",
            ErrorSubsystem::Editor);
    std::vector<asset_database::ReflectionBakeSourceAsset> sources;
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
    const auto root = project_->projectRoot, content = project_->contentRoot;
    auto completion = std::make_shared<AssetOperationReceipt>();
    DUCT_TRY(SubmitWrite(
        [root, content, targets = std::move(targets), probes = std::move(probes),
         sources = std::move(sources), sampleCount,
         observe](const std::atomic_bool& cancelled) -> Result<WriteResult> {
            DUCT_TRY_ASSIGN(auto publication, asset_database::PublishReflectionBake(
                                                  root, content, targets, probes, sampleCount,
                                                  sources, cancelled, observe));
            return Result<WriteResult>::Ok({std::move(publication.commit.cleanupDiagnostic),
                                            std::move(publication.artifacts)});
        },
        false, completion));
    return Result<std::shared_ptr<const AssetOperationReceipt>>::Ok(std::move(completion));
}
} // namespace duct::editor
