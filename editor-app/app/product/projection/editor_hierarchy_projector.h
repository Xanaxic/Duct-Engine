#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace duct::scene {
class World;
} // namespace duct::scene

namespace duct::editor {

enum class HierarchyAddressKind : std::uint8_t {
    SceneRoot,
    Entity,
};

struct HierarchyAddress {
    HierarchyAddressKind kind = HierarchyAddressKind::SceneRoot;
    core::SceneEntityId entity{};

    bool operator==(const HierarchyAddress&) const = default;
};

struct HierarchyNameEdit {
    core::SceneEntityId entity{};
    std::string draft{};
    bool focusRequested = false;
    std::uint64_t documentGeneration = 0;
};

struct HierarchyUiState {
    hierarchy::Tab activeTab = hierarchy::Tab::Scene;
    std::string filter{};
    float scrollOffset = 0.0F;
    bool sceneRootExpanded = true;
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> collapsedEntities{};
    std::optional<HierarchyNameEdit> nameEdit{};
    hierarchy::Sort sort = hierarchy::Sort::Manual;
    hierarchy::FilterMode filterMode = hierarchy::FilterMode::All;
    hierarchy::GestureState gesture{};
    std::uint64_t gestureDocumentGeneration = 0;
    std::optional<core::SceneEntityId> pulsingLock{};
    float pulseSeconds = 0.0F;
};

struct HierarchyCapabilities {
    bool layers = false;
    bool selectionSets = false;
    bool visibility = false;
    bool locking = false;
};

struct HierarchyProjectorInput {
    const scene::World* sceneWorld = nullptr;
    ProductFrameView frame{};
    const HierarchyUiState* uiState = nullptr;
    HierarchyCapabilities capabilities{};
    const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>* hidden = nullptr;
    const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>* locked = nullptr;
    bool readOnly = false;
};

class HierarchyProjection final {
  public:
    [[nodiscard]] static auto Project(const HierarchyProjectorInput& input)
        -> Result<HierarchyProjection>;

    HierarchyProjection(const HierarchyProjection&) = delete;
    auto operator=(const HierarchyProjection&) -> HierarchyProjection& = delete;
    HierarchyProjection(HierarchyProjection&& other) noexcept;
    auto operator=(HierarchyProjection&& other) noexcept -> HierarchyProjection&;

    [[nodiscard]] auto Model() const noexcept -> const hierarchy::Model&;
    [[nodiscard]] auto Resolve(UiKey key) const -> Result<HierarchyAddress>;

  private:
    struct RowStorage {
        UiKey key{};
        HierarchyAddress address{};
        std::string label{};
        std::size_t depth = 0;
        hierarchy::RowKind kind = hierarchy::RowKind::Object;
        bool expandable = false;
        bool expanded = false;
        bool selected = false;
        bool primary = false;
        bool visible = true;
        bool locked = false;
        bool selectable = true;
        bool visibilityActionEnabled = false;
        bool lockActionEnabled = false;
        bool editing = false;
        std::string editingName{};
        bool editingFocus = false;
        bool locallyHidden = false;
        bool inheritedHidden = false;
        bool inheritedLocked = false;
        std::optional<core::SceneEntityId> lockSource{};
        float lockPulseAlpha = 0.0F;
    };

    HierarchyProjection() = default;
    void RebuildViews();

    hierarchy::Tab activeTab_ = hierarchy::Tab::Scene;
    std::array<bool, 3> tabEnabled_{true, false, false};
    std::string filter_{};
    float scrollOffset_ = 0.0F;
    hierarchy::Sort sort_ = hierarchy::Sort::Manual;
    hierarchy::FilterMode filterMode_ = hierarchy::FilterMode::All;
    std::vector<RowStorage> rowStorage_{};
    std::vector<hierarchy::RowModel> rows_{};
    hierarchy::Model model_{};
};

[[nodiscard]] auto ValidateHierarchyUiState(const HierarchyUiState& state) -> Result<void>;

} // namespace duct::editor
