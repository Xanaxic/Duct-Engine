#include "editor-app/app/product/projection/editor_scene_controls_projector.h"

#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"

#include <cmath>

namespace duct::editor {

auto SceneToolFromProductName(std::string_view name) -> Result<SceneTool> {
    if (name == "select") {
        return Result<SceneTool>::Ok(SceneTool::Select);
    }
    if (name == "translate") {
        return Result<SceneTool>::Ok(SceneTool::Move);
    }
    if (name == "rotate") {
        return Result<SceneTool>::Ok(SceneTool::Rotate);
    }
    if (name == "scale") {
        return Result<SceneTool>::Ok(SceneTool::Scale);
    }
    if (name == "create") {
        return Result<SceneTool>::Ok(SceneTool::Create);
    }
    return Result<SceneTool>::Err(ErrorCode::InvalidData,
                                  "Product tool has no Scene Toolbox representation",
                                  ErrorSubsystem::Editor);
}

auto ProductToolName(SceneTool tool) -> Result<std::string_view> {
    switch (tool) {
    case SceneTool::Select:
        return Result<std::string_view>::Ok("select");
    case SceneTool::Move:
        return Result<std::string_view>::Ok("translate");
    case SceneTool::Rotate:
        return Result<std::string_view>::Ok("rotate");
    case SceneTool::Scale:
        return Result<std::string_view>::Ok("scale");
    case SceneTool::Create:
        return Result<std::string_view>::Ok("create");
    case SceneTool::Transform:
    case SceneTool::Pivot:
        break;
    }
    return Result<std::string_view>::Err(ErrorCode::InvalidData,
                                         "Scene Toolbox tool has no product backend",
                                         ErrorSubsystem::Editor);
}

auto ValidateSceneControlsUiState(const SceneControlsUiState& state) -> Result<void> {
    if (!std::isfinite(state.toolRailScrollOffset) || state.toolRailScrollOffset < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Product scene controls require a finite tool rail scroll offset",
                                 ErrorSubsystem::Editor);
    }
    for (const auto& deck : state.contextDecks) {
        if (!std::isfinite(deck.scrollOffset) || deck.scrollOffset < 0.0F) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Product scene controls require a finite context deck scroll offset",
                ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto ProjectSceneControls(ProductFrameView frame, const workspace::ToolStationState& toolStation,
                          const SceneControlsUiState& uiState,
                          const SceneToolSettings& toolSettings)
    -> Result<SceneControlsProjection> {
    if (frame.frameSerial == 0 || frame.activeToolName.empty()) {
        return Result<SceneControlsProjection>::Err(
            ErrorCode::InvalidData, "Scene controls require a live product frame and tool",
            ErrorSubsystem::Editor);
    }
    auto selectedTool = SceneToolFromProductName(frame.activeToolName);
    if (selectedTool.IsErr()) {
        return Result<SceneControlsProjection>::Err(std::move(selectedTool).TakeError());
    }

    SceneControlsProjection projection;
    const auto tool = selectedTool.Unwrap();
    auto contextDecks = MakeDefaultSceneContextDeckModels(MakeProductSceneCreateCapabilities());
    for (std::size_t index = 0; index < contextDecks.size(); ++index) {
        contextDecks[index].sections = uiState.contextDecks[index].sections;
        contextDecks[index].scrollOffset = uiState.contextDecks[index].scrollOffset;
    }
    projection.toolbox = {
        .selectedTool = tool,
        .contextDeckOpen = toolStation.contextDeckExpanded,
        .toolEnabled = {true, true, true, true, false, false, true},
        .contextDeckControlsEnabled = tool == SceneTool::Create,
        .contextDecks = std::move(contextDecks),
    };
    projection.contextToolbar = {
        .selectedTool = tool,
        .coordinateSpace = toolSettings.space,
        .gridSizeIndex = toolSettings.gridSizeIndex,
        .angleStepIndex = toolSettings.angleStepIndex,
        .objectModeActive = true,
        .gridSnap = toolSettings.gridSnap,
        .angleSnap = toolSettings.angleSnap,
        .objectModeEnabled = false,
        .coordinateSpaceEnabled = true,
        .pivotModeEnabled = false,
        .gridSizeEnabled = true,
        .angleStepEnabled = true,
        .optionEnabled = {true, true, false, false, false},
    };
    return Result<SceneControlsProjection>::Ok(std::move(projection));
}

} // namespace duct::editor
