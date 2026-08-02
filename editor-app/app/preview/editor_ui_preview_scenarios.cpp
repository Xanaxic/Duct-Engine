#include "editor_ui_preview_scenarios.h"

#include "editor_ui_preview_session.h"
#include "engine/core/error/error_code.h"

#include <array>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

struct ScenarioEntry {
    EditorUiPreviewScenario scenario;
    std::string_view id;
    EditorUiPreviewWorkspacePage page;
    std::size_t selectedSceneTool = 0;
    bool contextDeckOpen = true;
    bool collapsePrimaryToolSection = false;
};

constexpr std::array kScenarios{
    ScenarioEntry{EditorUiPreviewScenario::SceneDefault, "scene-default",
                  EditorUiPreviewWorkspacePage::Scene},
    ScenarioEntry{EditorUiPreviewScenario::SceneMove, "scene-move",
                  EditorUiPreviewWorkspacePage::Scene, 1},
    ScenarioEntry{EditorUiPreviewScenario::SceneRotate, "scene-rotate",
                  EditorUiPreviewWorkspacePage::Scene, 2},
    ScenarioEntry{EditorUiPreviewScenario::SceneScale, "scene-scale",
                  EditorUiPreviewWorkspacePage::Scene, 3},
    ScenarioEntry{EditorUiPreviewScenario::SceneTransform, "scene-transform",
                  EditorUiPreviewWorkspacePage::Scene, 4},
    ScenarioEntry{EditorUiPreviewScenario::ScenePivot, "scene-pivot",
                  EditorUiPreviewWorkspacePage::Scene, 5},
    ScenarioEntry{EditorUiPreviewScenario::SceneCreate, "scene-create",
                  EditorUiPreviewWorkspacePage::Scene, 6},
    ScenarioEntry{EditorUiPreviewScenario::SceneDeckClosed, "scene-deck-closed",
                  EditorUiPreviewWorkspacePage::Scene, 0, false},
    ScenarioEntry{EditorUiPreviewScenario::SceneSelectOptionsCollapsed,
                  "scene-select-options-collapsed", EditorUiPreviewWorkspacePage::Scene, 0, true,
                  true},
    ScenarioEntry{EditorUiPreviewScenario::MaterialsDefault, "materials-default",
                  EditorUiPreviewWorkspacePage::Materials},
    ScenarioEntry{EditorUiPreviewScenario::AnimationDefault, "animation-default",
                  EditorUiPreviewWorkspacePage::Animation},
    ScenarioEntry{EditorUiPreviewScenario::ProfilerDefault, "profiler-default",
                  EditorUiPreviewWorkspacePage::Profiler},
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
    if (entry->collapsePrimaryToolSection) {
        session.workspace.toolSections[entry->selectedSceneTool][0] = false;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
