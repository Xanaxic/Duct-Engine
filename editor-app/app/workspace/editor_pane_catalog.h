#pragma once

#include "editor_dock_region.h"
#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace duct::editor {

enum class EditorWorkspaceKind : std::uint8_t {
    Scene,
    Materials,
    Animation,
    Profiler,
};

enum class EditorPaneKind : std::uint8_t {
    SceneViewport,
    Hierarchy,
    Inspector,
    AssetBrowser,
    Console,
    OutputLog,
    MaterialGraph,
    MaterialPreview,
    MaterialParameters,
    MaterialNodeInspector,
    MaterialAssetPicker,
    RigPreview,
    TrackList,
    Timeline,
    CurveEditor,
    KeyInspector,
    FrameGraph,
    ThreadTimeline,
    Hotspots,
    FrameInspector,
};

enum class EditorPaneMultiplicity : std::uint8_t {
    SinglePerWorkspace,
    MultiplePerWorkspace,
};

enum class EditorPaneReturnAnchorPolicy : std::uint8_t {
    PreviousDockOrPreset,
    PresetOnly,
};

struct EditorPanePresetPlacement {
    EditorWorkspaceKind workspace = EditorWorkspaceKind::Scene;
    dgui::DguiDockSemanticNodeId semanticNode;
    std::size_t tabIndex = 0;
};

struct EditorPaneDefinition {
    EditorPaneKind kind = EditorPaneKind::SceneViewport;
    std::string stableName;
    std::string title;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorPanel;
    EditorDockRegion region = EditorDockRegion::Documents;
    EditorPaneMultiplicity multiplicity = EditorPaneMultiplicity::SinglePerWorkspace;
    bool canClose = true;
    bool canFloat = false;
    std::vector<EditorPanePresetPlacement> presetPlacements;
    EditorPaneReturnAnchorPolicy returnAnchorPolicy =
        EditorPaneReturnAnchorPolicy::PreviousDockOrPreset;
};

namespace scene_preset_nodes {

inline constexpr dgui::DguiDockSemanticNodeId Documents{150};
inline constexpr dgui::DguiDockSemanticNodeId Utilities{120};
inline constexpr dgui::DguiDockSemanticNodeId Panels{160};
inline constexpr dgui::DguiDockSemanticNodeId Hierarchy{170};
inline constexpr dgui::DguiDockSemanticNodeId Inspector{180};

} // namespace scene_preset_nodes

namespace materials_preset_nodes {

inline constexpr dgui::DguiDockSemanticNodeId Utilities{220};
inline constexpr dgui::DguiDockSemanticNodeId Documents{250};
inline constexpr dgui::DguiDockSemanticNodeId Panels{260};
inline constexpr dgui::DguiDockSemanticNodeId Parameters{270};
inline constexpr dgui::DguiDockSemanticNodeId Inspector{280};

} // namespace materials_preset_nodes

namespace animation_preset_nodes {

inline constexpr dgui::DguiDockSemanticNodeId Utilities{320};
inline constexpr dgui::DguiDockSemanticNodeId Documents{330};
inline constexpr dgui::DguiDockSemanticNodeId RigPreview{340};
inline constexpr dgui::DguiDockSemanticNodeId TimelineDocuments{350};
inline constexpr dgui::DguiDockSemanticNodeId Panels{360};
inline constexpr dgui::DguiDockSemanticNodeId Tracks{370};
inline constexpr dgui::DguiDockSemanticNodeId Inspector{380};

} // namespace animation_preset_nodes

namespace profiler_preset_nodes {

inline constexpr dgui::DguiDockSemanticNodeId Utilities{420};
inline constexpr dgui::DguiDockSemanticNodeId Documents{430};
inline constexpr dgui::DguiDockSemanticNodeId FrameGraph{440};
inline constexpr dgui::DguiDockSemanticNodeId ThreadTimeline{450};
inline constexpr dgui::DguiDockSemanticNodeId Panels{460};
inline constexpr dgui::DguiDockSemanticNodeId Hotspots{470};
inline constexpr dgui::DguiDockSemanticNodeId Inspector{480};

} // namespace profiler_preset_nodes

class EditorPaneCatalog final {
  public:
    [[nodiscard]] static auto Create(std::vector<EditorPaneDefinition> definitions)
        -> Result<EditorPaneCatalog>;
    [[nodiscard]] static auto CreateBuiltIn() -> Result<EditorPaneCatalog>;

    [[nodiscard]] auto Definition(EditorPaneKind kind) const
        -> Result<std::reference_wrapper<const EditorPaneDefinition>>;
    [[nodiscard]] auto Placement(EditorPaneKind kind, EditorWorkspaceKind workspace) const
        -> Result<EditorPanePresetPlacement>;
    [[nodiscard]] auto SupportsWorkspace(EditorPaneKind kind, EditorWorkspaceKind workspace) const
        -> Result<bool>;
    [[nodiscard]] auto Definitions() const noexcept -> const std::vector<EditorPaneDefinition>& {
        return definitions_;
    }

  private:
    explicit EditorPaneCatalog(std::vector<EditorPaneDefinition> definitions)
        : definitions_(std::move(definitions)) {}

    std::vector<EditorPaneDefinition> definitions_;
};

} // namespace duct::editor
