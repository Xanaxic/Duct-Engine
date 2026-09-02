#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"

#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

namespace duct::editor {

namespace {

[[nodiscard]] auto ProductToolId(EditorSceneTool tool) -> Result<EditorToolId> {
    switch (tool) {
    case EditorSceneTool::Select:
        return Result<EditorToolId>::Ok(EditorToolId::Select);
    case EditorSceneTool::Move:
        return Result<EditorToolId>::Ok(EditorToolId::Move);
    case EditorSceneTool::Rotate:
        return Result<EditorToolId>::Ok(EditorToolId::Rotate);
    case EditorSceneTool::Scale:
        return Result<EditorToolId>::Ok(EditorToolId::Scale);
    case EditorSceneTool::Create:
    case EditorSceneTool::Transform:
    case EditorSceneTool::Pivot:
        break;
    }
    return Result<EditorToolId>::Err(ErrorCode::InvalidData,
                                     "Scene Toolbox tool has no product backend",
                                     ErrorSubsystem::Editor);
}

} // namespace

auto DispatchEditorToolboxIntents(EditorSceneControlsUiState& state,
                                  std::span<const EditorToolboxIntent> intents,
                                  EditorSceneEditCoordinator& sceneEdit) -> Result<void> {
    for (const EditorToolboxIntent& intent : intents) {
        if (const auto* selected = std::get_if<EditorSelectToolboxToolIntent>(&intent)) {
            DUCT_TRY_ASSIGN(const auto toolId, ProductToolId(selected->tool));
            (void)toolId;
        } else {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Tool Station layout controls are unavailable in the current product contract",
                ErrorSubsystem::Editor);
        }
    }

    EditorSceneControlsUiState next = state;
    for (const EditorToolboxIntent& intent : intents) {
        if (const auto* selected = std::get_if<EditorSelectToolboxToolIntent>(&intent)) {
            DUCT_TRY_ASSIGN(const auto toolId, ProductToolId(selected->tool));
            DUCT_TRY(sceneEdit.RequestTool(toolId));
            continue;
        }
    }
    state = next;
    return Result<void>::Ok();
}

auto DispatchEditorSceneContextToolbarIntents(std::span<const EditorContextToolbarIntent> intents)
    -> Result<void> {
    if (!intents.empty()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Scene Context Bar controls are disabled until a product backend owns their state",
            ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
