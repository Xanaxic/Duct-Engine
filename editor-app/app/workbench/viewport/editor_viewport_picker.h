#pragma once

#include "editor-app/app/workbench/viewport/picking/mesh_pick_bvh.h"
#include "engine/core/error/error.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/resource/resource_handle.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::resource {
class AssetRegistry;
class Registry;
} // namespace duct::resource

namespace duct::scene {
class World;
} // namespace duct::scene

namespace duct::editor {

class ViewportController;

struct BoundsFraming {
    math::float3 position{};
    float radius = 0.0F;
    float distance = 0.0F;
};

[[nodiscard]] auto FrameCameraBounds(const math::AABB& bounds, math::float3 forward,
                                     float horizontalFov, float verticalFov, float minimumRadius)
    -> BoundsFraming;

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // float4x4 alignment padding is required
#endif
struct ViewportPickRequest {
    dgui::Vec2 pointerScreen{};
    dgui::Rect imageRect{};
    math::float4x4 inverseViewProjection{};
    bool iconsVisible = false;
    std::vector<core::SceneEntityId> reflectionProbePreviews{};
    math::float3 cameraPosition{};
    float iconScale = 1.0F;
    const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>* hidden = nullptr;
    const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>* locked = nullptr;
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

enum class ViewportPickKind { Mesh, Marker };

struct ViewportPickHit {
    core::SceneEntityId entityId{};
    math::float3 worldPosition{};
    float worldDistance = 0.0F;
    ViewportPickKind kind = ViewportPickKind::Mesh;
    std::optional<math::float3> worldNormal;
};

enum class ViewportEntityMarkerKind { Light, ReflectionProbe, IrradianceVolume };
struct ViewportMarkerLight {
    math::float3 emissionDirection{};
    math::float3 color{};
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorLight;
    bool enabled = true;
};
struct ViewportEntityMarker {
    core::SceneEntityId entityId{};
    math::float3 worldPosition{};
    ViewportEntityMarkerKind kind = ViewportEntityMarkerKind::Light;
    std::optional<ViewportMarkerLight> light;
    dgui::Rect rect{};
    dgui::Rect hitRect{};
    float depth = 0.0F;
    float hitRadius = 0.0F;
    float cameraDistance = 0.0F;
    bool selectable = true;
};

// Screen coordinates use the supplied image rect and scale. Light icons ignore scene depth;
// probe spheres are depth-tested by Forward. Result order is back to front.
[[nodiscard]] auto ProjectViewportEntityMarkers(
    const scene::World& world, const math::float4x4& viewProjection, dgui::Rect imageRect,
    float iconScale, const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>* hidden,
    const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>* locked,
    std::span<const core::SceneEntityId> previews = {}, bool iconsVisible = true,
    math::float3 cameraPosition = {}) -> std::vector<ViewportEntityMarker>;

[[nodiscard]] auto
HitViewportEntityMarker(std::span<const ViewportEntityMarker> icons, dgui::Vec2 pointer,
                        const math::float4x4& inverseViewProjection, dgui::Rect imageRect) noexcept
    -> const ViewportEntityMarker*;

// Clips in homogeneous space before division; native drawing still clips to the view rect.
[[nodiscard]] auto ProjectViewportEdge(math::float3 start, math::float3 end,
                                       const math::float4x4& viewProjection, dgui::Rect imageRect)
    -> std::optional<std::pair<dgui::Vec2, dgui::Vec2>>;

struct ViewportPickResult {
    std::optional<ViewportPickHit> hit{};
    std::optional<Error> unresolvedMesh{};
};

enum class ViewportLmbOwner : std::uint8_t {
    None = 0,
    Gizmo,
    Chrome,
    Navigation,
    Create,
    Picker,
};

struct ViewportLmbFacts {
    bool interactionEnabled = true;
    bool gizmoUsing = false;
    bool gizmoHovered = false;
    bool chromeClaimed = false;
    bool navigationCaptured = false;
    bool createToolActive = false;
    bool pickToolActive = false;
    bool scenePreviewAvailable = true;
    bool primaryPointerPressed = false;
    bool pointerInImage = false;
};

struct ViewportPointerSelectionRequest {
    dgui::Rect imageRect{};
    float dpiScale = 1.0F;
    float iconScale = 1.0F;
    dgui::InputState input{};
    bool interactionEnabled = true;
    // Native hover ownership of imageRect, supplied by the product input boundary.
    bool pointerOwned = false;
    bool chromeClaimed = false;
    bool scenePreviewAvailable = true;
    // Surface-local overlay claim for this frame: real Gizmo hit-test results from the overlay
    // pass. The product arbitration consumes this instead of re-reading the tool manager.
    scene_viewport::OverlayResult gizmoClaim{};
    std::size_t slot = 0;
};

[[nodiscard]] auto ResolveViewportLmbOwner(const ViewportLmbFacts& facts) noexcept
    -> ViewportLmbOwner;

[[nodiscard]] auto ViewportToolPicksOnClick(std::string_view toolName) noexcept -> bool;
[[nodiscard]] auto ViewportToolPlacesOnClick(std::string_view toolName) noexcept -> bool;
[[nodiscard]] auto ViewportToolDrawsGizmo(std::string_view toolName) noexcept -> bool;

class ViewportPicker final {
  public:
    [[nodiscard]] auto Pick(const ViewportPickRequest& request, scene::World& world,
                            resource::AssetRegistry& assets, resource::Registry& resources)
        -> Result<ViewportPickResult>;
    void PruneUnloadedMeshes(const resource::Registry& resources);

  private:
    using MeshHandle = resource::Handle<resource::MeshResource>;
    std::unordered_map<MeshHandle, MeshPickBvh, MeshHandle::Hash> meshTrees_;
    const resource::Registry* cacheRegistry_ = nullptr;
    std::uint64_t unloadedMeshesAtPrune_ = 0;
};

enum class ViewportFrameScope : std::uint8_t {
    Selected,
    All,
};

/// Selected includes root subtrees; an empty selection leaves the camera unchanged.
[[nodiscard]] auto FrameViewportScene(ViewportController& viewport, const scene::World& world,
                                      resource::AssetRegistry& assets,
                                      resource::Registry& resources, ViewportFrameScope scope,
                                      std::span<const core::SceneEntityId> selected)
    -> Result<void>;

} // namespace duct::editor
