#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

enum class EditorHierarchyAddressKind : std::uint8_t {
    SceneRoot,
    Entity,
};

struct EditorHierarchyAddress {
    EditorHierarchyAddressKind kind = EditorHierarchyAddressKind::SceneRoot;
    core::SceneEntityId entity{};

    bool operator==(const EditorHierarchyAddress&) const = default;
};

struct EditorHierarchyUiState {
    EditorSceneHierarchyTab activeTab = EditorSceneHierarchyTab::Scene;
    std::string filter{};
    float scrollOffset = 0.0F;
    bool sceneRootExpanded = true;
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> collapsedEntities{};
};

struct EditorHierarchyCapabilities {
    bool layers = false;
    bool selectionSets = false;
    bool visibility = false;
    bool locking = false;
};

struct EditorHierarchyProjectorInput {
    const scene::SceneWorld* sceneWorld = nullptr;
    EditorProductFrameView frame{};
    const EditorHierarchyUiState* uiState = nullptr;
    EditorHierarchyCapabilities capabilities{};
};

class EditorHierarchyProjection final {
  public:
    [[nodiscard]] static auto Project(const EditorHierarchyProjectorInput& input)
        -> Result<EditorHierarchyProjection>;

    EditorHierarchyProjection(const EditorHierarchyProjection&) = delete;
    auto operator=(const EditorHierarchyProjection&) -> EditorHierarchyProjection& = delete;
    EditorHierarchyProjection(EditorHierarchyProjection&& other) noexcept;
    auto operator=(EditorHierarchyProjection&& other) noexcept -> EditorHierarchyProjection&;

    [[nodiscard]] auto Model() const noexcept -> const EditorSceneHierarchyModel&;
    [[nodiscard]] auto Resolve(EditorUiKey key) const -> Result<EditorHierarchyAddress>;

  private:
    struct RowStorage {
        EditorUiKey key{};
        EditorHierarchyAddress address{};
        std::string label{};
        std::size_t depth = 0;
        EditorSceneHierarchyRowKind kind = EditorSceneHierarchyRowKind::Object;
        bool expandable = false;
        bool expanded = false;
        bool selected = false;
        bool selectable = true;
        bool visibilityActionEnabled = false;
        bool lockActionEnabled = false;
    };

    EditorHierarchyProjection() = default;
    void RebuildViews();

    EditorSceneHierarchyTab activeTab_ = EditorSceneHierarchyTab::Scene;
    std::array<bool, 3> tabEnabled_{true, false, false};
    std::string filter_{};
    float scrollOffset_ = 0.0F;
    std::vector<RowStorage> rowStorage_{};
    std::vector<EditorSceneHierarchyRowModel> rows_{};
    EditorSceneHierarchyModel model_{};
};

[[nodiscard]] auto ValidateEditorHierarchyUiState(const EditorHierarchyUiState& state)
    -> Result<void>;

} // namespace duct::editor
