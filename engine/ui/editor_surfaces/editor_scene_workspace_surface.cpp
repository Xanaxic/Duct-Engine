#include "engine/ui/editor_surfaces/editor_scene_workspace_surface.h"

#include "engine/core/error/result_macros.h"

#include <cmath>
#include <cstddef>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsValidRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.max.x > rect.min.x && rect.max.y > rect.min.y;
}

template <typename ChildIntent>
auto AppendIntents(EditorSceneWorkspaceResult& result, std::vector<ChildIntent>& intents) -> void {
    for (ChildIntent& intent : intents) {
        result.intents.emplace_back(std::move(intent));
    }
}

} // namespace

auto EditorSceneWorkspaceToolLabel(EditorSceneTool tool) -> Result<std::string_view> {
    return EditorToolboxPaneToolLabel(tool);
}

auto ValidateEditorSceneWorkspace(const EditorSceneWorkspaceDesc& desc) -> Result<void> {
    if (!IsValidEditorSceneTool(desc.model.selectedTool) ||
        !IsValidRect(desc.layout.contextToolbar) || !IsValidRect(desc.layout.toolRail) ||
        (desc.model.contextDeckOpen && !IsValidRect(desc.layout.contextDeck)) ||
        !IsValidRect(desc.layout.hierarchy) || !IsValidRect(desc.layout.inspector) ||
        !std::isfinite(desc.layout.contextDeckHeaderHeight) ||
        desc.layout.contextDeckHeaderHeight <= 0.0F || !std::isfinite(desc.uiScale) ||
        desc.uiScale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Workspace requires valid geometry, scale, and tool state",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateEditorSceneViewportLayout(desc.layout.viewport));
    DUCT_TRY(ValidateEditorSceneViewportModel(desc.model.viewport));
    DUCT_TRY(ValidateEditorSceneHierarchyModel(desc.model.hierarchy));
    DUCT_TRY(ValidateEditorInspectorModel(desc.model.inspector));
    const dgui::DguiRect toolboxRect{
        .min = desc.layout.toolRail.min,
        .max = desc.model.contextDeckOpen ? desc.layout.contextDeck.max : desc.layout.toolRail.max,
    };
    DUCT_TRY(ValidateEditorToolboxPane(
        {.contentRect = toolboxRect,
         .metrics = {.toolRailWidth = desc.layout.toolRail.Width() / desc.uiScale,
                     .paneGap = desc.model.contextDeckOpen
                                    ? (desc.layout.contextDeck.min.x - desc.layout.toolRail.max.x) /
                                          desc.uiScale
                                    : 0.0F,
                     .contextDeckHeaderHeight = desc.layout.contextDeckHeaderHeight / desc.uiScale},
         .model = {.selectedTool = desc.model.selectedTool,
                   .contextDeckOpen = desc.model.contextDeckOpen,
                   .toolEnabled = desc.model.toolEnabled,
                   .contextDeckControlsEnabled = desc.model.contextDeckControlsEnabled,
                   .contextDecks = desc.model.contextDecks},
         .fonts = {.panelTitle = desc.fonts.panelTitle,
                   .deckSectionTitle = desc.fonts.deckSectionTitle,
                   .body = desc.fonts.body,
                   .annotation = desc.fonts.annotation},
         .style = {.toolRail = desc.style.toolRail, .contextDeck = desc.style.contextDeck},
         .input = desc.input,
         .uiScale = desc.uiScale,
         .interactionEnabled = desc.interactionEnabled}));
    return Result<void>::Ok();
}

auto DrawEditorSceneWorkspace(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                              const dgui::DguiContext& dguiContext,
                              const EditorSceneWorkspaceDesc& desc)
    -> Result<EditorSceneWorkspaceResult> {
    DUCT_TRY(ValidateEditorSceneWorkspace(desc));
    EditorSceneWorkspaceResult result;

    auto toolbarModel = desc.model.contextToolbar;
    toolbarModel.selectedTool = desc.model.selectedTool;
    DUCT_TRY_ASSIGN(auto toolbar, DrawEditorSceneContextToolbar(
                                      canvas, {.rect = desc.layout.contextToolbar,
                                               .model = toolbarModel,
                                               .fonts = {.body = desc.fonts.body,
                                                         .annotation = desc.fonts.annotation},
                                               .style = desc.style.contextToolbar,
                                               .uiScale = desc.uiScale,
                                               .interactionEnabled = desc.interactionEnabled}));
    AppendIntents(result, toolbar.intents);

    const dgui::DguiRect toolboxRect{
        .min = desc.layout.toolRail.min,
        .max = desc.model.contextDeckOpen ? desc.layout.contextDeck.max : desc.layout.toolRail.max,
    };
    DUCT_TRY_ASSIGN(
        auto toolbox,
        DrawEditorToolboxPane(
            canvas, foregroundCanvas, dguiContext,
            {.contentRect = toolboxRect,
             .metrics = {.toolRailWidth = desc.layout.toolRail.Width() / desc.uiScale,
                         .paneGap = desc.model.contextDeckOpen ? (desc.layout.contextDeck.min.x -
                                                                  desc.layout.toolRail.max.x) /
                                                                     desc.uiScale
                                                               : 0.0F,
                         .contextDeckHeaderHeight =
                             desc.layout.contextDeckHeaderHeight / desc.uiScale},
             .model = {.selectedTool = desc.model.selectedTool,
                       .contextDeckOpen = desc.model.contextDeckOpen,
                       .toolEnabled = desc.model.toolEnabled,
                       .contextDeckControlsEnabled = desc.model.contextDeckControlsEnabled,
                       .contextDecks = desc.model.contextDecks},
             .fonts = {.panelTitle = desc.fonts.panelTitle,
                       .deckSectionTitle = desc.fonts.deckSectionTitle,
                       .body = desc.fonts.body,
                       .annotation = desc.fonts.annotation},
             .style = {.toolRail = desc.style.toolRail, .contextDeck = desc.style.contextDeck},
             .input = desc.input,
             .uiScale = desc.uiScale,
             .interactionEnabled = desc.interactionEnabled}));
    for (auto& intent : toolbox.intents) {
        if (const auto* tool = std::get_if<EditorSelectToolboxToolIntent>(&intent)) {
            result.intents.emplace_back(EditorSelectSceneToolIntent{tool->tool});
        } else if (const auto* open = std::get_if<EditorSetToolboxContextDeckOpenIntent>(&intent)) {
            result.intents.emplace_back(EditorSetSceneContextDeckOpenIntent{open->open});
        } else if (auto* deck = std::get_if<EditorSceneContextDeckIntent>(&intent)) {
            result.intents.emplace_back(std::move(*deck));
        }
    }

    DUCT_TRY_ASSIGN(auto viewport, DrawEditorSceneViewport(
                                       canvas, {.layout = desc.layout.viewport,
                                                .model = desc.model.viewport,
                                                .fonts = {.body = desc.fonts.body},
                                                .style = desc.style.viewport,
                                                .uiScale = desc.uiScale,
                                                .interactionEnabled = desc.interactionEnabled}));
    AppendIntents(result, viewport.intents);

    DUCT_TRY_ASSIGN(auto hierarchy,
                    DrawEditorSceneHierarchy(
                        canvas, dguiContext,
                        {.rect = desc.layout.hierarchy,
                         .model = desc.model.hierarchy,
                         .fonts = {.body = desc.fonts.body, .annotation = desc.fonts.annotation},
                         .style = desc.style.hierarchy,
                         .input = desc.input,
                         .uiScale = desc.uiScale,
                         .interactionEnabled = desc.interactionEnabled}));
    AppendIntents(result, hierarchy.intents);

    DUCT_TRY_ASSIGN(auto inspector,
                    DrawEditorInspector(canvas, {.rect = desc.layout.inspector,
                                                 .model = desc.model.inspector,
                                                 .fonts = {.body = desc.fonts.body,
                                                           .panelTitle = desc.fonts.panelTitle},
                                                 .style = desc.style.inspector,
                                                 .input = desc.input,
                                                 .uiScale = desc.uiScale,
                                                 .interactionEnabled = desc.interactionEnabled}));
    AppendIntents(result, inspector.intents);
    return Result<EditorSceneWorkspaceResult>::Ok(std::move(result));
}

} // namespace duct::editor
