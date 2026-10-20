#pragma once
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "project_asset_write_session.h"

#include <cstddef>
#include <span>
#include <vector>

namespace duct::resource {
class AssetRegistry;
}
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
struct ReflectionBakeTargetCreation {
    ReflectionBakeTarget target;
    std::optional<CommitOutcome> publication;
};
[[nodiscard]] auto CreateReflectionBakeTarget(const std::filesystem::path& projectRoot,
                                              const std::filesystem::path& contentRoot,
                                              const std::filesystem::path& recipe,
                                              core::AssetId sourceScene,
                                              core::SceneEntityId probeId)
    -> Result<ReflectionBakeTargetCreation>;
[[nodiscard]] auto PublishReflectionBake(
    const std::filesystem::path& projectRoot, std::span<const ReflectionBakeTarget> targets,
    std::span<const resource::ReflectionProbeResourceDesc> probes, std::uint32_t sampleCount,
    const resource::AssetRegistry& sourceAssets, const std::atomic_bool& cancelled,
    const std::function<void(CommitStage, std::size_t)>& observe = {}) -> Result<CommitOutcome>;
} // namespace duct::asset_database
