#include "editor-app/app/product/projection/editor_scene_controls_projector.h"

#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>

namespace duct::editor {

namespace {

// Toolbox tools backed by a product tool; Transform and Pivot have none and stay disabled.
struct SceneToolBinding {
    SceneTool tool;
    std::string_view productName;
    std::string_view stableName;
};

constexpr SceneToolBinding kSceneToolBindings[]{
    {SceneTool::Select, "select", "duct.command.tool.select"},
    {SceneTool::Move, "translate", "duct.command.tool.translate"},
    {SceneTool::Rotate, "rotate", "duct.command.tool.rotate"},
    {SceneTool::Scale, "scale", "duct.command.tool.scale"},
    {SceneTool::Create, "create", "duct.command.tool.create"},
};

auto SceneToolFromProductName(std::string_view name) -> Result<SceneTool> {
    const auto* binding =
        std::ranges::find(kSceneToolBindings, name, &SceneToolBinding::productName);
    if (binding == std::ranges::end(kSceneToolBindings)) {
        return Result<SceneTool>::Err(ErrorCode::InvalidData,
                                      "Product tool has no Scene Toolbox representation",
                                      ErrorSubsystem::Editor);
    }
    return Result<SceneTool>::Ok(binding->tool);
}

} // namespace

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
                          const SceneToolSettings& toolSettings,
                          const editor_framework::CommandRegistry& commands,
                          const editor_framework::BindingRegistry& bindings,
                          const editor_framework::CommandInvokeContext& context)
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
    DUCT_TRY_ASSIGN(auto resetId, commands.Find("duct.command.object.reset_position"));
    DUCT_TRY_ASSIGN(auto reset, commands.CanExecute(resetId, context));
    for (auto& deck : contextDecks) {
        if (auto* transform = std::get_if<SceneTransformDeckModel>(&deck.content)) {
            transform->resetEnabled = reset.executable;
        }
    }
    projection.toolbox = {
        .selectedTool = tool,
        .contextDeckOpen = toolStation.contextDeckExpanded,
        .toolEnabled = {},
        .contextDeckControlsEnabled = tool == SceneTool::Create,
        .contextDecks = std::move(contextDecks),
    };
    for (const auto& mapping : kSceneToolBindings) {
        DUCT_TRY_ASSIGN(auto id, commands.Find(mapping.stableName),
                        "projecting scene tool " + std::string(mapping.stableName));
        DUCT_TRY_ASSIGN(auto availability, commands.CanExecute(id, context),
                        "querying scene tool " + std::string(mapping.stableName));
        const auto index = SceneToolIndex(mapping.tool);
        projection.toolbox.toolEnabled[index] = availability.executable;
        const auto& command = *commands.Get(id);
        if (command.defaultActionName.empty()) {
            continue;
        }
        DUCT_TRY_ASSIGN(auto chord, bindings.FindChord(command.defaultActionName),
                        "finding scene tool binding " + std::string(mapping.stableName));
        if (chord.has_value()) {
            DUCT_TRY_ASSIGN(projection.toolbox.toolShortcuts[index],
                            editor_framework::FormatChord(*chord),
                            "formatting scene tool binding " + std::string(mapping.stableName));
        }
    }
    projection.contextToolbar = {
        .selectedTool = tool,
        .coordinateSpace = toolSettings.space,
        .pivotPoint = toolSettings.pivotPoint,
        .gridSizeIndex = toolSettings.gridSizeIndex,
        .angleStepIndex = toolSettings.angleStepIndex,
        .objectModeActive = true,
        .gridSnap = toolSettings.gridSnap,
        .angleSnap = toolSettings.angleSnap,
        .objectModeEnabled = false,
        .coordinateSpaceEnabled = true,
        .pivotPointEnabled = true,
        .gridSizeEnabled = true,
        .angleStepEnabled = true,
        .optionEnabled = {true, true, false, false, false},
    };
    return Result<SceneControlsProjection>::Ok(std::move(projection));
}

} // namespace duct::editor
