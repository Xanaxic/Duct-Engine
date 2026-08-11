#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"

namespace duct::editor {

auto DispatchEditorToolboxIntents(EditorSceneControlsUiState& state,
                                  EditorWorkspaceShellState& shellState,
                                  std::span<const EditorToolboxIntent> intents,
                                  EditorToolManager& tools) -> Result<void> {
    for (const EditorToolboxIntent& intent : intents) {
        if (const auto* selected = std::get_if<EditorSelectToolboxToolIntent>(&intent)) {
            DUCT_TRY_ASSIGN(const std::string_view toolName, EditorProductToolName(selected->tool));
            (void)toolName;
        } else if (std::holds_alternative<EditorSetToolboxContextDeckOpenIntent>(intent)) {
            continue;
        } else if (const auto* deck = std::get_if<EditorSceneContextDeckIntent>(&intent);
                   deck != nullptr &&
                   std::holds_alternative<EditorCollapseSceneContextDeckIntent>(*deck)) {
            continue;
        } else {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Scene Context Deck controls are disabled until a product backend owns their "
                "state",
                ErrorSubsystem::Editor);
        }
    }

    EditorSceneControlsUiState next = state;
    EditorWorkspaceShellState nextShell = shellState;
    for (const EditorToolboxIntent& intent : intents) {
        if (const auto* selected = std::get_if<EditorSelectToolboxToolIntent>(&intent)) {
            DUCT_TRY_ASSIGN(const std::string_view toolName, EditorProductToolName(selected->tool));
            DUCT_TRY(tools.Activate(toolName));
            continue;
        }
        if (const auto* open = std::get_if<EditorSetToolboxContextDeckOpenIntent>(&intent)) {
            nextShell.contextDeckOpen = open->open;
            continue;
        }
        if (const auto* deck = std::get_if<EditorSceneContextDeckIntent>(&intent);
            deck != nullptr &&
            std::holds_alternative<EditorCollapseSceneContextDeckIntent>(*deck)) {
            nextShell.contextDeckOpen = false;
            continue;
        }
    }
    state = next;
    shellState = nextShell;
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
