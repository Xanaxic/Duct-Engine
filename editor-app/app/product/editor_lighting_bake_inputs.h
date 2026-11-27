#pragma once

#include "engine/scene/scene_lightmaps.h"

#include "editor_lightmap_scene.h"
#include "editor_resource_lease.h"
#include "engine/core/error/result.h"
#include "engine/rendering/render_assets/environment/irradiance_probe_geometry.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/rendering/scene_renderer/scene_lightmap_mount.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/scene/components/reflection_probe.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::scene {
class ComputeWorldTransforms;
}

namespace duct::editor {

struct ReflectionLightmapInput {
    core::ArtifactId artifact{};
    std::string revision;
    std::uint32_t samplePairs = 0;
    std::optional<scene::LightmapBakeSettings> lightmapSettings;

    [[nodiscard]] static auto From(const scene::LightmapSet* mounted, std::string_view revision)
        -> ReflectionLightmapInput;
    auto operator==(const ReflectionLightmapInput&) const -> bool = default;
};

struct LightingBakeInputs {
    std::string irradiance;
    std::string reflections;
    std::string lightmaps;
    std::string reflectionScene;
    ReflectionLightmapInput reflectionLightmap;

    void SelectReflectionInputs(std::string_view irradianceIdentity,
                                ReflectionLightmapInput lightmap);
};
// Physical stage inputs, independent of names, editor state and output associations.
[[nodiscard]] auto CaptureLightingBakeInputs(
    scene::World& author, const resource::AssetRegistry& assets, resource::Registry& resources,
    std::string_view irradianceIdentity,
    std::optional<scene_renderer::RenderSceneEnvironmentFallback> environmentFallback = {},
    std::optional<ReflectionLightmapInput> selectedLightmap = {}) -> LightingBakeInputs;

// Owner-thread world clone and leases of immutable resource versions. The capture owner retains
// this object through its last GPU retirement.
class FrozenLightingScene final {
  public:
    explicit FrozenLightingScene(resource::Registry& resources);
    ~FrozenLightingScene();
    FrozenLightingScene(const FrozenLightingScene&) = delete;
    auto operator=(const FrozenLightingScene&) -> FrozenLightingScene& = delete;

    [[nodiscard]] static auto
    Freeze(const scene::World& author, const resource::AssetRegistry& assets,
           resource::Registry& resources,
           std::optional<scene_renderer::RenderSceneEnvironmentFallback> environmentFallback = {},
           std::string_view lightmapRevision = {},
           std::optional<RayBakeScene>* sharedRays = nullptr,
           std::uint8_t participation = render_runtime::kRayBakeLightmap)
        -> Result<std::unique_ptr<FrozenLightingScene>>;
    [[nodiscard]] auto SetMountedLightmap(scene_renderer::MountedSceneLightmap lightmap)
        -> Result<void>;
    [[nodiscard]] auto RenderWorld() noexcept -> scene_renderer::RenderSceneWorldDesc;
    [[nodiscard]] auto Scene() const noexcept -> const scene::World&;
    [[nodiscard]] auto Probes() const noexcept
        -> std::span<const resource::ReflectionProbeResourceDesc> {
        return probes_;
    }
    struct IrradianceVolume {
        core::SceneEntityId entity;
        resource::IrradianceGrid grid;
    };
    [[nodiscard]] auto IrradianceVolumes() const noexcept -> std::span<const IrradianceVolume> {
        return irradiance_;
    }
    struct ProbeLocation {
        const IrradianceVolume& volume;
        std::uint32_t index;
    };
    [[nodiscard]] auto LocateProbe(std::uint32_t index) const noexcept -> ProbeLocation;
    [[nodiscard]] auto SkyProbeCount() const noexcept -> std::uint32_t;
    void BuildProjectedQueries(const std::atomic_bool& cancelled);
    [[nodiscard]] auto IsInsideSolid(math::float3 position) const noexcept -> bool;
    struct InvalidProbe {
        core::SceneEntityId entity;
        scene::ReflectionProbeInvalidReason reason;
    };
    [[nodiscard]] auto InvalidProbes() const noexcept -> std::span<const InvalidProbe> {
        return invalidProbes_;
    }
    [[nodiscard]] auto SourceAssets() const noexcept -> std::span<const core::AssetId> {
        return sourceAssets_;
    }

  private:
    std::unique_ptr<ecs::World> world_;
    std::unique_ptr<scene::World> scene_;
    std::unique_ptr<scene::ComputeWorldTransforms> transforms_;
    ResourceLease resources_;
    std::vector<resource::ReflectionProbeResourceDesc> probes_;
    std::vector<core::AssetId> sourceAssets_;
    std::vector<InvalidProbe> invalidProbes_;
    std::vector<IrradianceVolume> irradiance_;
    struct ShellInput {
        math::float4x4 transform;
        const resource::MeshResource* mesh;
        std::vector<std::span<const std::uint32_t>> indices;
    };
    std::vector<ShellInput> shellInputs_;
    std::vector<render_assets::IrradianceSolid> solids_;
};

} // namespace duct::editor
