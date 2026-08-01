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
};

constexpr std::array kScenarios{
    ScenarioEntry{EditorUiPreviewScenario::SceneDefault, "scene-default",
                  EditorUiPreviewWorkspacePage::Scene},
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
    return Result<void>::Ok();
}

} // namespace duct::editor
