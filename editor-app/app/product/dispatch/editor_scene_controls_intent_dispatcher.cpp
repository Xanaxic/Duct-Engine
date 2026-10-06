#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"

#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <cmath>
#include <cstddef>

namespace duct::editor {

namespace {

[[nodiscard]] auto ProductToolId(SceneTool tool) -> Result<ToolId> {
    switch (tool) {
    case SceneTool::Select:
        return Result<ToolId>::Ok(ToolId::Select);
    case SceneTool::Move:
        return Result<ToolId>::Ok(ToolId::Move);
    case SceneTool::Rotate:
        return Result<ToolId>::Ok(ToolId::Rotate);
    case SceneTool::Scale:
        return Result<ToolId>::Ok(ToolId::Scale);
    case SceneTool::Create:
        return Result<ToolId>::Ok(ToolId::Create);
    case SceneTool::Transform:
    case SceneTool::Pivot:
        break;
    }
    return Result<ToolId>::Err(ErrorCode::InvalidData, "Scene Toolbox tool has no product backend",
                               ErrorSubsystem::Editor);
}

[[nodiscard]] auto DeckOwnerIndex(std::optional<SceneTool> deckTool) -> Result<std::size_t> {
    if (!deckTool.has_value() || !IsValidSceneTool(*deckTool)) {
        return Result<std::size_t>::Err(
            ErrorCode::InvalidState,
            "Scene Context Deck intent arrived without the deck drawn this frame",
            ErrorSubsystem::Editor);
    }
    return Result<std::size_t>::Ok(SceneToolIndex(*deckTool));
}

[[nodiscard]] auto ApplyDeckIntent(const SceneContextDeckIntent& deck,
                                   std::optional<SceneTool> deckTool, SceneControlsUiState& next)
    -> Result<void> {
    if (std::holds_alternative<CollapseSceneContextDeckIntent>(deck)) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Scene Context Deck collapse is owned by the workspace session, not the dispatcher",
            ErrorSubsystem::Editor);
    }
    if (const auto* toggle = std::get_if<ToggleSceneContextDeckSectionIntent>(&deck)) {
        DUCT_TRY_ASSIGN(const std::size_t deckIndex, DeckOwnerIndex(deckTool));
        const std::size_t sectionIndex = static_cast<std::size_t>(toggle->section);
        if (sectionIndex >= kSceneContextDeckSectionCount) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Scene Context Deck section is outside its domain",
                                     ErrorSubsystem::Editor);
        }
        next.contextDecks[deckIndex].sections[sectionIndex] =
            !next.contextDecks[deckIndex].sections[sectionIndex];
        return Result<void>::Ok();
    }
    if (const auto* scroll = std::get_if<SetSceneContextDeckScrollIntent>(&deck)) {
        DUCT_TRY_ASSIGN(const std::size_t deckIndex, DeckOwnerIndex(deckTool));
        if (!std::isfinite(scroll->offset) || scroll->offset < 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene Context Deck scroll intent is invalid",
                                     ErrorSubsystem::Editor);
        }
        next.contextDecks[deckIndex].scrollOffset = scroll->offset;
        return Result<void>::Ok();
    }
    if (const auto* type = std::get_if<SelectSceneCreateTypeIntent>(&deck)) {
        // Create kind/config persistence is out of scope for this batch: only the default
        // Box type is accepted, and it intentionally writes no session state.
        if (type->type == 0) {
            return Result<void>::Ok();
        }
        return Result<void>::Err(ErrorCode::InvalidData, "Scene Create type is not available",
                                 ErrorSubsystem::Editor);
    }
    if (const auto* category = std::get_if<SelectSceneCreateCategoryIntent>(&deck)) {
        if (category->category == SceneCreateCategory::Primitive) {
            return Result<void>::Ok();
        }
        return Result<void>::Err(ErrorCode::InvalidData, "Scene Create category is not available",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Err(
        ErrorCode::InvalidData,
        "Scene Create deck control is not available in the current product contract",
        ErrorSubsystem::Editor);
}

} // namespace

auto DispatchToolboxIntents(SceneControlsUiState& state, std::span<const ToolboxIntent> intents,
                            SceneEditCoordinator& sceneEdit, std::optional<SceneTool> deckTool)
    -> Result<void> {
    SceneControlsUiState next = state;
    std::optional<ToolId> pendingTool{std::nullopt};
    for (const ToolboxIntent& intent : intents) {
        if (const auto* selected = std::get_if<SelectToolboxToolIntent>(&intent)) {
            DUCT_TRY_ASSIGN(const auto toolId, ProductToolId(selected->tool));
            pendingTool = toolId;
            continue;
        }
        if (std::holds_alternative<SetToolboxContextDeckOpenIntent>(intent)) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Tool Station deck expansion is owned by the workspace session, not the "
                "dispatcher",
                ErrorSubsystem::Editor);
        }
        const auto* deck = std::get_if<SceneContextDeckIntent>(&intent);
        if (deck == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Tool Station layout controls are unavailable in the current product contract",
                ErrorSubsystem::Editor);
        }
        if (const auto* reset = std::get_if<ExecuteSceneResetIntent>(deck)) {
            DUCT_TRY_ASSIGN(auto owner, DeckOwnerIndex(deckTool));
            (void)owner;
            constexpr auto kResets =
                std::array{&SceneEditCoordinator::ResetPosition,
                           &SceneEditCoordinator::ResetRotation, &SceneEditCoordinator::ResetScale};
            if (reset->component >= kResets.size()) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Unknown transform reset component",
                                         ErrorSubsystem::Editor);
            }
            DUCT_TRY((sceneEdit.*kResets[reset->component])());
        } else {
            DUCT_TRY(ApplyDeckIntent(*deck, deckTool, next));
        }
    }

    DUCT_TRY(ValidateSceneControlsUiState(next));
    if (pendingTool.has_value()) {
        DUCT_TRY(sceneEdit.RequestTool(*pendingTool));
    }
    state = next;
    return Result<void>::Ok();
}

auto DispatchContextToolbarIntents(std::span<const ContextToolbarIntent> intents,
                                   SceneEditCoordinator& sceneEdit) -> Result<void> {
    SceneToolSettings next = sceneEdit.ToolSettings();
    for (const auto& intent : intents) {
        if (const auto* space = std::get_if<SelectCoordinateSpaceIntent>(&intent)) {
            next.space = space->space;
        } else if (const auto* grid = std::get_if<SetGridSizeIntent>(&intent)) {
            next.gridSizeIndex = grid->index;
        } else if (const auto* angle = std::get_if<SetAngleStepIntent>(&intent)) {
            next.angleStepIndex = angle->index;
        } else if (const auto* toggle = std::get_if<ToggleSceneContextOptionIntent>(&intent);
                   toggle != nullptr && (toggle->option == SceneContextOption::GridSnap ||
                                         toggle->option == SceneContextOption::AngleSnap)) {
            bool& enabled =
                toggle->option == SceneContextOption::GridSnap ? next.gridSnap : next.angleSnap;
            enabled = !enabled;
        } else if (const auto* pivot = std::get_if<SelectPivotPointIntent>(&intent)) {
            next.pivotPoint = pivot->point;
        } else {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene Context Bar option is not available yet",
                                     ErrorSubsystem::Editor);
        }
    }
    return sceneEdit.SetToolSettings(next);
}

} // namespace duct::editor
