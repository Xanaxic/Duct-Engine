#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"

#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <cmath>
#include <cstddef>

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
        return Result<EditorToolId>::Ok(EditorToolId::Create);
    case EditorSceneTool::Transform:
    case EditorSceneTool::Pivot:
        break;
    }
    return Result<EditorToolId>::Err(ErrorCode::InvalidData,
                                     "Scene Toolbox tool has no product backend",
                                     ErrorSubsystem::Editor);
}

[[nodiscard]] auto DeckOwnerIndex(std::optional<EditorSceneTool> deckTool)
    -> Result<std::size_t> {
    if (!deckTool.has_value() || !IsValidEditorSceneTool(*deckTool)) {
        return Result<std::size_t>::Err(
            ErrorCode::InvalidState,
            "Scene Context Deck intent arrived without the deck drawn this frame",
            ErrorSubsystem::Editor);
    }
    return Result<std::size_t>::Ok(EditorSceneToolIndex(*deckTool));
}

[[nodiscard]] auto ApplyDeckIntentToNext(const EditorSceneContextDeckIntent& deck,
                                           std::optional<EditorSceneTool> deckTool,
                                           EditorSceneControlsUiState& next) -> Result<void> {
    if (std::holds_alternative<EditorCollapseSceneContextDeckIntent>(deck)) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Scene Context Deck collapse is owned by the workspace session, not the dispatcher",
            ErrorSubsystem::Editor);
    }
    if (const auto* toggle = std::get_if<EditorToggleSceneContextDeckSectionIntent>(&deck)) {
        DUCT_TRY_ASSIGN(const std::size_t deckIndex, DeckOwnerIndex(deckTool));
        const std::size_t sectionIndex = static_cast<std::size_t>(toggle->section);
        if (sectionIndex >= kEditorSceneContextDeckSectionCount) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Scene Context Deck section is outside its domain",
                                     ErrorSubsystem::Editor);
        }
        next.contextDecks[deckIndex].sections[sectionIndex] =
            !next.contextDecks[deckIndex].sections[sectionIndex];
        return Result<void>::Ok();
    }
    if (const auto* scroll = std::get_if<EditorSetSceneContextDeckScrollIntent>(&deck)) {
        DUCT_TRY_ASSIGN(const std::size_t deckIndex, DeckOwnerIndex(deckTool));
        if (!std::isfinite(scroll->offset) || scroll->offset < 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene Context Deck scroll intent is invalid",
                                     ErrorSubsystem::Editor);
        }
        next.contextDecks[deckIndex].scrollOffset = scroll->offset;
        return Result<void>::Ok();
    }
    if (const auto* type = std::get_if<EditorSelectSceneCreateTypeIntent>(&deck)) {
        // Create kind/config persistence is out of scope for this batch: only the default
        // Box type is accepted, and it intentionally writes no session state.
        if (type->type == 0) {
            return Result<void>::Ok();
        }
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Create type is not available",
                                 ErrorSubsystem::Editor);
    }
    if (const auto* category = std::get_if<EditorSelectSceneCreateCategoryIntent>(&deck)) {
        if (category->category == EditorSceneCreateCategory::Primitive) {
            return Result<void>::Ok();
        }
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Create category is not available",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Err(
        ErrorCode::InvalidData,
        "Scene Create deck control is not available in the current product contract",
        ErrorSubsystem::Editor);
}

} // namespace

auto DispatchEditorToolboxIntents(EditorSceneControlsUiState& state,
                                  std::span<const EditorToolboxIntent> intents,
                                  EditorSceneEditCoordinator& sceneEdit,
                                  std::optional<EditorSceneTool> deckTool) -> Result<void> {
    EditorSceneControlsUiState next = state;
    std::optional<EditorToolId> pendingTool{std::nullopt};
    for (const EditorToolboxIntent& intent : intents) {
        if (const auto* selected = std::get_if<EditorSelectToolboxToolIntent>(&intent)) {
            DUCT_TRY_ASSIGN(const auto toolId, ProductToolId(selected->tool));
            pendingTool = toolId;
            continue;
        }
        if (std::holds_alternative<EditorSetToolboxContextDeckOpenIntent>(intent)) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Tool Station deck expansion is owned by the workspace session, not the "
                "dispatcher",
                ErrorSubsystem::Editor);
        }
        const auto* deck = std::get_if<EditorSceneContextDeckIntent>(&intent);
        if (deck == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Tool Station layout controls are unavailable in the current product contract",
                ErrorSubsystem::Editor);
        }
        DUCT_TRY(ApplyDeckIntentToNext(*deck, deckTool, next));
    }

    DUCT_TRY(ValidateEditorSceneControlsUiState(next));
    if (pendingTool.has_value()) {
        DUCT_TRY(sceneEdit.RequestTool(*pendingTool));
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
