#pragma once
#include "engine/resource/asset_manifest.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "project_asset_write_session.h"

#include <cstddef>
#include <span>
#include <vector>

namespace duct::asset_database {
inline constexpr std::size_t kMaxReflectionBakeRecipeBytes = 1024U * 1024U;

struct ReflectionBakeRecipeReferences {
    core::AssetId sourceScene{};
    core::SceneEntityId probeId{};
    std::vector<core::AssetId> sourceAssets;
};
// Validates the recipe schema before exposing its persistent source references.
[[nodiscard]] auto InspectReflectionBakeRecipe(std::span<const std::byte> bytes)
    -> Result<ReflectionBakeRecipeReferences>;

struct ReflectionBakeTarget {
    std::filesystem::path sourcePath; // Project-relative .ductbake recipe, not the published cube.
    core::AssetId assetId{};
    core::AssetId sourceScene{};
    core::SceneEntityId probeId{};
};
struct ReflectionBakeSourceAsset {
    core::AssetId assetId{};
    std::string publishedPath;
};
struct ReflectionBakePublication {
    CommitOutcome commit;
    std::vector<resource::ManifestEntry> artifacts;
};
// Preparation establishes an identity in memory; only PublishReflectionBake writes it.
[[nodiscard]] auto PrepareReflectionBakeTarget(const std::filesystem::path& projectRoot,
                                               const std::filesystem::path& contentRoot,
                                               const std::filesystem::path& recipe,
                                               core::AssetId sourceScene,
                                               core::SceneEntityId probeId)
    -> Result<ReflectionBakeTarget>;
[[nodiscard]] auto PublishReflectionBake(
    const std::filesystem::path& projectRoot, const std::filesystem::path& contentRoot,
    std::span<const ReflectionBakeTarget> targets,
    std::span<const resource::ReflectionProbeData> probes, std::uint32_t sampleCount,
    std::span<const ReflectionBakeSourceAsset> sourceAssets, const std::atomic_bool& cancelled,
    const std::function<void(CommitStage, std::size_t)>& observe = {})
    -> Result<ReflectionBakePublication>;
} // namespace duct::asset_database
