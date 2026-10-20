#include "editor_reflection_bake_assets.h"
#include "engine/core/error/result_macros.h"
#include <algorithm>

namespace duct::editor {
auto CreateReflectionBakeTarget(ProjectAssets& assets, const std::filesystem::path& recipe,
                                core::AssetId sourceScene, core::SceneEntityId probeId)
    -> Result<asset_database::ReflectionBakeTarget> {
    DUCT_TRY(assets.ValidateWriteAdmission());
    const auto& catalog = assets.Snapshot()->catalog;
    const auto source = std::ranges::find_if(catalog.assets, [&](const auto& record) {
        return record.assetId == sourceScene && record.nativeAuthoredSource &&
               record.identity == asset_database::AssetIdentityState::Valid &&
               record.presence == asset_database::AssetSourcePresence::Present;
    });
    if (source == catalog.assets.end())
        return Result<asset_database::ReflectionBakeTarget>::Err(
            ErrorCode::InvalidData, "Bake source is not a registered project Scene",
            ErrorSubsystem::Editor);
    DUCT_TRY_ASSIGN(auto created,
                    asset_database::CreateReflectionBakeTarget(
                        catalog.projectRoot, catalog.contentRoot, recipe, sourceScene, probeId));
    if (created.publication)
        assets.NotifyAuthoredSourceCommitted(std::move(created.publication->cleanupDiagnostic));
    return Result<asset_database::ReflectionBakeTarget>::Ok(std::move(created.target));
}
auto PublishReflectionBake(
    ProjectAssets& assets, std::span<const asset_database::ReflectionBakeTarget> targets,
    std::span<const resource::ReflectionProbeResourceDesc> probes, std::uint32_t sampleCount,
    const resource::AssetRegistry& sourceAssets, const std::atomic_bool& cancelled,
    const std::function<void(asset_database::CommitStage, std::size_t)>& observe) -> Result<void> {
    DUCT_TRY(assets.ValidateWriteAdmission());
    DUCT_TRY_ASSIGN(auto committed, asset_database::PublishReflectionBake(
                                        assets.Snapshot()->catalog.projectRoot, targets, probes,
                                        sampleCount, sourceAssets, cancelled, observe));
    assets.NotifyAuthoredSourceCommitted(std::move(committed.cleanupDiagnostic));
    return Result<void>::Ok();
}
} // namespace duct::editor
