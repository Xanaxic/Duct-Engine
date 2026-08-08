#include "editor_ui_preview_scenarios.h"

#include "editor_ui_preview_session.h"
#include "engine/core/error/error_code.h"

#include <array>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

enum class HierarchyScenarioState : std::uint8_t {
    Default,
    Layers,
    Sets,
    ArchitectureCollapsed,
    SelectedHiddenLocked,
};

struct ScenarioEntry {
    EditorUiPreviewScenario scenario;
    std::string_view id;
    EditorUiPreviewWorkspacePage page;
    EditorSceneTool selectedSceneTool = EditorSceneTool::Select;
    bool contextDeckOpen = true;
    bool collapsePrimaryToolSection = false;
    HierarchyScenarioState hierarchy = HierarchyScenarioState::Default;
    std::size_t trayTab = 0;
    bool viewportQuad = false;
    EditorUiPreviewTransportState transport = EditorUiPreviewTransportState::Stopped;
    bool materialLivePreview = true;
    bool profilerCapturing = false;
    EditorUiPreviewAssetViewMode assetViewMode = EditorUiPreviewAssetViewMode::Grid;
};

constexpr std::array kScenarios{
    ScenarioEntry{EditorUiPreviewScenario::SceneDefault, "scene-default",
                  EditorUiPreviewWorkspacePage::Scene},
    ScenarioEntry{EditorUiPreviewScenario::SceneMove, "scene-move",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Move},
    ScenarioEntry{EditorUiPreviewScenario::SceneRotate, "scene-rotate",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Rotate},
    ScenarioEntry{EditorUiPreviewScenario::SceneScale, "scene-scale",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Scale},
    ScenarioEntry{EditorUiPreviewScenario::SceneTransform, "scene-transform",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Transform},
    ScenarioEntry{EditorUiPreviewScenario::ScenePivot, "scene-pivot",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Pivot},
    ScenarioEntry{EditorUiPreviewScenario::SceneCreate, "scene-create",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Create},
    ScenarioEntry{EditorUiPreviewScenario::SceneDeckClosed, "scene-deck-closed",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Select, false},
    ScenarioEntry{EditorUiPreviewScenario::SceneSelectOptionsCollapsed,
                  "scene-select-options-collapsed", EditorUiPreviewWorkspacePage::Scene,
                  EditorSceneTool::Select, true, true},
    ScenarioEntry{EditorUiPreviewScenario::SceneHierarchyLayers, "scene-hierarchy-layers",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::Layers},
    ScenarioEntry{EditorUiPreviewScenario::SceneHierarchySets, "scene-hierarchy-sets",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::Sets},
    ScenarioEntry{EditorUiPreviewScenario::SceneHierarchyCollapsed, "scene-hierarchy-collapsed",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::ArchitectureCollapsed},
    ScenarioEntry{EditorUiPreviewScenario::SceneHierarchyVisibilityLock,
                  "scene-hierarchy-visibility-lock", EditorUiPreviewWorkspacePage::Scene,
                  EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::SelectedHiddenLocked},
    ScenarioEntry{EditorUiPreviewScenario::SceneViewportQuad, "scene-viewport-quad",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::Default, 0, true},
    ScenarioEntry{EditorUiPreviewScenario::SceneTransportPlaying, "scene-transport-playing",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::Default, 0, false,
                  EditorUiPreviewTransportState::Playing},
    ScenarioEntry{EditorUiPreviewScenario::SceneTransportPaused, "scene-transport-paused",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::Default, 0, false, EditorUiPreviewTransportState::Paused},
    ScenarioEntry{EditorUiPreviewScenario::ConsoleDefault, "console-default",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::Default, 1},
    ScenarioEntry{EditorUiPreviewScenario::OutputDefault, "output-default",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::Default, 2},
    ScenarioEntry{EditorUiPreviewScenario::MaterialsDefault, "materials-default",
                  EditorUiPreviewWorkspacePage::Materials},
    ScenarioEntry{EditorUiPreviewScenario::MaterialsPreviewPaused, "materials-preview-paused",
                  EditorUiPreviewWorkspacePage::Materials, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::Default, 0, false, EditorUiPreviewTransportState::Stopped,
                  false},
    ScenarioEntry{EditorUiPreviewScenario::AnimationDefault, "animation-default",
                  EditorUiPreviewWorkspacePage::Animation},
    ScenarioEntry{EditorUiPreviewScenario::AnimationTransportPlaying, "animation-transport-playing",
                  EditorUiPreviewWorkspacePage::Animation, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::Default, 0, false,
                  EditorUiPreviewTransportState::Playing},
    ScenarioEntry{EditorUiPreviewScenario::AnimationTransportPaused, "animation-transport-paused",
                  EditorUiPreviewWorkspacePage::Animation, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::Default, 0, false, EditorUiPreviewTransportState::Paused},
    ScenarioEntry{EditorUiPreviewScenario::ProfilerDefault, "profiler-default",
                  EditorUiPreviewWorkspacePage::Profiler},
    ScenarioEntry{EditorUiPreviewScenario::ProfilerCapturing, "profiler-capturing",
                  EditorUiPreviewWorkspacePage::Profiler, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::Default, 0, false, EditorUiPreviewTransportState::Stopped,
                  true, true},
    ScenarioEntry{EditorUiPreviewScenario::AssetBrowserList, "asset-browser-list",
                  EditorUiPreviewWorkspacePage::Scene, EditorSceneTool::Select, true, false,
                  HierarchyScenarioState::Default, 0, false, EditorUiPreviewTransportState::Stopped,
                  true, false, EditorUiPreviewAssetViewMode::List},
};

