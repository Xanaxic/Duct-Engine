#pragma once
#include "editor_project_assets.h"
#include "tools/asset_database/reflection_bake_package.h"

namespace duct::editor {
// Explicit author action. Never changes the Scene's published reflection reference.
[[nodiscard]] auto
CreateReflectionBakeTarget(ProjectAssets& assets, const std::filesystem::path& recipe,
                           core::AssetId sourceScene, core::SceneEntityId probeId)
    -> Result<asset_database::ReflectionBakeTarget>;
[[nodiscard]] auto PublishReflectionBake(
    ProjectAssets& assets, std::span<const asset_database::ReflectionBakeTarget> targets,
    std::span<const resource::ReflectionProbeResourceDesc> probes, std::uint32_t sampleCount,
    const resource::AssetRegistry& sourceAssets, const std::atomic_bool& cancelled,
    const std::function<void(asset_database::CommitStage, std::size_t)>& observe = {})
    -> Result<void>;
} // namespace duct::editor
