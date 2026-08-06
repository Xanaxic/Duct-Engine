#include "editor_pane_catalog.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>
#include <unordered_set>
#include <utility>

namespace duct::editor {

namespace {

constexpr dgui::DguiDockSemanticNodeId kMaterialsGraphNode{210};
constexpr dgui::DguiDockSemanticNodeId kMaterialsPreviewNode{220};
constexpr dgui::DguiDockSemanticNodeId kMaterialsParametersNode{230};
constexpr dgui::DguiDockSemanticNodeId kMaterialsInspectorNode{240};
constexpr dgui::DguiDockSemanticNodeId kMaterialsAssetsNode{250};
constexpr dgui::DguiDockSemanticNodeId kAnimationPreviewNode{310};
constexpr dgui::DguiDockSemanticNodeId kAnimationTrackNode{320};
constexpr dgui::DguiDockSemanticNodeId kAnimationTimelineNode{330};
constexpr dgui::DguiDockSemanticNodeId kAnimationCurveNode{340};
constexpr dgui::DguiDockSemanticNodeId kAnimationInspectorNode{350};
constexpr dgui::DguiDockSemanticNodeId kProfilerFrameNode{410};
constexpr dgui::DguiDockSemanticNodeId kProfilerThreadNode{420};
constexpr dgui::DguiDockSemanticNodeId kProfilerHotspotsNode{430};
constexpr dgui::DguiDockSemanticNodeId kProfilerInspectorNode{440};

template <typename T> [[nodiscard]] auto InvalidData(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] constexpr auto IsValid(EditorWorkspaceKind kind) noexcept -> bool {
    return kind >= EditorWorkspaceKind::Scene && kind <= EditorWorkspaceKind::Profiler;
}

[[nodiscard]] constexpr auto IsValid(EditorPaneKind kind) noexcept -> bool {
    return kind >= EditorPaneKind::Toolbox && kind <= EditorPaneKind::FrameInspector;
}

[[nodiscard]] auto IsValid(EditorPaneExtent extent) noexcept -> bool {
    return std::isfinite(extent.width) && std::isfinite(extent.height) && extent.width > 0.0F &&
           extent.height > 0.0F;
}

[[nodiscard]] auto Placement(EditorWorkspaceKind workspace, dgui::DguiDockSemanticNodeId node,
                             std::size_t tabIndex = 0) -> EditorPanePresetPlacement {
    return {.workspace = workspace, .semanticNode = node, .tabIndex = tabIndex};
}

[[nodiscard]] auto
Definition(EditorPaneKind kind, std::string stableName, std::string title,
           ui_theme::EditorIconRole icon, EditorPaneExtent minimum, EditorPaneExtent preferred,
           std::initializer_list<EditorPanePresetPlacement> placements,
           EditorPaneMultiplicity multiplicity = EditorPaneMultiplicity::SinglePerWorkspace)
    -> EditorPaneDefinition {
    return {
        .kind = kind,
        .stableName = std::move(stableName),
        .title = std::move(title),
        .icon = icon,
        .multiplicity = multiplicity,
        .canClose = true,
        .canDock = true,
        .canFloat = true,
        .minimumExtent = minimum,
        .preferredExtent = preferred,
        .presetPlacements = {placements.begin(), placements.end()},
        .returnAnchorPolicy = EditorPaneReturnAnchorPolicy::PreviousDockOrPreset,
    };
}

[[nodiscard]] auto BuiltInDefinitions() -> std::vector<EditorPaneDefinition> {
    using enum EditorPaneKind;
    using enum EditorWorkspaceKind;
    using ui_theme::EditorIconRole;
    return {
        Definition(Toolbox, "scene.toolbox", "Toolbox", EditorIconRole::EditorSelect,
                   {33.0F, 240.0F}, {263.0F, 720.0F},
                   {Placement(Scene, scene_preset_nodes::Toolbox)}),
        Definition(SceneViewport, "scene.viewport", "Scene Viewport", EditorIconRole::EditorScene,
                   {480.0F, 270.0F}, {1280.0F, 720.0F},
                   {Placement(Scene, scene_preset_nodes::Documents)},
                   EditorPaneMultiplicity::MultiplePerWorkspace),
        Definition(Hierarchy, "scene.hierarchy", "Hierarchy", EditorIconRole::EditorCollection,
                   {260.0F, 180.0F}, {334.0F, 360.0F},
                   {Placement(Scene, scene_preset_nodes::Hierarchy)}),
        Definition(Inspector, "scene.inspector", "Inspector", EditorIconRole::EditorPanel,
                   {280.0F, 240.0F}, {334.0F, 720.0F},
                   {Placement(Scene, scene_preset_nodes::Inspector)}),
        Definition(AssetBrowser, "scene.asset_browser", "Asset Browser",
                   EditorIconRole::EditorAssetBrowser, {420.0F, 160.0F}, {900.0F, 300.0F},
                   {Placement(Scene, scene_preset_nodes::Bottom, 0)}),
        Definition(Console, "scene.console", "Console", EditorIconRole::EditorConsole,
                   {320.0F, 160.0F}, {900.0F, 300.0F},
                   {Placement(Scene, scene_preset_nodes::Bottom, 1)}),
        Definition(OutputLog, "scene.output_log", "Output Log", EditorIconRole::EditorOutput,
                   {320.0F, 160.0F}, {900.0F, 300.0F},
                   {Placement(Scene, scene_preset_nodes::Bottom, 2)}),
        Definition(MaterialGraph, "materials.graph", "Material Graph",
                   EditorIconRole::EditorMaterials, {480.0F, 300.0F}, {960.0F, 720.0F},
                   {Placement(Materials, kMaterialsGraphNode)}),
        Definition(MaterialPreview, "materials.preview", "Material Preview",
                   EditorIconRole::EditorView, {280.0F, 240.0F}, {420.0F, 420.0F},
                   {Placement(Materials, kMaterialsPreviewNode)}),
        Definition(MaterialParameters, "materials.parameters", "Material Parameters",
                   EditorIconRole::EditorMaterialTool, {280.0F, 240.0F}, {360.0F, 540.0F},
                   {Placement(Materials, kMaterialsParametersNode)}),
        Definition(MaterialNodeInspector, "materials.node_inspector", "Node Inspector",
                   EditorIconRole::EditorPanel, {280.0F, 240.0F}, {360.0F, 540.0F},
                   {Placement(Materials, kMaterialsInspectorNode)}),
        Definition(MaterialAssetPicker, "materials.asset_picker", "Material Assets",
                   EditorIconRole::EditorAssetBrowser, {320.0F, 160.0F}, {640.0F, 280.0F},
                   {Placement(Materials, kMaterialsAssetsNode)}),
        Definition(RigPreview, "animation.rig_preview", "Rig Preview",
                   EditorIconRole::EditorAnimation, {420.0F, 280.0F}, {900.0F, 640.0F},
                   {Placement(Animation, kAnimationPreviewNode)}),
        Definition(TrackList, "animation.track_list", "Track List", EditorIconRole::EditorPanel,
                   {240.0F, 220.0F}, {320.0F, 520.0F}, {Placement(Animation, kAnimationTrackNode)}),
        Definition(Timeline, "animation.timeline", "Timeline", EditorIconRole::EditorAnimation,
                   {420.0F, 180.0F}, {900.0F, 320.0F},
                   {Placement(Animation, kAnimationTimelineNode)}),
        Definition(CurveEditor, "animation.curve_editor", "Curve Editor",
                   EditorIconRole::EditorAnimation, {420.0F, 220.0F}, {900.0F, 420.0F},
                   {Placement(Animation, kAnimationCurveNode)}),
        Definition(KeyInspector, "animation.key_inspector", "Key Inspector",
                   EditorIconRole::EditorPanel, {260.0F, 240.0F}, {334.0F, 520.0F},
                   {Placement(Animation, kAnimationInspectorNode)}),
        Definition(FrameGraph, "profiler.frame_graph", "Frame Graph",
                   EditorIconRole::EditorProfiler, {420.0F, 220.0F}, {900.0F, 420.0F},
                   {Placement(Profiler, kProfilerFrameNode)}),
        Definition(ThreadTimeline, "profiler.thread_timeline", "Thread Timeline",
                   EditorIconRole::EditorProfiler, {420.0F, 220.0F}, {900.0F, 420.0F},
                   {Placement(Profiler, kProfilerThreadNode)}),
        Definition(Hotspots, "profiler.hotspots", "Hotspots", EditorIconRole::EditorProfiler,
                   {320.0F, 220.0F}, {520.0F, 520.0F},
                   {Placement(Profiler, kProfilerHotspotsNode)}),
        Definition(FrameInspector, "profiler.frame_inspector", "Frame Inspector",
                   EditorIconRole::EditorPanel, {280.0F, 240.0F}, {360.0F, 520.0F},
                   {Placement(Profiler, kProfilerInspectorNode)}),
    };
}

} // namespace

auto EditorPaneCatalog::Create(std::vector<EditorPaneDefinition> definitions)
    -> Result<EditorPaneCatalog> {
    if (definitions.empty()) {
        return InvalidData<EditorPaneCatalog>("Editor pane catalog cannot be empty");
    }
    std::unordered_set<EditorPaneKind> kinds;
    std::unordered_set<std::string> stableNames;
    for (const auto& definition : definitions) {
        if (!IsValid(definition.kind) || definition.stableName.empty() ||
            definition.title.empty() || !kinds.insert(definition.kind).second ||
            !stableNames.insert(definition.stableName).second ||
            !IsValid(definition.minimumExtent) || !IsValid(definition.preferredExtent) ||
            definition.minimumExtent.width > definition.preferredExtent.width ||
            definition.minimumExtent.height > definition.preferredExtent.height ||
            definition.presetPlacements.empty() || (!definition.canDock && definition.canFloat)) {
            return InvalidData<EditorPaneCatalog>(
                "Editor pane definitions require unique identity and valid policies");
        }
        std::unordered_set<EditorWorkspaceKind> workspaces;
        for (const auto& placement : definition.presetPlacements) {
            if (!IsValid(placement.workspace) || !placement.semanticNode.IsValid() ||
                !workspaces.insert(placement.workspace).second) {
                return InvalidData<EditorPaneCatalog>(
                    "Editor pane preset placements require unique valid workspaces and nodes");
            }
        }
    }
    return Result<EditorPaneCatalog>::Ok(EditorPaneCatalog(std::move(definitions)));
}

auto EditorPaneCatalog::CreateBuiltIn() -> Result<EditorPaneCatalog> {
    return Create(BuiltInDefinitions());
}

auto EditorPaneCatalog::Definition(EditorPaneKind kind) const
    -> Result<std::reference_wrapper<const EditorPaneDefinition>> {
    const auto found =
        std::ranges::find_if(definitions_, [kind](const auto& item) { return item.kind == kind; });
    if (found == definitions_.end()) {
        return InvalidData<std::reference_wrapper<const EditorPaneDefinition>>(
            "Editor pane kind is not registered");
    }
    return Result<std::reference_wrapper<const EditorPaneDefinition>>::Ok(std::cref(*found));
}

auto EditorPaneCatalog::Placement(EditorPaneKind kind, EditorWorkspaceKind workspace) const
    -> Result<EditorPanePresetPlacement> {
    auto definition = Definition(kind);
    if (definition.IsErr()) {
        return Result<EditorPanePresetPlacement>::Err(std::move(definition).TakeError());
    }
    const auto& placements = definition.Unwrap().get().presetPlacements;
    const auto found = std::ranges::find_if(
        placements, [workspace](const auto& item) { return item.workspace == workspace; });
    if (found == placements.end()) {
        return InvalidData<EditorPanePresetPlacement>(
            "Editor pane is not compatible with the requested workspace");
    }
    return Result<EditorPanePresetPlacement>::Ok(*found);
}

auto EditorPaneCatalog::SupportsWorkspace(EditorPaneKind kind, EditorWorkspaceKind workspace) const
    -> Result<bool> {
    auto definition = Definition(kind);
    if (definition.IsErr()) {
        return Result<bool>::Err(std::move(definition).TakeError());
    }
    const auto& placements = definition.Unwrap().get().presetPlacements;
    return Result<bool>::Ok(std::ranges::any_of(
        placements, [workspace](const auto& item) { return item.workspace == workspace; }));
}

} // namespace duct::editor
