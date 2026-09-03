#pragma once

#include "engine/core/error/error.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // float4x4 alignment padding is required
#endif
struct EditorViewportPickRequest {
    dgui::DguiVec2 pointerScreen{};
    dgui::DguiRect imageRect{};
    math::float4x4 inverseViewProjection{};
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

struct EditorViewportPickHit {
    core::SceneEntityId entityId{};
    math::float3 worldPosition{};
    float worldDistance = 0.0F;
};

struct EditorViewportPickResult {
    std::optional<EditorViewportPickHit> hit{};
    std::optional<Error> unresolvedMesh{};
};

enum class EditorViewportLmbOwner : std::uint8_t {
    None = 0,
    Gizmo,
    Chrome,
    Navigation,
    Create,
    Picker,
};

struct EditorViewportLmbFacts {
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

struct EditorViewportPointerSelectionRequest {
    dgui::DguiRect imageRect{};
    float dpiScale = 1.0F;
    dgui::DguiInputState input{};
    bool interactionEnabled = true;
    bool chromeClaimed = false;
    bool scenePreviewAvailable = true;
    // Surface-local overlay claim for this frame: real Gizmo hit-test results from the overlay
    // pass. The product arbitration consumes this instead of re-reading the tool manager.
    EditorSceneViewportOverlayResult gizmoClaim{};
};

[[nodiscard]] auto ResolveEditorViewportLmbOwner(const EditorViewportLmbFacts& facts) noexcept
    -> EditorViewportLmbOwner;

[[nodiscard]] auto EditorViewportToolPicksOnClick(std::string_view toolName) noexcept -> bool;
[[nodiscard]] auto EditorViewportToolPlacesOnClick(std::string_view toolName) noexcept -> bool;

class EditorViewportPicker final {
  public:
    [[nodiscard]] auto Pick(const EditorViewportPickRequest& request, scene::SceneWorld& world,
                            resource::AssetRegistry& assets, resource::ResourceRegistry& resources)
        -> Result<EditorViewportPickResult>;
};

} // namespace duct::editor
