#include "editor_pane_catalog.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <initializer_list>
#include <ranges>
#include <string>
#include <unordered_set>
#include <utility>

namespace duct::editor {

namespace {

template <typename T> [[nodiscard]] auto InvalidData(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] constexpr auto IsValid(EditorWorkspaceKind kind) noexcept -> bool {
    return kind >= EditorWorkspaceKind::Scene && kind <= EditorWorkspaceKind::Profiler;
}

[[nodiscard]] constexpr auto IsValid(EditorPaneKind kind) noexcept -> bool {
    return kind >= EditorPaneKind::SceneViewport && kind <= EditorPaneKind::FrameInspector;
}

[[nodiscard]] auto Placement(EditorWorkspaceKind workspace, dgui::DguiDockSemanticNodeId node,
                             std::size_t tabIndex = 0) -> EditorPanePresetPlacement {
    return {.workspace = workspace, .semanticNode = node, .tabIndex = tabIndex};
}

[[nodiscard]] auto
Definition(EditorPaneKind kind, EditorDockRegion region, std::string stableName, std::string title,
           ui_theme::EditorIconRole icon,
           std::initializer_list<EditorPanePresetPlacement> placements,
           EditorPaneMultiplicity multiplicity = EditorPaneMultiplicity::SinglePerWorkspace,
           bool canClose = true) -> EditorPaneDefinition {
    return {
        .kind = kind,
        .stableName = std::move(stableName),
        .title = std::move(title),
        .icon = icon,
        .region = region,
        .multiplicity = multiplicity,
        .canClose = canClose,
        .canFloat = false,
        .presetPlacements = {placements.begin(), placements.end()},
        .returnAnchorPolicy = EditorPaneReturnAnchorPolicy::PreviousDockOrPreset,
    };
}

[[nodiscard]] auto BuiltInDefinitions() -> std::vector<EditorPaneDefinition> {
    using enum EditorDockRegion;
    using enum EditorPaneKind;
    using enum EditorWorkspaceKind;
    using ui_theme::EditorIconRole;
    return {
        Definition(SceneViewport, Documents, "scene.viewport", "Scene Viewport",
                   EditorIconRole::EditorScene, {Placement(Scene, scene_preset_nodes::Documents)},
                   EditorPaneMultiplicity::MultiplePerWorkspace, false),
        Definition(Hierarchy, Panels, "scene.hierarchy", "Hierarchy",
                   EditorIconRole::EditorCollection,
                   {Placement(Scene, scene_preset_nodes::Hierarchy)}),
        Definition(Inspector, Panels, "scene.inspector", "Inspector", EditorIconRole::EditorPanel,
                   {Placement(Scene, scene_preset_nodes::Inspector)}),
        Definition(AssetBrowser, Utilities, "scene.asset_browser", "Asset Browser",
                   EditorIconRole::EditorAssetBrowser,
                   {Placement(Scene, scene_preset_nodes::Utilities, 0)}),
        Definition(Console, Utilities, "scene.console", "Console", EditorIconRole::EditorConsole,
                   {Placement(Scene, scene_preset_nodes::Utilities, 1)}),
        Definition(OutputLog, Utilities, "scene.output_log", "Output Log",
                   EditorIconRole::EditorOutput,
                   {Placement(Scene, scene_preset_nodes::Utilities, 2)}),
        Definition(MaterialGraph, Documents, "materials.graph", "Material Graph",
                   EditorIconRole::EditorMaterials,
                   {Placement(Materials, materials_preset_nodes::Documents, 0)}),
        Definition(MaterialPreview, Documents, "materials.preview", "Material Preview",
                   EditorIconRole::EditorView,
                   {Placement(Materials, materials_preset_nodes::Documents, 1)}),
        Definition(MaterialParameters, Panels, "materials.parameters", "Material Parameters",
                   EditorIconRole::EditorMaterialTool,
                   {Placement(Materials, materials_preset_nodes::Parameters)}),
        Definition(MaterialNodeInspector, Panels, "materials.node_inspector", "Node Inspector",
                   EditorIconRole::EditorPanel,
                   {Placement(Materials, materials_preset_nodes::Inspector)}),
        Definition(MaterialAssetPicker, Utilities, "materials.asset_picker", "Material Assets",
                   EditorIconRole::EditorAssetBrowser,
                   {Placement(Materials, materials_preset_nodes::Utilities)}),
        Definition(RigPreview, Documents, "animation.rig_preview", "Rig Preview",
                   EditorIconRole::EditorAnimation,
                   {Placement(Animation, animation_preset_nodes::RigPreview)}),
        Definition(TrackList, Panels, "animation.track_list", "Track List",
                   EditorIconRole::EditorPanel,
                   {Placement(Animation, animation_preset_nodes::Tracks)}),
        Definition(Timeline, Documents, "animation.timeline", "Timeline",
                   EditorIconRole::EditorAnimation,
                   {Placement(Animation, animation_preset_nodes::TimelineDocuments, 0)}),
        Definition(CurveEditor, Documents, "animation.curve_editor", "Curve Editor",
                   EditorIconRole::EditorAnimation,
                   {Placement(Animation, animation_preset_nodes::TimelineDocuments, 1)}),
        Definition(KeyInspector, Panels, "animation.key_inspector", "Key Inspector",
                   EditorIconRole::EditorPanel,
                   {Placement(Animation, animation_preset_nodes::Inspector)}),
        Definition(FrameGraph, Documents, "profiler.frame_graph", "Frame Graph",
                   EditorIconRole::EditorProfiler,
                   {Placement(Profiler, profiler_preset_nodes::FrameGraph)}),
        Definition(ThreadTimeline, Documents, "profiler.thread_timeline", "Thread Timeline",
                   EditorIconRole::EditorProfiler,
                   {Placement(Profiler, profiler_preset_nodes::ThreadTimeline)}),
        Definition(Hotspots, Panels, "profiler.hotspots", "Hotspots",
                   EditorIconRole::EditorProfiler,
                   {Placement(Profiler, profiler_preset_nodes::Hotspots)}),
        Definition(FrameInspector, Panels, "profiler.frame_inspector", "Frame Inspector",
                   EditorIconRole::EditorPanel,
                   {Placement(Profiler, profiler_preset_nodes::Inspector)}),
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
        if (!IsValid(definition.kind) || !IsValidEditorDockRegion(definition.region) ||
            definition.stableName.empty() || definition.title.empty() ||
            !kinds.insert(definition.kind).second ||
            !stableNames.insert(definition.stableName).second ||
            definition.presetPlacements.empty()) {
            return InvalidData<EditorPaneCatalog>(
                "Editor pane definitions require unique identity and valid region policies");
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
