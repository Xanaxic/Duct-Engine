#include "editor-app/app/product/projection/editor_scene_controls_projector.h"

#include "engine/core/error/error_code.h"

#include <cmath>

namespace duct::editor {

auto EditorSceneToolFromProductName(std::string_view name) -> Result<EditorSceneTool> {
    if (name == "select") {
        return Result<EditorSceneTool>::Ok(EditorSceneTool::Select);
    }
    if (name == "translate") {
        return Result<EditorSceneTool>::Ok(EditorSceneTool::Move);
    }
    if (name == "rotate") {
        return Result<EditorSceneTool>::Ok(EditorSceneTool::Rotate);
    }
    if (name == "scale") {
        return Result<EditorSceneTool>::Ok(EditorSceneTool::Scale);
    }
    if (name == "create") {
        return Result<EditorSceneTool>::Ok(EditorSceneTool::Create);
    }
    return Result<EditorSceneTool>::Err(ErrorCode::InvalidData,
                                        "Product tool has no Scene Toolbox representation",
                                        ErrorSubsystem::Editor);
}

auto EditorProductToolName(EditorSceneTool tool) -> Result<std::string_view> {
    switch (tool) {
    case EditorSceneTool::Select:
        return Result<std::string_view>::Ok("select");
    case EditorSceneTool::Move:
        return Result<std::string_view>::Ok("translate");
    case EditorSceneTool::Rotate:
        return Result<std::string_view>::Ok("rotate");
    case EditorSceneTool::Scale:
        return Result<std::string_view>::Ok("scale");
    case EditorSceneTool::Create:
        return Result<std::string_view>::Ok("create");
    case EditorSceneTool::Transform:
    case EditorSceneTool::Pivot:
        break;
    }
    return Result<std::string_view>::Err(ErrorCode::InvalidData,
                                         "Scene Toolbox tool has no product backend",
                                         ErrorSubsystem::Editor);
}

auto ValidateEditorSceneControlsUiState(const EditorSceneControlsUiState& state)
    -> Result<void> {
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

auto ProjectEditorSceneControls(EditorProductFrameView frame,
                                const EditorWorkspaceToolStationState& toolStation,
                                const EditorSceneControlsUiState& uiState)
    -> Result<EditorSceneControlsProjection> {
    if (frame.frameSerial == 0 || frame.activeToolName.empty()) {
        return Result<EditorSceneControlsProjection>::Err(
            ErrorCode::InvalidData, "Scene controls require a live product frame and tool",
            ErrorSubsystem::Editor);
    }
    auto selectedTool = EditorSceneToolFromProductName(frame.activeToolName);
    if (selectedTool.IsErr()) {
        return Result<EditorSceneControlsProjection>::Err(std::move(selectedTool).TakeError());
    }

    EditorSceneControlsProjection projection;
    const auto tool = selectedTool.Unwrap();
    auto contextDecks =
        MakeDefaultEditorSceneContextDeckModels(MakeProductEditorSceneCreateCapabilities());
    for (std::size_t index = 0; index < contextDecks.size(); ++index) {
        contextDecks[index].sections = uiState.contextDecks[index].sections;
        contextDecks[index].scrollOffset = uiState.contextDecks[index].scrollOffset;
    }
    projection.toolbox = {
        .selectedTool = tool,
        .contextDeckOpen = toolStation.contextDeckExpanded,
        .toolEnabled = {true, true, true, true, false, false, true},
        .contextDeckControlsEnabled = tool == EditorSceneTool::Create,
        .contextDecks = std::move(contextDecks),
    };
    projection.contextToolbar = {
        .selectedTool = tool,
        .objectModeActive = true,
        .objectModeEnabled = false,
        .coordinateSpaceEnabled = false,
        .pivotModeEnabled = false,
        .gridSizeEnabled = false,
        .angleStepEnabled = false,
        .optionEnabled = {false, false, false, false, false},
    };
    return Result<EditorSceneControlsProjection>::Ok(std::move(projection));
}

} // namespace duct::editor
