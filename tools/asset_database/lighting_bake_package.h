#pragma once
#include "engine/resource/asset_manifest.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "project_asset_write_session.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace duct::asset_database {
inline constexpr std::size_t kMaxLightingBakeRecipeBytes = 1024U * 1024U;

inline constexpr auto kLightmapSamplingProfile = "sobol-paired-pilot.v1";
inline constexpr auto kLightmapDenoiserProfile = "dual-signal-atrous.v1";

struct LightmapRecipeQuality {
    float texelsPerMeter = 16.0F;
    std::uint32_t pageEdge = 2048;
    std::uint32_t samplePairs = 64;           // Maximum production pairs, excluding pilot.
    std::optional<std::uint32_t> qualityTier; // 0 Preview, 1 Final; missing for older recipes.
    std::uint32_t pilotPairs = 0;
};

struct LightingBakeRecipeReferences {
    core::AssetId sourceScene{};
    core::SceneEntityId entity{};
    resource::AssetKindId kind = resource::asset_kind_ids::kReflectionProbe;
    std::vector<core::AssetId> sourceAssets;
    std::string inputRevision;
    std::optional<LightmapRecipeQuality> lightmapQuality;
};
// Validates the recipe schema before exposing its persistent source references.
[[nodiscard]] auto InspectLightingBakeRecipe(std::span<const std::byte> bytes)
    -> Result<LightingBakeRecipeReferences>;

struct LightingBakeTarget {
    std::filesystem::path sourcePath; // Project-relative .ductbake recipe, not the published cube.
    core::AssetId assetId{};
    core::AssetId sourceScene{};
    core::SceneEntityId entity{};
    resource::AssetKindId kind = resource::asset_kind_ids::kReflectionProbe;
    std::string inputRevision;
    std::optional<LightmapRecipeQuality> lightmapQuality;
};
struct LightingBakeSourceAsset {
    core::AssetId assetId{};
    std::string publishedPath;
};
struct LightingBakePublication {
    CommitOutcome commit;
    std::vector<resource::ManifestEntry> artifacts;
};
// Preparation establishes an identity in memory; only PublishLightingBake writes it.
[[nodiscard]] auto PrepareLightingBakeTarget(
    const std::filesystem::path& projectRoot, const std::filesystem::path& contentRoot,
    const std::filesystem::path& recipe, core::AssetId sourceScene, core::SceneEntityId probeId,
    resource::AssetKindId kind = resource::asset_kind_ids::kReflectionProbe)
    -> Result<LightingBakeTarget>;
[[nodiscard]] auto PrepareSurfaceLightmapBakeTarget(const std::filesystem::path& projectRoot,
                                                    const std::filesystem::path& contentRoot,
                                                    const std::filesystem::path& scenePath,
                                                    core::AssetId sourceScene)
    -> Result<LightingBakeTarget>;
[[nodiscard]] auto PublishLightingBake(
    const std::filesystem::path& projectRoot, const std::filesystem::path& contentRoot,
    std::span<const LightingBakeTarget> targets,
    std::span<const resource::ReflectionProbeData> probes, std::uint32_t sampleCount,
    std::span<const LightingBakeSourceAsset> sourceAssets, const std::atomic_bool& cancelled,
    const std::function<void(CommitStage, std::size_t)>& observe = {},
    std::span<const resource::IrradianceVolumeData> irradiance = {},
    const std::optional<resource::LightmapResourceDesc>& lightmap = std::nullopt,
    std::string_view lightmapSourceRevision = {}) -> Result<LightingBakePublication>;
} // namespace duct::asset_database
