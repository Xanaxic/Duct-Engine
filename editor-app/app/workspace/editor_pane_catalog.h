#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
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
    Toolbox,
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

struct EditorPaneExtent {
    float width = 0.0F;
    float height = 0.0F;

    friend constexpr auto operator==(const EditorPaneExtent&, const EditorPaneExtent&) noexcept
        -> bool = default;
};

struct EditorPaneMaximumExtent {
    std::optional<float> width;
    std::optional<float> height;

    friend constexpr auto operator==(const EditorPaneMaximumExtent&,
                                     const EditorPaneMaximumExtent&) noexcept -> bool = default;
};

inline constexpr EditorPaneExtent kDefaultEditorPaneMinimumExtent{240.0F, 160.0F};

struct EditorPanePresetPlacement {
    EditorWorkspaceKind workspace = EditorWorkspaceKind::Scene;
    dgui::DguiDockSemanticNodeId semanticNode;
    std::size_t tabIndex = 0;
};

struct EditorPaneDefinition {
    EditorPaneKind kind = EditorPaneKind::Toolbox;
    std::string stableName;
    std::string title;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorPanel;
    EditorPaneMultiplicity multiplicity = EditorPaneMultiplicity::SinglePerWorkspace;
    bool canClose = true;
    bool canDock = true;
    bool canFloat = true;
    EditorPaneExtent minimumExtent = kDefaultEditorPaneMinimumExtent;
    EditorPaneExtent preferredExtent;
    EditorPaneMaximumExtent maximumExtent;
    std::vector<EditorPanePresetPlacement> presetPlacements;
    EditorPaneReturnAnchorPolicy returnAnchorPolicy =
        EditorPaneReturnAnchorPolicy::PreviousDockOrPreset;
};

namespace scene_preset_nodes {

inline constexpr dgui::DguiDockSemanticNodeId Root{100};
inline constexpr dgui::DguiDockSemanticNodeId WorkArea{110};
inline constexpr dgui::DguiDockSemanticNodeId Bottom{120};
inline constexpr dgui::DguiDockSemanticNodeId Toolbox{130};
inline constexpr dgui::DguiDockSemanticNodeId Main{140};
inline constexpr dgui::DguiDockSemanticNodeId Documents{150};
inline constexpr dgui::DguiDockSemanticNodeId RightStack{160};
inline constexpr dgui::DguiDockSemanticNodeId Hierarchy{170};
inline constexpr dgui::DguiDockSemanticNodeId Inspector{180};

} // namespace scene_preset_nodes

namespace materials_preset_nodes {

inline constexpr dgui::DguiDockSemanticNodeId Root{200};
inline constexpr dgui::DguiDockSemanticNodeId Main{210};
inline constexpr dgui::DguiDockSemanticNodeId Bottom{220};
inline constexpr dgui::DguiDockSemanticNodeId Toolbox{230};
inline constexpr dgui::DguiDockSemanticNodeId CenterRight{240};
inline constexpr dgui::DguiDockSemanticNodeId Documents{250};
inline constexpr dgui::DguiDockSemanticNodeId RightStack{260};
inline constexpr dgui::DguiDockSemanticNodeId Parameters{270};
inline constexpr dgui::DguiDockSemanticNodeId Inspector{280};

} // namespace materials_preset_nodes

namespace animation_preset_nodes {

inline constexpr dgui::DguiDockSemanticNodeId Root{300};
inline constexpr dgui::DguiDockSemanticNodeId Toolbox{310};
inline constexpr dgui::DguiDockSemanticNodeId CenterRight{320};
inline constexpr dgui::DguiDockSemanticNodeId CentralStack{330};
inline constexpr dgui::DguiDockSemanticNodeId RigPreview{340};
inline constexpr dgui::DguiDockSemanticNodeId TimelineDocuments{350};
inline constexpr dgui::DguiDockSemanticNodeId RightStack{360};
inline constexpr dgui::DguiDockSemanticNodeId Tracks{370};
inline constexpr dgui::DguiDockSemanticNodeId Inspector{380};

} // namespace animation_preset_nodes

namespace profiler_preset_nodes {

inline constexpr dgui::DguiDockSemanticNodeId Root{400};
inline constexpr dgui::DguiDockSemanticNodeId Toolbox{410};
inline constexpr dgui::DguiDockSemanticNodeId CenterRight{420};
inline constexpr dgui::DguiDockSemanticNodeId CentralStack{430};
inline constexpr dgui::DguiDockSemanticNodeId FrameGraph{440};
inline constexpr dgui::DguiDockSemanticNodeId ThreadTimeline{450};
inline constexpr dgui::DguiDockSemanticNodeId RightStack{460};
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
