#pragma once

#include "editor_dock_region.h"
#include "editor_ids.h"
#include "editor_workspace_kind.h"
#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

struct EditorPaneTypeIdTag;
using EditorPaneTypeId = EditorRuntimeId<EditorPaneTypeIdTag>;

inline constexpr std::string_view kEditorSceneViewportStableKey = "scene.viewport";
inline constexpr std::string_view kEditorToolStationStableKey = "scene.tool_station";
inline constexpr std::string_view kEditorHierarchyStableKey = "scene.hierarchy";
inline constexpr std::string_view kEditorInspectorStableKey = "scene.inspector";
inline constexpr std::string_view kEditorAssetBrowserStableKey = "scene.asset_browser";
inline constexpr std::string_view kEditorConsoleStableKey = "scene.console";
inline constexpr std::string_view kEditorOutputLogStableKey = "scene.output_log";

class EditorPaneStableKey final {
  public:
    EditorPaneStableKey() = default;
    explicit EditorPaneStableKey(std::string value) noexcept : value_(std::move(value)) {}
    explicit EditorPaneStableKey(std::string_view value) : value_(value) {}

    [[nodiscard]] auto Empty() const noexcept -> bool { return value_.empty(); }
    [[nodiscard]] auto Value() const noexcept -> const std::string& { return value_; }
    [[nodiscard]] auto View() const noexcept -> std::string_view { return value_; }

    friend auto operator<=>(const EditorPaneStableKey&, const EditorPaneStableKey&) = default;

  private:
    std::string value_{};
};

enum class EditorPaneCategory : std::uint8_t {
    Utility,
    Panel,
};

enum class EditorPaneMultiplicity : std::uint8_t {
    SinglePerWorkspace,
    MultiplePerWorkspace,
};

enum class EditorPaneReturnAnchorPolicy : std::uint8_t {
    PreviousDockOrPreset,
    PresetOnly,
};

struct EditorPaneDockCapabilities {
    bool canClose = true;
    bool canTab = true;
    bool canSplit = true;
    bool canFloat = false;
};

struct EditorPaneSizeContract {
    float ideal = 0.0F;
    float usableMinimum = 0.0F;
    float emergencyMinimum = 0.0F;
};

struct EditorPaneDefaultPlacement {
    EditorWorkspaceKind workspace = EditorWorkspaceKind::Scene;
    EditorDockRegion region = EditorDockRegion::Panels;
    dgui::DguiDockSemanticNodeId semanticNode{};
    std::size_t tabIndex = 0;
};

struct EditorPaneDescriptor {
    EditorPaneStableKey stableKey{};
    std::string title{};
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorPanel;
    EditorPaneCategory category = EditorPaneCategory::Panel;
    EditorPaneMultiplicity multiplicity = EditorPaneMultiplicity::SinglePerWorkspace;
    EditorPaneDockCapabilities capabilities{};
    EditorPaneSizeContract sizeContract{};
    EditorPaneDefaultPlacement defaultPlacement{};
    EditorPaneReturnAnchorPolicy returnAnchorPolicy =
        EditorPaneReturnAnchorPolicy::PreviousDockOrPreset;
    bool ownsContentScrolling = true;
};

struct EditorPaneLayoutContract {
    EditorPaneStableKey stableKey{};
    std::string title{};
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorPanel;
    EditorDockRegion region = EditorDockRegion::Documents;
    EditorPaneMultiplicity multiplicity = EditorPaneMultiplicity::SinglePerWorkspace;
    bool canClose = true;
    bool canFloat = false;
    bool ownsContentScrolling = true;
    EditorPaneDefaultPlacement defaultPlacement{};
    EditorPaneReturnAnchorPolicy returnAnchorPolicy =
        EditorPaneReturnAnchorPolicy::PreviousDockOrPreset;
};

[[nodiscard]] auto MakeEditorPaneStableKey(std::string_view value) -> EditorPaneStableKey;
[[nodiscard]] auto IsEditorSceneViewportStableKey(const EditorPaneStableKey& key) noexcept -> bool;
[[nodiscard]] auto IsEditorToolStationStableKey(const EditorPaneStableKey& key) noexcept -> bool;
[[nodiscard]] auto IsReservedEditorPaneStableKey(const EditorPaneStableKey& key) noexcept -> bool;
[[nodiscard]] auto IsValidEditorPaneCategory(EditorPaneCategory category) noexcept -> bool;
[[nodiscard]] auto EditorPaneCategoryRegion(EditorPaneCategory category)
    -> Result<EditorDockRegion>;
[[nodiscard]] auto SceneViewportLayoutContract() -> EditorPaneLayoutContract;
[[nodiscard]] auto LayoutContractFromDescriptor(const EditorPaneDescriptor& descriptor)
    -> EditorPaneLayoutContract;

} // namespace duct::editor

template <> struct std::hash<duct::editor::EditorPaneStableKey> {
    [[nodiscard]] auto operator()(const duct::editor::EditorPaneStableKey& key) const noexcept
        -> std::size_t {
        return std::hash<std::string>{}(key.Value());
    }
};
