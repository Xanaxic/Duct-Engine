#include "editor-app/app/product/projection/editor_scene_controls_projector.h"

#include "engine/core/error/error_code.h"

#include <array>

namespace duct::editor {

namespace {

[[nodiscard]] auto BuildContextDecks()
    -> std::array<EditorSceneContextDeckModel, kEditorSceneToolCount> {
    return {
        EditorSceneContextDeckModel{.content = EditorSceneSelectDeckModel{}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Move}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Rotate}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Scale}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Transform}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Pivot}},
        EditorSceneContextDeckModel{.content = EditorSceneCreateDeckModel{
                                        .capabilities = MakeProductEditorSceneCreateCapabilities()}},
    };
}

} // namespace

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

auto ProjectEditorSceneControls(EditorProductFrameView frame,
                                const EditorWorkspaceToolStationState& toolStation)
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
    projection.toolbox = {
        .selectedTool = tool,
        .contextDeckOpen = toolStation.contextDeckExpanded,
        .toolEnabled = {true, true, true, true, false, false, true},
        .contextDeckControlsEnabled = tool == EditorSceneTool::Create,
        .contextDecks = BuildContextDecks(),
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