[[nodiscard]] auto FindScenario(EditorUiPreviewScenario scenario) noexcept -> const ScenarioEntry* {
    for (const ScenarioEntry& entry : kScenarios) {
        if (entry.scenario == scenario) {
            return &entry;
        }
    }
    return nullptr;
}

} // namespace

auto ParseEditorUiPreviewScenario(std::string_view id) -> Result<EditorUiPreviewScenario> {
    for (const ScenarioEntry& entry : kScenarios) {
        if (entry.id == id) {
            return Result<EditorUiPreviewScenario>::Ok(entry.scenario);
        }
    }
    return Result<EditorUiPreviewScenario>::Err(
        ErrorCode::InvalidData, "Unknown Editor UI preview scenario: " + std::string(id),
        ErrorSubsystem::Editor);
}

auto EditorUiPreviewScenarioId(EditorUiPreviewScenario scenario) noexcept -> std::string_view {
    const ScenarioEntry* entry = FindScenario(scenario);
    return entry == nullptr ? std::string_view{} : entry->id;
}

auto InitializeEditorUiPreviewScenario(EditorUiPreviewScenario scenario,
                                       EditorUiPreviewSession& session) -> Result<void> {
    const ScenarioEntry* entry = FindScenario(scenario);
    if (entry == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor UI preview scenario is outside the supported domain",
                                 ErrorSubsystem::Editor);
    }
    session = EditorUiPreviewSession{};
    session.surface.activeWorkspacePage = entry->page;
    session.workspace.selectedTool = entry->selectedSceneTool;
    session.workspace.contextDeckOpen = entry->contextDeckOpen;
    session.workspace.trayTab = entry->trayTab;
    session.workspace.viewportQuad = entry->viewportQuad;
    session.workspace.transport = entry->transport;
    session.workspace.materialLivePreview = entry->materialLivePreview;
    session.workspace.profilerCapturing = entry->profilerCapturing;
    session.workspace.assetBrowser.viewMode = entry->assetViewMode;
    if (entry->collapsePrimaryToolSection) {
        session.workspace.toolSections[EditorSceneToolIndex(entry->selectedSceneTool)][0] = false;
    }
    switch (entry->hierarchy) {
    case HierarchyScenarioState::Default:
        break;
    case HierarchyScenarioState::Layers:
        session.workspace.sceneTab = 1;
        break;
    case HierarchyScenarioState::Sets:
        session.workspace.sceneTab = 2;
        break;
    case HierarchyScenarioState::ArchitectureCollapsed:
        session.workspace.sceneTreeExpanded[1] = false;
        break;
    case HierarchyScenarioState::SelectedHiddenLocked:
        session.workspace.sceneTreeVisible[0][6] = false;
        session.workspace.sceneTreeLocked[0][6] = true;
        break;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
